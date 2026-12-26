#!/usr/bin/env python3
"""read_hardware_log.py FILE...: the state of the functions that were added without the tablet, from package/hardware-log records."""
import re
import sys


def sections(text):
    """The last value of each name."""
    found = {}
    for part in re.split(r"^-- ", text, flags=re.M)[1:]:
        name, _, value = part.partition("\n")
        found[name.strip()] = re.split(r"^== ", value, flags=re.M)[0]
    return found


def number(text, pattern):
    match = re.search(pattern, text)
    return int(match[1]) if match else None


def judge(values):
    touch, camera = values.get("input_status", ""), values.get("camera_status", "")
    sleep = values.get("sleep_status", "")
    mode = number(touch, r"\bgpi=(\d+)")
    words = {None: "no value", 0: "not tried", 1: "in use", 2: "refused at the start, pins used", 3: "failed later, pins used"}
    error, transfers = number(touch, r"gpi_error=(-?\d+)"), number(touch, r"gpi_transfers=(\d+)")
    failures, load = number(touch, r"gpi_failures=(\d+)"), number(touch, r"fw_load_ms=(\d+)")
    yield ("touch over the SPI engine", mode == 1 and error == 0 and failures == 0 and (transfers or 0) > 0,
           f"{words.get(mode, mode)}, error {error}, transfers {transfers}, failures {failures}, firmware load {load} ms")
    large, worst = number(camera, r"1080p=(\d+) frames"), number(camera, r"1080p=.*worst (\d+)")
    yield ("camera at 1080p", None if not large else worst is not None and worst < 33000,
           f"{large} pictures, slowest conversion {worst} us (30 a second need less than 33000)")
    wifi, charger = values.get("wifi_status", ""), values.get("charger_status", "")
    saving, lost = number(wifi, r"power_save=(-?\d+)"), number(wifi, r"power_save=-?\d+ lost=(\d+)")
    says = {0: "off", 1: "on", 2: "given up after lost links or refused"}.get(saving, "no value")
    yield ("Wi-Fi power saving", None if saving in (None, 0) else saving == 1, f"{says}, links lost lately {lost}")
    offers = re.search(r"offers wifi(\d+) (\d+)MHz; in use he=(\d) eht=(\d) (\d+)MHz at (\d+); (country[^;]*)", wifi)
    if offers:
        standard, width, he, eht, used = (int(offers[n]) for n in range(1, 6))
        in_use = 7 if eht == 1 else 6 if he == 1 else min(standard, 5)
        yield ("Wi-Fi speed against the access point", used >= width and in_use >= standard,
               f"it offers Wi-Fi {standard} at {width} MHz, in use Wi-Fi {in_use} or older at {used} MHz, {offers[6]} MHz, {offers[7]}")
    else:
        yield ("Wi-Fi speed against the access point", None, "not joined in this record")
    cycles = number(charger, r"batt_cycles=(-?\d+)")
    source = re.search(r"\bcc_source=(\w+)", charger)
    label = source[1] if source else "property 15"
    # 0 is believed only when the same answer of the gauge carries a full charge near the 9230 mAh of the stock device tree.
    full = number(charger, r"gauge_full=(-?\d+)")
    placed = full is not None and 0.5 * 9230 < full < 1.2 * 9230
    yield ("battery cycle count", None if cycles is None else label != "fallback" and (cycles > 0 or cycles == 0 and placed),
           f"{cycles if cycles is not None and cycles >= 0 else 'unavailable'} ({label}, full charge {full} mAh)")
    fed = re.search(r"fed=(\d+) bytes result=(.*)", values.get("random", ""))
    yield ("random numbers from the chip", None if not fed else fed[2] == "good", fed[0] if fed else values.get("random", "no value").strip())
    refused, parked = number(sleep, r"deep=.*refused=(\d+)"), number(sleep, r"enters=(\d+)")
    trouble, enter = number(sleep, r"exit_error=(-?\d+)"), number(sleep, r"enter_error=(-?\d+)")
    deep = number(sleep, r"deep=.mode=(\d+)")
    yield ("storage link parked for the deepest standby", None if not parked and not refused else not trouble and not refused,
           f"mode {deep}, parked {parked} times, refused {refused}, enter error {enter}, exit error {trouble}")


def progress(text):
    if not text.startswith("== waiting ") or "\n== first sample finished " in text:
        return
    markers = re.findall(r"^== reading ([a-z0-9_+]+) (\d\d:\d\d:\d\d)$", text, re.M)
    if markers:
        name, when = markers[-1]
        return f"first sample incomplete, last saved marker before {name} at {when}"
    return "first sample incomplete, no saved read marker"


def main():
    for path in sys.argv[1:]:
        with open(path, errors="replace") as stream:
            text = stream.read()
        print(path)
        if detail := progress(text):
            print(f"  LOOK {detail}")
        for name, good, detail in judge(sections(text)):
            print(f"  {'--   ' if good is None else 'ok   ' if good else 'LOOK '} {name}: {detail}")


if __name__ == "__main__":
    main()
