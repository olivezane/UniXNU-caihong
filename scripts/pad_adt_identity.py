#!/usr/bin/env python3
"""Inject the board's Apple identity and NVRAM into the ADT.

The model, target and product fields come from the macOS profile's Mac17,11
identity.  Each installation also gets its own Apple-format serial and MLB,
persisted in the ignored private/opd2404-apple-identity.json so updates keep
the same Apple device identity.  The ADT root publishes serial-number and
mlb-serial-number; /chosen carries a V3 NVRAM bank with the MLB and ROM
variables IODTNVRAM reads from Apple hardware.

The ECID (/chosen/unique-chip-id) is left alone: it also seeds the software
AppleKeyStore key and the Wi-Fi address, so changing it would invalidate the
existing Keychain and network state.
"""
import json
import os
import re
import secrets
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APPLE_IDENTITY = ROOT / "private/opd2404-apple-identity.json"
ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"
SERIAL_LEN = 10
MLB_LEN = 17

NVRAM_V3_SIGNATURE = 0x4E565633  # 'NVV3'
NVRAM_V3_VERSION = 1
NVRAM_V3_BANK_SIZE = 0x10000
NVRAM_V3_SYSTEM_SIZE = 0x4000
NVRAM_V3_COMMON_SIZE = 0xC000
NVRAM_APPLE_GUID = bytes.fromhex("4D1EDE0538C74A6A9CC64BCCA8B38C14")


def _walk_adt(data, start, path=(), nodes=None):
    count, children = struct.unpack_from("<II", data, start)
    pos = start + 8
    properties = {}
    for _ in range(count):
        key, length = struct.unpack_from("<32sI", data, pos)
        length &= 0x7FFFFFFF
        pos += 36
        if pos + length > len(data):
            raise ValueError("Truncated board ADT")
        properties[key.rstrip(b"\0").decode()] = (pos, length)
        pos += (length + 3) & ~3
    props_end = pos
    name_prop = properties.get("name")
    name = bytes(data[name_prop[0]:name_prop[0] + name_prop[1]]).rstrip(b"\0").decode() if name_prop else ""
    cur_path = (*path, name) if path or name != "device-tree" else ()
    for _ in range(children):
        pos = _walk_adt(data, pos, cur_path, nodes)[0]
    if nodes is not None and len(cur_path) <= 2:
        nodes[cur_path] = (start, count, props_end, properties)
    return pos, count, props_end, properties


def set_adt_property(data, node_path, key, blob):
    """Replace or insert one property on an ADT node, updating the tree length."""
    if not isinstance(data, bytearray):
        raise TypeError("Expected mutable bytearray ADT")
    if not re.fullmatch(r"[A-Za-z0-9,._+-]{1,31}", key):
        raise ValueError(f"Unexpected ADT property name {key!r}")
    nodes = {}
    if _walk_adt(data, 0, (), nodes)[0] != len(data):
        raise ValueError("Unexpected ADT length before property update")
    node = nodes.get(tuple(node_path))
    if node is None:
        raise ValueError(f"Missing ADT node {'/'.join(node_path) or '/'}")
    start, count, props_end, properties = node
    if key in properties:
        offset, length = properties[key]
        old_padded = (length + 3) & ~3
        new_padded = (len(blob) + 3) & ~3
        header = offset - 36
        data[header:offset + old_padded] = (
            struct.pack("<32sI", key.encode(), len(blob)) + blob + bytes(new_padded - len(blob)))
    else:
        packed = struct.pack("<32sI", key.encode(), len(blob)) + blob + bytes(-len(blob) % 4)
        struct.pack_into("<I", data, start, count + 1)
        data[props_end:props_end] = packed
    if _walk_adt(data, 0)[0] != len(data):
        raise ValueError(f"Corrupted ADT after setting {key}")


def _valid_code(value, length, label):
    if not isinstance(value, str) or len(value) != length or any(c not in ALPHABET for c in value):
        raise ValueError(f"Invalid {label} in Apple identity")
    return value


def load_apple_identity(path=APPLE_IDENTITY):
    raw = json.loads(Path(path).read_text())
    return {
        "serial": _valid_code(raw.get("serial"), SERIAL_LEN, "serial"),
        "mlb": _valid_code(raw.get("mlb"), MLB_LEN, "MLB"),
    }


