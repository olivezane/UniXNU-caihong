# 编译工具

在 Linux 上编译 arm64e 内核、驱动和 macOS 程序的工具。基础工具在 `/opt/unixnu-linux`，这里的脚本不会修改它。

## 编译器

```bash
python3 toolchain/build.py --jobs 16
```

生成 `sources/llvm-pad`、`.cache/llvm-pad-build` 和 `.cache/pad-toolchain`。`private/env.sh` 应把 `UNIXNU_TOOLCHAIN` 设为 `.cache/pad-toolchain` 的绝对路径。

`llvm-pad.patch` 基于 LLVM `58c46bae21181fb4240cf964461bea738d96d50e`，已包含 UniXNU 的 `llvm-xnu-builtin-type.patch`。

- `__ptrauth` 的第四个参数支持 `"authenticates-null-values"`，只能用于指针。用于整数，或用于需要静态初始化空值的对象时会报错。
- 它只覆盖所选 XNU 源码用到的语法，不能代替完整的 Apple Clang。
- 包装器统一了内核的部署目标、函数指针签名方式和 block 描述符签名。`IOHIDFamily` 向 `OSAction` 传递 block 时依赖后者。
- LLVM 写出的 Mach-O 缺少内核 ABI 标记，预链接脚本会补成 `0xc0000002`，不改动指令和签名。

## 启动工具和签名

```bash
python3 toolchain/prepare_macos_boot_tools.py
```

- 编译 Linux 版 `ldid`。`ldid-pad.patch` 使用 16 KiB 签名页，文件头也按同样的大小对齐，否则第一页的哈希会算错。
- cctools 链接器支持 arm64e，但不能读取 TAPI 文件。脚本从系统 dyld 缓存生成一个只含两个符号的 libSystem 链接桩，它只在链接时使用，不会装进平板。
- `scripts/build_pad_boot_runtime.py` 用这些工具编译并签名 `apfs_boot_util.c`，核对全部哈希后加入信任列表。

内核专用的 `codesign` 是空操作，不能用来给 macOS 程序签名。
