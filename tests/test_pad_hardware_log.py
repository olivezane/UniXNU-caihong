"""Offline tests for the read-only view used to recover hardware logs."""
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import pad_hardware_log as logs


class HardwareLog(unittest.TestCase):
    def test_bounds_and_cache(self):
        data = logs.DataVolume()
        block = logs.BLOCK

        def run(cmd, append):
            args = dict(arg.split("=") for arg in cmd.split()[1:] if "=" in arg)
            self.assertEqual(args["if"], "/dev/sda")
            self.assertNotIn("of", args)
            first, count = int(args["skip"]) - data.first, int(args["count"])
            self.assertTrue(0 <= first < first + count <= data.blocks)
            for i in range(first, first + count):
                append(bytes([i % 256]) * block)

        with patch.object(logs.pad_reader, "run", side_effect=run) as reader:
            data.seek(4 * block - 1)
            self.assertEqual(data.read(3), b"\x03\x04\x04")
            data.seek(-1, 1)
            self.assertEqual(data.read(1), b"\x04")
            self.assertEqual(reader.call_count, 2)
            data.seek(-1, 2)
            self.assertEqual(len(data.read(3)), 1)
            self.assertEqual(data.read(1), b"")
            self.assertRaises(OSError, data.seek, 1, 2)
            self.assertRaises(OSError, data.seek, -1)
            self.assertRaises(OSError, data.read, -1)
        with patch.object(logs.pad_reader, "run"):
            data.seek(8 * block)
            self.assertRaises(OSError, data.read, 1)

    def test_log_only(self):
        entries = []
        volume = SimpleNamespace(is_locked=lambda: False, get_file_entry_by_path=lambda path:
                                 SimpleNamespace(sub_file_entries=entries) if path == logs.DIRECTORY else None)
        container = SimpleNamespace(number_of_volumes=1, get_volume=lambda i: volume)
        self.assertIsNone(logs.newest(volume))
        text = b"== waiting 75 seconds before first sample\n"
        for i, name in enumerate(("start-20261226-210000.log", "start-20261226-120000.log",
                                  "../outside.log", "start-20261226-230000.log")):
            entries.append(SimpleNamespace(identifier=i, name=name, size=len(text), read=lambda n: text,
                                           file_mode=stat.S_IFLNK if i == 3 else stat.S_IFREG))
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp)
            path = logs.copy_log(container, dest)
            self.assertEqual(path.name, entries[1].name)
            self.assertEqual(path.read_bytes(), text)
            self.assertRaises(FileExistsError, logs.copy_log, container, dest)
            entries[1].size = logs.MAX_LOG + 1
            self.assertRaises(SystemExit, logs.copy_log, container, dest)


if __name__ == "__main__":
    unittest.main()