def ensure_apple_identity(path=APPLE_IDENTITY):
    """Return the tablet's persisted Apple identity, generating it once."""
    path = Path(path)
    if path.exists():
        return load_apple_identity(path)
    identity = {
        "serial": "".join(secrets.choice(ALPHABET) for _ in range(SERIAL_LEN)),
        "mlb": "".join(secrets.choice(ALPHABET) for _ in range(MLB_LEN)),
    }
    _valid_code(identity["serial"], SERIAL_LEN, "serial")
    _valid_code(identity["mlb"], MLB_LEN, "MLB")
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    temporary = path.with_name(f".{path.name}.tmp.{os.getpid()}")
    fd = os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    try:
        os.write(fd, (json.dumps(identity, indent=2) + "\n").encode())
        os.fsync(fd)
    finally:
        os.close(fd)
    try:
        os.replace(temporary, path)
    except BaseException:
        temporary.unlink(missing_ok=True)
        raise
    return identity


def derived_wifi_mac(data):
    """Same address the Wi-Fi driver derives from /chosen/unique-chip-id."""
    nodes = {}
    if _walk_adt(data, 0, (), nodes)[0] != len(data):
        raise ValueError("Invalid ADT")
    offset, length = nodes[("chosen",)][3]["unique-chip-id"]
    ident = bytes(data[offset:offset + length])
    if len(ident) < 8 or not any(ident):
        raise ValueError("Missing /chosen/unique-chip-id")
    seed = int.from_bytes(ident[:8], "little")
    value = 0xCBF29CE484222325
    for i in range(8):
        value = ((value ^ ((seed >> (8 * i)) & 0xFF)) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    mac = bytearray((value >> (8 * i)) & 0xFF for i in range(6))
    mac[0] = (mac[0] & 0xFE) | 0x02
    return bytes(mac)


def _v3_entry(name, value):
    name_bytes = name.encode() + b"\0"
    header = struct.pack("<HBBIII16sI", 0x55AA, 0x7F, 0, 0, len(name_bytes), len(value),
                         NVRAM_APPLE_GUID, zlib.crc32(value) & 0xFFFFFFFF)
    return header + name_bytes + value


def v3_nvram_bank(mlb, rom):
    """A fresh Apple Silicon V3 NVRAM bank holding the given MLB and ROM."""
    image = bytearray(b"\xff" * NVRAM_V3_BANK_SIZE)
    struct.pack_into("<IIIBBBBII", image, 0, NVRAM_V3_SIGNATURE, NVRAM_V3_BANK_SIZE, 1,
                     0, 0, NVRAM_V3_VERSION, 0, NVRAM_V3_SYSTEM_SIZE, NVRAM_V3_COMMON_SIZE)
    offset = 24
    for name, value in (("MLB", mlb.encode()), ("ROM", bytes(rom))):
        entry = _v3_entry(name, value)
        image[offset:offset + len(entry)] = entry
        offset += len(entry)
    return bytes(image)


def v3_nvram_variables(bank):
    """Parse active V3 NVRAM variables as {(guid, name): value}; checks CRCs."""
    signature, size, _generation, _state, _flags, version, _reserved, system_size, common_size = \
        struct.unpack_from("<IIIBBBBII", bank, 0)
    if (signature != NVRAM_V3_SIGNATURE or size != len(bank) or version != NVRAM_V3_VERSION
            or system_size + common_size != len(bank)):
        raise ValueError("Invalid V3 NVRAM header")
    variables = {}
    offset = 24
    while offset + 36 <= len(bank):
        if all(b in (0x00, 0xFF) for b in bank[offset:offset + 36]):
            break
        start, state, _reserved, _attributes, name_size, data_size = \
            struct.unpack_from("<HBBIII", bank, offset)
        if start != 0x55AA or state != 0x7F or name_size < 2:
            raise ValueError("Invalid V3 NVRAM variable")
        end = offset + 36 + name_size + data_size
        if end > len(bank):
            raise ValueError("Truncated V3 NVRAM variable")
        guid = bytes(bank[offset + 16:offset + 32])
        crc = struct.unpack_from("<I", bank, offset + 32)[0]
        name = bytes(bank[offset + 36:offset + 36 + name_size])
        value = bytes(bank[offset + 36 + name_size:end])
        if name[-1] != 0 or zlib.crc32(value) & 0xFFFFFFFF != crc:
            raise ValueError("Invalid V3 NVRAM variable name or CRC")
        variables[(guid, name[:-1].decode())] = value
        offset = end
    return variables


def apply_board_identity(data, *, identity=None, path=APPLE_IDENTITY):
    """Publish the persisted Apple identity and V3 NVRAM on the ADT."""
    if not isinstance(data, bytearray):
        raise TypeError("Expected mutable bytearray ADT")
    identity = ensure_apple_identity(path) if identity is None else identity
    serial = _valid_code(identity.get("serial"), SERIAL_LEN, "serial")
    mlb = _valid_code(identity.get("mlb"), MLB_LEN, "MLB")
    rom = derived_wifi_mac(data)
    set_adt_property(data, (), "serial-number", serial.encode() + b"\0")
    set_adt_property(data, (), "mlb-serial-number", mlb.encode() + b"\0")
    set_adt_property(data, ("chosen",), "mac-address-wifi0", rom)
    set_adt_property(data, ("chosen",), "nvram-bank-size", struct.pack("<I", NVRAM_V3_BANK_SIZE))
    set_adt_property(data, ("chosen",), "nvram-bank-count", struct.pack("<I", 1))
    set_adt_property(data, ("chosen",), "nvram-current-bank", struct.pack("<I", 0))
    set_adt_property(data, ("chosen",), "nvram-raw", struct.pack("<I", 0))
    set_adt_property(data, ("chosen",), "nvram-proxy-data", v3_nvram_bank(mlb, rom))
    return identity


def add_board_syscfg_v2(data):
    """Ensure /chosen publishes a valid empty syscfg-v2-data header."""
    if not isinstance(data, bytearray):
        raise TypeError("Expected mutable bytearray ADT")
    blob = struct.pack("<6I", 0x53436667, 24, 24, 0x00020000, 0, 0)
    nodes = {}
    if _walk_adt(data, 0, (), nodes)[0] != len(data):
        raise ValueError("Unexpected ADT length before syscfg-v2-data insertion")
    chosen = nodes.get(("chosen",))
    if chosen is None:
        raise ValueError("Missing /chosen node in board ADT")
    _, _, _, properties = chosen
    if "syscfg-v2-data" in properties:
        off, length = properties["syscfg-v2-data"]
        if bytes(data[off:off + length]) != blob:
            raise ValueError("Existing ADT syscfg-v2-data differs from expected empty header")
        return blob
    set_adt_property(data, ("chosen",), "syscfg-v2-data", blob)
    return blob


def add_board_soc_name(data, *, soc_name="Qualcomm Snapdragon 8 Gen 3"):
    """Ensure /product publishes the genuine OPD2404 SM8650 SoC name."""
    if not isinstance(data, bytearray):
        raise TypeError("Expected mutable bytearray ADT")
    if not soc_name or not all(32 <= ord(ch) < 127 for ch in soc_name) or len(soc_name) > 63:
        raise ValueError(f"Unexpected board SoC name {soc_name!r}")
    blob = soc_name.encode() + b"\0"
    nodes = {}
    if _walk_adt(data, 0, (), nodes)[0] != len(data):
        raise ValueError("Unexpected ADT length before product-soc-name insertion")
    product = nodes.get(("product",))
    if product is None:
        raise ValueError("Missing /product node in board ADT")
    properties = product[3]
    if "product-soc-name" in properties:
        off, length = properties["product-soc-name"]
        if bytes(data[off:off + length]) != blob:
            raise ValueError("Existing ADT product-soc-name differs from board SoC name")
        return soc_name
    set_adt_property(data, ("product",), "product-soc-name", blob)
    return soc_name


def drop_board_camera_cutout(data):
    """Tell macOS that this display is a plain rectangle.

    The profile's /product describes the MacBook Pro display of Mac17,11, with a camera area in the middle of the top
    edge.  CoreUI (CUICreateDisplayShapeAndComputeCornerRadius) looks its shape up as "Eraserhead_<artwork-device-subtype>",
    and WindowServer keeps 85 pixels at the top free for it: a high menu bar, and a smaller picture with black borders in
    every turned position.  Without a subtype there is no shape.
    """
    if not isinstance(data, bytearray):
        raise TypeError("Expected mutable bytearray ADT")
    nodes = {}
    if _walk_adt(data, 0, (), nodes)[0] != len(data):
        raise ValueError("Unexpected ADT length before display shape update")
    if ("product",) not in nodes:
        raise ValueError("Missing /product node in board ADT")
    properties = nodes[("product",)][3]
    for key in ("artwork-device-subtype", "partially-occluded-display"):
        if key in properties:
            offset, length = properties[key]
            data[offset:offset + length] = bytes(length)
