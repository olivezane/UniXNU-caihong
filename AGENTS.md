# Agent guide: OPD2404, macOS only

**Read `CLAUDE.md` first.** It holds the rules for this tablet, what needs the owner's yes and how to build. No earlier
authorization from breezeczz's repository applies here.

**Stock firmware first:** before any work on hardware or boot firmware, read what this tablet's stock firmware does there. `CLAUDE.md` lists where each
part is on the computer. Do not guess values.

| Task | Read |
| --- | --- |
| Every change | The stock firmware for that hardware, the area in `porting.toml`, its topic and the open problems in `HANDOFF.md`, and `CHANGES.md` |
| Hardware or driver | [Porting steps](https://unixnu.com/porting/steps), [driver adaptation](https://unixnu.com/porting/drivers) and the page of the area |
| Standby, charging, frequencies | [Power, thermal and sleep](https://unixnu.com/porting/power) |
| Display and GPU | `docs/caihong-dpu.md`, `docs/gpu-acceptance-criteria.md` (measured on breezeczz's tablet), [display](https://unixnu.com/porting/display), [GPU](https://unixnu.com/porting/gpu), [LLM-Docs](https://github.com/UniXNU/LLM-Docs) (measured on `sheng`) |
| Faults inside macOS | `docs/debugging.md` |
| Repository and record | [Device repository](https://unixnu.com/porting/device-repository), [porting records](https://unixnu.com/porting/records) |

Hardware addresses, firmware hashes and partition geometry come from this tablet only. Keep the 16 KiB CPU pages and pointer authentication; never change the
macOS system image to hide a missing driver. The steps for a change are in `CLAUDE.md`, "Steps for a change".

breezeczz's repository is only a reference, up to v519: `git show 83d6ea5:AGENTS.md`, `git show 83d6ea5:porting.toml`. Do not merge it or read newer versions (`CLAUDE.md`, "Reference port").
