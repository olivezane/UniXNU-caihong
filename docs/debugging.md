# 在 macOS 里调试

连接平板、读取启动记录和处理突然重启的方法见 [CLAUDE.md](../CLAUDE.md) 的 Working on the tablet。这里只写 macOS 里的排查技巧，来自 breezeczz 的调试记录。

## 能连上，但黑屏或界面卡死

提交一个空的 Metal 任务，看驱动报什么错。不需要 Xcode：

```bash
NATIVE_METAL_DIAG=1 NATIVE_METAL_DUMP_COMMIT=1 osascript -l JavaScript -e '
ObjC.import("Metal");
var d = $.MTLCreateSystemDefaultDevice(), cb = d.newCommandQueue.commandBuffer;
cb.commit; cb.waitUntilCompleted;
console.log(d.name.js + " status=" + cb.status);'
```

确认当前装的是哪个 Metal 驱动：

```bash
codesign -dvvv /System/Library/Extensions/NativeAdrenoMetal.bundle 2>&1 | grep -E 'CDHash|Identifier'
```

查看 GPU 频率、温度和错误计数（`TempDeciC` 的单位是 0.1°C）：

```bash
ioreg -r -c IOAccelerator -d 1 | grep -iE 'CaihongGpuTiming|CaihongFenceTiming'
```

## 看门狗

`hw.opd2404_watchdog_arm_sec` 是一次性倒计时，**到时间没有续期，平板就会硬复位**。写入需要 root，先问机主。

- 长时间测试每 20 秒重新写入一次 90。
- 脚本退出时写 0 解除，用 `trap ... EXIT` 保证一定执行。

## 自动操作界面

| 不要用 | 原因 | 改用 |
| --- | --- | --- |
| 平板上的 `python3`、`strings` | 弹出安装开发工具的窗口 | 在电脑上处理，或用系统自带的 `perl`、`osascript` |
| 扫描 `~/Library` | 弹出隐私授权 | 只读已知的文件 |
| 用 AppleScript 设置 App Store 的窗口大小 | `osascript` 一直卡住 | `open -a "App Store"` |
| 把网址作为参数传给 Safari 的可执行文件 | 被当成本地文件 | `open -a Safari 网址` |
| `make new Finder window` | 容易报错 -10000 | `open 目录`，再移动窗口 |

`screencapture -x` 得到的是 3000×2120 的原始像素。
