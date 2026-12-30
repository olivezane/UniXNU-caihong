"""Unit checks for the per-installation Apple identity and V3 NVRAM injection."""

import json
import os
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "sources/UniXNU/scripts"))
import pad_adt_identity as adt_identity
from unixnu.devicetree import node


def base_adt():
    chosen = node("chosen", [
        ("unique-chip-id", struct.pack("<Q", 0x4F504432)),
        ("nvram-bank-size", struct.pack("<I", 8192)),
        ("nvram-bank-count", struct.pack("<I", 1)),
        ("nvram-current-bank", struct.pack("<I", 0)),
        ("nvram-proxy-data", bytes(8192)),
    ])
    root = node("device-tree", [
        ("model", b"Mac17,11\0"),
        ("target-type", b"K114c\0"),
        ("target-sub-type", b"K114cAP\0"),
        ("compatible", b"K114cAP\0"),
        ("serial-number", b"OLD\0"),
    ], [chosen, node("product", [("product-name", b"OnePlus Pad Pro\0")])])
    return bytearray(root)


class AppleIdentity(unittest.TestCase):
    def test_identity_is_persisted_and_validated(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "identity.json"
            first = adt_identity.ensure_apple_identity(path)
            second = adt_identity.ensure_apple_identity(path)
            self.assertEqual(first, second)
            self.assertRegex(first["serial"], r"^[0-9A-Z]{10}$")
            self.assertRegex(first["mlb"], r"^[0-9A-Z]{17}$")
            self.assertEqual(json.loads(path.read_text()), first)
            path.write_text('{"serial":"bad","mlb":"0123456789ABCDEFG"}')
            with self.assertRaises(ValueError):
                adt_identity.ensure_apple_identity(path)

    def test_apply_is_idempotent_and_publishes_nvram(self):
        tree = base_adt()
        identity = {"serial": "ABCDEFGHJK", "mlb": "0123456789ABCDEFG"}
        adt_identity.apply_board_identity(tree, identity=identity)
        once = bytes(tree)
        adt_identity.apply_board_identity(tree, identity=identity)
        self.assertEqual(bytes(tree), once)
        nodes = {}
        adt_identity._walk_adt(tree, 0, (), nodes)
        root, chosen = nodes[()][3], nodes[("chosen",)][3]

        def value(props, key):
            off, size = props[key]
            return bytes(tree[off:off + size])

        self.assertEqual(value(root, "serial-number"), b"ABCDEFGHJK\0")
        self.assertEqual(value(root, "mlb-serial-number"), b"0123456789ABCDEFG\0")
        rom = adt_identity.derived_wifi_mac(tree)
        self.assertEqual(rom[0] & 1, 0)
        self.assertEqual(rom[0] & 2, 2)
        self.assertEqual(value(chosen, "mac-address-wifi0"), rom)
        bank = value(chosen, "nvram-proxy-data")
        self.assertEqual(len(bank), adt_identity.NVRAM_V3_BANK_SIZE)
        self.assertEqual(struct.unpack_from("<I", value(chosen, "nvram-bank-size"))[0], len(bank))
        self.assertEqual(struct.unpack_from("<I", value(chosen, "nvram-raw"))[0], 0)
        variables = adt_identity.v3_nvram_variables(bank)
        self.assertEqual(variables[(adt_identity.NVRAM_APPLE_GUID, "MLB")], identity["mlb"].encode())
        self.assertEqual(variables[(adt_identity.NVRAM_APPLE_GUID, "ROM")], rom)

    def test_display_without_camera_area(self):
        tree = bytearray(node("device-tree", [("model", b"Mac17,11\0")], [node("chosen", []), node("product", [
            ("artwork-device-subtype", struct.pack("<I", 1986)), ("partially-occluded-display", struct.pack("<I", 1)),
            ("oled-display", struct.pack("<I", 1))])]))
        before = bytes(tree)
        adt_identity.drop_board_camera_cutout(tree)
        nodes = {}
        adt_identity._walk_adt(tree, 0, (), nodes)
        value = {key: struct.unpack_from("<I", tree, at)[0] for key, (at, size) in nodes[("product",)][3].items() if size == 4}
        self.assertEqual(value, {"artwork-device-subtype": 0, "partially-occluded-display": 0, "oled-display": 1})
        self.assertEqual(len(tree), len(before))
        once = bytes(tree)
        adt_identity.drop_board_camera_cutout(tree)
        self.assertEqual(bytes(tree), once)

    def test_every_device_tree_loses_the_camera_area(self):
        for name in ("build_pad_storage_payload.py", "stage_pad_charger.py", "stage_pad_dualmode.py"):
            self.assertRegex((ROOT / "scripts" / name).read_text(), r"\n +drop_board_camera_cutout\(")

    def test_v3_parser_checks_crc_and_tail(self):
        bank = adt_identity.v3_nvram_bank("0123456789ABCDEFG", bytes(6))
        variables = adt_identity.v3_nvram_variables(bank)
        self.assertEqual(variables[(adt_identity.NVRAM_APPLE_GUID, "ROM")], bytes(6))
        broken = bytearray(bank)
        broken[24 + 36 + 4] ^= 1
        with self.assertRaises(ValueError):
            adt_identity.v3_nvram_variables(broken)


if __name__ == "__main__":
    unittest.main()
