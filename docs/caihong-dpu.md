# 显示控制器（DPU）

SM8650 DPU 10.0 的工作方式、约束和诊断方法。除非注明，数据和结论都来自 breezeczz 的平板（v373–v519），不是这台平板的测试结果。这台平板的状态见 [HANDOFF.md](../HANDOFF.md)。

## 基本情况

- 内屏由左右两路 INTF 驱动，每路 1500×2120。DSC 1.2 切片 750×20，链路 8 bpc。
- 内核页 16 KiB，DPU 的 SMMU 用 4 KiB 叶页。
- 首帧继承固件建立的电源和 PHY 状态。四个编码器的寄存器能推出一致的 PPS 时，才允许在唤醒时重新编程。
- 128 字节 PPS 加包头超过命令 FIFO，因此走独立的只读映射。
- `scripts/prepare_pad_dpu.py` 从本机设备树校验屏幕拓扑和 DSI 命令。

## 画面同步

GPU 写和 DPU 读同一块内存，两个方向都要保护。

| 方向 | 做法 |
| --- | --- |
| 扫描前 | 只等待写过这块表面的最后一个 GPU 任务，不等整个队列 |
| 写入前 | 先确认两路接口都已离开这块缓冲区，最多等 250 ms，超时返回错误，不允许覆盖 |

- 比较的是整段映射的每个物理页。只检查首页或采样页，会漏掉只映射表面内部一小段的情况。
- 全设备有映射重叠，不等于当前画面有风险。确认重叠与所有图层无关后，仍按表面等待。
- 查询结果不可靠时退回保守等待：索引退化、页表不完整、缺少写目标、GPU 正在恢复。
- 拿不到 GPU 调度锁不代表 GPU 停了。锁忙时保留队首画面，等完成通知或定时器再查。看门狗也要先看完成任务数有没有增加，再判断是否卡死。
- GPU 恢复后，要等两条队列都越过恢复时的提交边界，才重新按表面判断。

## UBWC 压缩

- **bank 位必须一致。** GPU 和显示源管线用最高 bank 位 16，固件的全局配置却是 15（`0x102e`），要改为 `0x103e`。只看桌面发现不了：行距 12032 不触发这处地址异或，行距 4096 的游戏画面才会花。
- 解码器版本和三个全局寄存器都验证通过，新表面才能选 UBWC。
- 不能只放宽尺寸检查后原地改写，因为压缩元数据需要额外空间。1024×724 BGRA 就多出 61,440 字节。
- 未缩放但带伴生压缩缓冲区的表面，同样需要写入保护（v404）。
- 表面登记表不能重复登记。同一表面登记两次、释放一次，会永久占用一个槽，槽位用完后会误判新表面（v518）。
- 批量把内存改为 write-combine 时必须清掉旧的 D-cache（`DC CIVAC`），否则脏缓存行会覆盖首帧（v519，`patches/xnu/opd2404-pmap-batch-wimg-flush.patch`）。

压缩和线性画面的左右半屏哈希一致。16 次游戏对照的平均帧率相差 0.04%，**没有证据表明压缩能提高帧率**。

## 提交与时序

- 几何、格式、行距、压缩状态和图层都不变时，只更新地址，不重写整条管线。缩放画面每次写寄存器从 220 次减到 15 次，视频从 284 次减到 11 次。开关是 `hw.opd2404_dpu_reuse_layout`，编译时需要 `--dpu-commit-active`。
- video mode 下不能写 `CTL_START`。
- 每个模式的取数起点设为总行数减 24。沿用固件的固定起点，30 Hz 时会提前约 25 ms 启动下一帧，曾导致整机复位。
- `mmcx.lvl`、`mx.lvl` 等电源档位由显示、摄像头、视频和 CPU 调频共用，投票必须经过 `package/PadRpmhVote.cpp` 汇总。
- DPU 频率活跃时最低 325 MHz，按需升到 402 或 514 MHz。

## 颜色、HDR 和翻转

| 开关 | 取值 |
| --- | --- |
| `hw.opd2404_dpu_igc`、`hw.opd2404_dpu_gamut` | 0–4，其中 3 是原厂 Display P3 校准，4 是原厂 HDR 校准 |
| `hw.opd2404_dpu_dither` | 0–4，默认 4：8 位桌面不抖动，10 位和 HDR 自动开启 |
| `hw.opd2404_dpu_hsic`、`hw.opd2404_dpu_dim` | 色相饱和度、调暗 |

原厂校准来自平板自己的 vendor 分区，按平板数据处理，不进仓库。

macOS 27.3 (26C62，本机的 26C91 接口表相同) 在 `IOMobileFramebufferLegacy` 的 `request + 0x268 + l*4` 给出变换：

| 值 | 含义 | 处理 |
| --- | --- | --- |
| 0 | 不变 | 硬件 |
| 5、4、2 | 左右翻转、上下翻转、转 180° | 未缩放的 RGB 用硬件 |
| 1、3、6、7 | 转 90°、270° 或转置 | 交给 WindowServer |

**缩放或 YUV 图层加翻转必须交给 WindowServer。** UBWC、左右翻转和 QSEED3 缩放同时开启，几帧后会锁死 `CTL0_FLUSH`。

外接 DisplayPort 的同类功能只完成了编译和属性检查，没有接显示器测过。

## 诊断

| 要看什么 | 方法 |
| --- | --- |
| 同步和路径 | `hw.opd2404_dpu_regs` 的 `FENCE_FALLBACK`、`FENCE_SCOPED`、`SCAN_WAIT`、`DPU_PATH` |
| 压缩错误 | 同上的 `UBWC_STATUS`，错误数应为 0；`UBWC_TABLE` 应满足 `added = cleared + direct + comp` |
| 实际输出 | `hw.opd2404_dpu_writeback`，两路完成且 8480 个行边界都写到才算成功 |
| GPU 停顿和恢复 | IORegistry 中 `CaihongGpuGovernor` 的 `RecoverHangs`、`RecoverRestarts`、`RecoverFails`。`hw.opd2404_gpu_fault_reset` 为 0 不能证明没有恢复过 |
| 冷复位 | `hw.opd2404_dpu_cold_reset` |

`dpu_regs` 不要放进硬件日志。计数都取前后两次的差值，避免把启动阶段的数据算进去。

测试工具用 `bash scripts/build_pad_display_bench.sh vNNN` 编译，不替换系统文件：

| 工具 | 用途 |
| --- | --- |
| `PadDisplayBench scaled [noise]` | 缩放画面的帧率和锁存 |
| `PadDisplayMedia` | NV12、P010 视频直出；`alias` 测试亮度平面内部的重叠映射 |
| `PadDpuAlias` | 独立进程制造重叠映射 |
| `PadDisplayColor` | 色彩矩阵和曲线 |
| `PadTransfer` | GPU 传输压力和回读校验 |

- 线性和压缩的对照：给测试进程设置 `NM_DISABLE_UBWC_SCANOUT=1`。
- 如果屏幕显示的是合成后的桌面，这一轮就不能算缩放直出或视频直出的测试。
- 屏幕截图正常不代表面板正常，因为截图不经过 DPU 解压，要看硬件回写。
