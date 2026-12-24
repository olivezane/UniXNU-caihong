# Agent guide: OPD2404, macOS only

**Read `CLAUDE.md` first.** It holds the rules for this tablet, what needs the owner's yes, the local changes and the current state. No earlier
authorization from breezeczz's repository applies here.

| Task | Read |
| --- | --- |
| Every change | The area in `porting.toml`, then the newest sections of `HANDOFF.md` |
| Hardware or driver | [Porting steps](https://unixnu.com/porting/steps), [driver adaptation](https://unixnu.com/porting/drivers) and the page of the area |
| Standby, charging, frequencies | [Power, thermal and sleep](https://unixnu.com/porting/power) |
| Display and GPU | `docs/caihong-dpu.md`, `docs/gpu-acceptance-criteria.md` (measured on breezeczz's tablet) |
| Repository and record | [Device repository](https://unixnu.com/porting/device-repository), [porting records](https://unixnu.com/porting/records) |

Hardware addresses, firmware hashes and partition geometry come from this tablet only. Keep the 16 KiB CPU pages and pointer authentication; never change the
macOS system image to hide a missing driver. The steps for a change are in `CLAUDE.md`, "Steps for a change".

breezeczz's own guide and record: `git show upstream/main:AGENTS.md`, `git show upstream/main:porting.toml`.
