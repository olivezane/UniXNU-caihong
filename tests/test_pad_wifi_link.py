#!/usr/bin/env python3
"""The PCIe link of the Wi-Fi chip around a sleep (opd2404-wifi-sleep=3): the code of package/ against a model of the hardware."""
import re
import shutil
import subprocess
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
PACKAGE = DEVICE / "package"
FLAGS = ["clang++", "-std=gnu++20", "-w", "-g", "-O1", "-fsanitize=undefined", "-DXNU_PAD_AWDL=1"]
# The memory barriers of the tablet's processor; the host has its own.
BARRIER = re.compile(r'__asm__ volatile\("dsb sy[^;]*;')
# file, what is undone, old text, new text. Each has to be noticed.
MUTATIONS = (
    ("PadWifiLinkSleep.inc", "suspended without M3", "if (!padWifiInM3(m)) return refuse(-4);", ""),
    ("PadWifiLinkSleep.inc", "bus master stays on", "write32(c, 4, read32(c, 4) & 0xffff & ~4u);", ""),
    ("PadWifiLinkSleep.inc", "PERST# forgotten", "padWifiBits(p, 4, 2, 0);   ", ""),
    ("PadWifiLinkSleep.inc", "the domains keep their own bit", "padWifiBits(g, 0x6b004, 1, padWifiPcie.corePower & 1);", ""),
    ("PadWifiLinkSleep.inc", "votes of others dropped", "padUpdateQupSerialVotes(votes, 0x7f & ~pipe, 0)", "padUpdateQupSerialVotes(votes, ~pipe, 0)"),
    ("PadWifiLinkSleep.inc", "registers without power", "    if (lit) {", "    {"),
    ("PadWifiLinkSleep.inc", "no stream table", "if (!padWifiSidTable(s, parf)) return;", ""),
    ("PadWifiLinkSleep.inc", "the memory context is not checked", "|| memcmp(context, l.context, sizeof(context))", ""),
    ("PadWifiLinkSleep.inc", "one training only", "for (unsigned i = 0; i < 4; ++i) {\n        if (i)", "for (unsigned i = 0; i < 1; ++i) {\n        if (i)"),
    ("PadWifiLinkSleep.inc", "the link stays half up after a failure", "        padWifiLinkOff();\n        return false;", "        return false;"),
    ("PadWifiLinkConfig.h", "status bits written back", "add(pcie + offset, 0xffff);", "(void)offset;"),
    ("PadWifiLinkConfig.h", "MSI not restored", "add(msi + 4 * i, UINT32_MAX);", ";"),
    ("PadWifiLinkConfig.h", "MSI stays off", "    add(msi, UINT32_MAX);\n", ""),
    ("PadWifiPower.inc", "the chip loses its supply", "if (why != PadWifiTraining::Resume) {", "{"),
    ("PadWifiPower.inc", "the PARF bit stays set", "if (why == PadWifiTraining::Resume || why == PadWifiTraining::Restart) padWifiBits(f, 0x2c4, 1, 0);", ""),
)


def replace_block(text: str, start: str, end: str, new: str) -> str:
    at = text.index(start)
    return text[:at] + new + text[text.index(end, at) + len(end):]


def stage(folder: Path) -> None:
    for name in ("PadWifiLinkSleep.inc", "PadWifiLinkConfig.h", "PadWifiPcie.inc", "PadQupSerialVote.h"):
        shutil.copy(PACKAGE / name, folder)
    # The supply votes and the first setup of the memory context are not part of this.
    power = (PACKAGE / "PadWifiPower.inc").read_text()
    power = replace_block(power, "static bool padWifiVotes(PadWifiPower &state)\n{", "\n}\n", "static bool padWifiVotes(PadWifiPower &) { return true; }\n")
    (folder / "PadWifiPower.inc").write_text(power)
    dma = (PACKAGE / "PadWifiDma.inc").read_text()
    table = re.search(r"static bool padWifiSidTable\(.*?\n}\n", dma, re.S).group(0)
    (folder / "PadWifiDma.inc").write_text(
        table + "static bool padWifiDmaDomain(PadWifiPower &s, uintptr_t, uintptr_t parf) {\n"
        "    if (!padWifiSidTable(s, parf)) return false;\n    s.step = 18; return true;\n}\n")
    for file in folder.iterdir():
        file.write_text(BARRIER.sub(";", file.read_text()))
    (folder / "PadWifiProfile.inc").write_text(
        'static constexpr PadWifiRail padWifiRails[] = {{"x", 1}};\n'
        "static constexpr PadWifiPhyWord padWifiPhySequence[] = {{0x240, 3, 0}, {0x200, 0, 0}, {0x244, 3, 0}};\n")


