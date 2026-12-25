"""The decoder plug-in asks the kernel's decoders by name: both sides must agree on the names and the codecs."""
import re
import runpy
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class VideoService(unittest.TestCase):
    def setUp(self):
        self.build = runpy.run_path(str(ROOT / "scripts/build_pad_video_service.py"))
        source = (ROOT / "drivers/PadVideoService/PadVideoService.c").read_text()
        self.asked = dict(re.findall(r"case '(\w{4})': name = CFSTR\(\"paravirtualized:([\w.]+)\"\)", source))

    def test_names_are_the_kernels(self):
        added = (ROOT / "patches/iris33/caihong-av1-decode.patch").read_text()
        offered = dict(re.findall(r'\{"(\w{4})", "(com\.unixnu\.videodecoder[\w.]+)"', added))
        self.assertEqual(len(offered), 4)
        self.assertEqual(self.asked, offered)

    def test_every_listed_codec_is_handled(self):
        entries = self.build["info_plist"]()["CMClassImplementations"]
        self.assertEqual({e["CMMatchingInfo"]["VTCodecType"] for e in entries}, set(self.asked))
        self.assertEqual(len({e["CMClassImplementationID"] for e in entries}), len(entries))
        for entry in entries:
            # Below the kernel's own entries (400), so that programs which may open the decoder keep doing so themselves.
            self.assertTrue(0 < entry["CMMatchingInfo"]["VTRating"] < 400)
            self.assertIn(entry["CMFactoryFunction"] + "(", (ROOT / "drivers/PadVideoService/PadVideoService.c").read_text())


if __name__ == "__main__":
    unittest.main()
