# GPU 与性能验收

一次完整的图形和性能测试怎么做，怎样算通过。**只在机主明确要求时运行。** 这台平板没有跑过完整验收。

参考成绩来自 breezeczz 的平板，取自 v415–v519 中的最好成绩，条件不完全相同，只能用来判断数量级。要判断有没有变慢，应在这台平板上用同样的温度、画质和分辨率比较新旧两个版本。

## 每一项都要满足

1. `hw.opd2404_gpu_fault_reset` 为 0，`CaihongGpuGovernor` 的 `RecoverHangs` 没有增加。
2. WindowServer 日志没有命令缓冲区失败或 fence 超时。
3. 被测程序没有崩溃、卡死、着色器编译失败或校验失败。
4. `UBWC_STATUS` 的错误数没有增加。
5. 截图用眼睛看过，不能只看退出码。
6. 记录电池温度（`hw.opd2404_charger_status` 的 `temp`）。机身蓄热会让游戏相差 2–5 FPS，只看 GPU 温度看不出来。

```bash
/usr/bin/log show --last 20m --style compact --predicate 'process == "WindowServer" AND (eventMessage CONTAINS "command buffer completion" OR eventMessage CONTAINS "wait_fence" OR eventMessage CONTAINS "fault")'
```

## 测试项

| 项目 | 怎么测 | 通过标准 | 参考成绩 |
| --- | --- | --- | --- |
| 桌面 | 桌面、访达、Safari、调度中心各截一张图；全部压测结束后再截一次 | 没有花屏、白壁纸、黑色 Dock | — |
| 《赛博朋克 2077》 | `Cyberpunk2077 -benchmark`，1024×724，FSR2 参数 3，低画质 | 跑完并生成 `summary.json` | 平均 38.3 FPS（电池 25°C），42.1（18°C 以下） |
| 3DMark Steel Nomad Light | 2560×1440，60 秒 | 跑完，画面正常 | 12.5 FPS；连续压测后 11.6 |
| 3DMark Wild Life Extreme | 3840×2160，60 秒 | 跑完，画面正常 | 26.6 FPS；连续压测后 20.8 |
| Geekbench 6 | `--gpu metal`，再 `--cpu` | GPU 8 项、CPU 单核和多核各 16 项全部通过 | — |
| llama.cpp | `llama-bench -ngl 99 -p 512 -n 128`，再加 `-fa 1`；CPU 用 `-ngl 0 -t 1,4,6,8` | 没有编译错误，结束后桌面正常 | GPU 读入 15.0 t/s、生成 9.0 t/s；CPU 4 线程 29.5 t/s |
| 7-Zip | `7zz b -mmt1`，再 `7zz b` | CPU 利用率至少 700% | 6,730 / 36,413 MIPS |
| 动画和全屏 | `PadDesktopAnimAudit`；`PadFsProbe --light --rounds 2`，再 `--heavy` | 全部场景跑完 | 移动窗口 139.6 fps；进入全屏 632 ms，重页面 781 ms |
| 浏览器 | `PadWebBench speedometer OUT.json`，再 `motionmark` | 页面没有崩溃 | 18.7；1817（60 fps） |
| 显示输出 | `PadDisplayBench scaled` | 720 帧全部锁存，没有错误 | 120 Hz 模式 119.7 Hz |

llama.cpp 用 Qwen2.5-1.5B-Instruct Q4_K_M。

## 容易误判的地方

- **Wild Life Extreme 的 28.9–29.3 FPS 是错误成绩。** v319–v357 的着色器编译器对负偏移用了无符号右移，跳过了部分计算。
- llama.cpp 的 Metal 着色器按 32 宽 SIMD 编写，Adreno 750 是 64 宽，生成的文字不一定正确。这一项看稳定性和速度，不看内容。
- Chrome 和 Safari 的 MotionMark 使用不同的帧率目标，不能直接比较。
- 截图会拖慢游戏，对照测试中两边都不要截图。
- 截图放在用户目录，不要放 `/tmp`，重启后会丢失。