def run(folder: Path) -> subprocess.CompletedProcess:
    subprocess.run([*FLAGS, f"-I{folder}", DEVICE / "tests/pad_wifi_link.cpp", "-o", folder / "link"], check=True)
    return subprocess.run([folder / "link"], capture_output=True, text=True, timeout=60)


def cut(text: str, start: str, end: str) -> str:
    at = text.index(start)
    return text[at:text.index(end, at)]


def gate_program(folder: Path, change=("", "")) -> Path:
    text = (PACKAGE / "PadWifiRuntime.cpp").read_text()
    source = (cut(text, "unsigned linkHold, linkHeld", "void maybeActivateMsiMode()") +
              cut(text, "static void releaseLink() {", '#endif\nextern "C" unsigned opd2404_wifi_report('))
    assert not change[0] or source.count(change[0]) == 1, change
    source = source.replace(*change) if change[0] else source
    (folder / "gate.inc").write_text(BARRIER.sub(";", source))
    subprocess.run([*FLAGS, "-pthread", f"-I{folder}", DEVICE / "tests/pad_wifi_link_gate.cpp", "-o", folder / "gate"], check=True)
    return folder / "gate"


GATE_MUTATIONS = (
    ("interrupts read the chip", "    if (!link.ok) return;       //", "    //"),
    ("the worker is not waited for", "    for (unsigned ms = 0; ms < 2000 && !__atomic_load_n(&linkHeld, __ATOMIC_SEQ_CST); ms += 5) IOSleep(5);\n"
     "    if (!__atomic_load_n(&linkHeld, __ATOMIC_SEQ_CST)) { releaseLink(); return -EBUSY; }\n", ""),
    ("readers are not waited for", "ms < 1000 && __atomic_load_n(&linkUsers, __ATOMIC_SEQ_CST)", "false"),
    ("M3 is not looked at again", "if (nw_wifi_m3_state() != NW_M3_SUSPENDED) { releaseLink(); return -EAGAIN; }", ""),
    ("no interrupts after the sleep", "    msiProgramAndAttach();      //", "    //"),
    ("the line stays masked", "armcpu_spi_mask(32u + kMsiSpi, false);", ";"),
    ("the worker stays held", "    lightLink(); releaseLink();\n    return result;", "    lightLink();\n    return result;"),
)


class WifiLink(unittest.TestCase):
    def test_everybody_stays_off_the_registers(self):
        with tempfile.TemporaryDirectory() as directory:
            result = subprocess.run([gate_program(Path(directory))], capture_output=True, text=True, timeout=60)
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stderr[-1500:])

    def test_gate_mutations_are_noticed(self):
        def noticed(mutation):
            with tempfile.TemporaryDirectory() as directory:
                program = gate_program(Path(directory), mutation[1:])
                return mutation[0], subprocess.run([program], capture_output=True, timeout=60).returncode != 0
        with ThreadPoolExecutor(4) as pool:
            self.assertEqual({what for what, seen in pool.map(noticed, GATE_MUTATIONS) if not seen}, set())

    def test_report_asks_first(self):
        text = (PACKAGE / "PadWifiRuntime.cpp").read_text()
        report = cut(text, "static unsigned formatWifiReport(", 'extern "C" unsigned opd2404_wifi_report(')
        guarded = cut(report, "if (const LinkUse link; stage >= 3 && link.ok) {", "\n    }\n")
        self.assertEqual(report.count("bootRegs["), guarded.count("bootRegs["))
        self.assertEqual(guarded.count("bootRegs["), 2)

    def test_down_up_and_failures(self):
        with tempfile.TemporaryDirectory() as directory:
            stage(Path(directory))
            result = run(Path(directory))
            print(result.stdout, end="")
            self.assertEqual(result.returncode, 0, result.stderr[-1500:])

    def test_mutations_are_noticed(self):
        def noticed(mutation):
            name, what, old, new = mutation
            with tempfile.TemporaryDirectory() as directory:
                folder = Path(directory)
                stage(folder)
                text = (folder / name).read_text()
                assert text.count(old) == 1, (what, text.count(old))
                (folder / name).write_text(text.replace(old, new))
                return what, run(folder).returncode != 0
        with ThreadPoolExecutor(8) as pool:
            missed = {what for what, seen in pool.map(noticed, MUTATIONS) if not seen}
        self.assertEqual(missed, set())


if __name__ == "__main__":
    unittest.main()
