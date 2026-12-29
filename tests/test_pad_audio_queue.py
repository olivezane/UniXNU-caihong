#!/usr/bin/env python3
"""The three output queues of package/PadAudio.cpp (speakers, DisplayPort, headphones) when answers of the audio processor get lost, late or do
not come: the real functions."""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

DEVICE = Path(__file__).resolve().parent.parent
FUNCTIONS = ("framesSinceAt", "slewTargetHwFrames", "resetOutStreamSync", "onOutputDmaTick", "noteWriteDonePacing", "submitSpeakerPeriod",
             "clearRing", "clearSkipped", "pumpSpeakerOutput", "restartQueue", "endPeriods", "submitDpPeriod", "pumpDpOutput", "submitHphPeriod",
             "pumpHphOutput", "checkQueues")
STREAMS = {"speaker": "Speaker", "dp": "Dp", "hph": "Hph"}
CASES = ("clean", "turned", "one", "spread", "four", "halt", "late", "refused")
# Changes that undo one part, and a case that must see each.
MUTATIONS = (
    ("never starts again", "if (waiting) return;", "return;", "four"),
    ("no silence before the pace is known", "(st.relatch && !st.lastWriteDoneHost) ||", "", "four"),
    ("old sound stays in the ring", "    clearRing(ring, 0, kRingFrames);\n", "", "four"),
    ("an empty queue stays empty", "if (queue.count && !queue.stuck(", "if (!queue.stuck(", "refused"),
    ("the speakers do not follow the picture", "static_cast<int32_t>(swapSides ? r16 : l16)", "static_cast<int32_t>(l16)", "turned"),
    ("any answer counts", "if (!ended) return;", "", "four"),
)


def cut(text, function):
    found = list(re.finditer(r"(?m)^(?!//)[\w ]+\b" + function + r"\([^;{]*\)\s*\{", text))
    assert len(found) == 1, function
    return text[found[0].start():text.index("\n}\n", found[0].end()) + 3]


class AudioQueue(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory()
        cls.root = Path(cls.temporary.name)

    @classmethod
    def tearDownClass(cls):
        cls.temporary.cleanup()

    def build(self, name, mutation=None):
        text = (DEVICE / "package/PadAudio.cpp").read_text()
        if mutation:
            assert text.count(mutation[0]) in (1, len(STREAMS)), mutation     # shared, or once per stream
            text = text.replace(*mutation)
        constants = "\n".join(re.findall(r"(?m)^constexpr uint32_t k\w+ = .*$", text))
        state = text[text.index("struct AudioState"):text.index("AudioState gAudio;")] + "AudioState gAudio;\n"
        answer = text[text.index("void handleAnswer(const PadArAnswer &a, uint64_t rxHost)\n{"):]
        answer = answer[:answer.index("    } else if (a.opcode == PAD_AR_OP_READ_DONE)")]
        stage = self.root / name
        stage.mkdir()
        (stage / "audio.inc").write_text("\n".join([constants, state, *(cut(text, f) for f in FUNCTIONS), answer + "    }\n}\n"]))
        for source, name in ((DEVICE / "package/PadAudioReach.c", "reach.o"), (DEVICE / "sources/UniXNU-sheng/package/ShengGpr.c", "gpr.o")):
            subprocess.run(["clang", "-c", "-g", "-w", f"-I{DEVICE / 'package'}", *self.includes(), source, "-o", stage / name], check=True)
        subprocess.run(["clang++", "-std=gnu++20", "-w", "-g", "-O1", "-fsanitize=address,undefined", f"-I{stage}", f"-I{DEVICE / 'package'}",
                        *self.includes(), DEVICE / "tests/pad_audio_queue.cpp", stage / "reach.o", stage / "gpr.o", "-o", stage / "queue"], check=True)
        return stage / "queue"

    @staticmethod
    def includes():
        return [f"-I{p.parent}" for p in (DEVICE / "sources/UniXNU-sheng").rglob("ShengAudioAbi.h")][:1] + \
               [f"-I{p.parent}" for p in (DEVICE / "sources/UniXNU-sheng").rglob("ShengGpr.h")][:1]

    def test_cases(self):
        program = self.build("real")
        for stream, case in ((s, c) for s in STREAMS for c in CASES):
            with self.subTest(stream=stream, case=case):
                run = subprocess.run([program, case, stream], capture_output=True, text=True)
                print(run.stdout, end="")
                self.assertEqual(run.returncode, 0, run.stderr[-1500:])

    def test_mutations(self):
        for number, (what, old, new, case) in enumerate(MUTATIONS):
            program = self.build(f"m{number}", (old, new))
            for stream in ("speaker",) if case == "turned" else STREAMS:     # only the speakers turn
                with self.subTest(what, stream=stream):
                    self.assertNotEqual(subprocess.run([program, case, stream], capture_output=True).returncode, 0)


if __name__ == "__main__":
    unittest.main()
