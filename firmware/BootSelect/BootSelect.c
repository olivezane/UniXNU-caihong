// First code of the image for boot_b: an ordinary start goes to our firmware (macOS), every other start to the stock Linux kernel.
//
// The recovery partition of this tablet holds only a ramdisk (STOCK/images/recovery.img: kernel size 0). The bootloader pairs it with the kernel
// in `boot`, so an image that holds nothing but our firmware takes the recovery away. scripts/build_persistent_boot.py therefore keeps the
// stock kernel at its place and appends this file and the firmware; the kernel's first branch comes here instead of to its own entry.
//
// How the start is recognised (STOCK/images/abl.img, LinuxLoader, 0x11cbc to 0x11d6c and 0x12c30 to 0x12c94): when `recovery` has no kernel, the
// bootloader writes "androidboot.force_normal_boot=" for every start except one into recovery. On this tablet the value is 0, not 1, so only the
// presence of the key counts. Header version 4 puts it into the bootconfig behind the ramdisk, version 3 into the command line.
// Without the key, or if anything here cannot be read, the stock kernel starts: a mistake must cost macOS, never the recovery.
//
// Runs before any set-up: MMU and caches off, so only aligned accesses (-mstrict-align), no library, own stack.
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long u64;

#ifndef PAD_BOOT_SELECT_TEST
__asm__(
    ".section .text.entry, \"ax\"\n"
    ".global padBootEntry\n"
    "padBootEntry:\n"
    "    mov x19, x0\n"                         // the device tree, the only argument (arm64 boot protocol)
    "    adr x20, padBootEntry\n"
    "    adr x9, padBootStackTop\n"
    "    mov sp, x9\n"
    "    mov x29, xzr\n"
    "    bl padBootSelect\n"
    "    cbz w0, 2f\n"
    "    add x4, x20, #" PAD_STR(PAD_FIRMWARE_OFFSET) "\n"
    "    ldr x5, =" PAD_STR(PAD_FD_BASE) "\n"
    "    ldr x6, =" PAD_STR(PAD_FD_SIZE) "\n"
    "    mov x7, x5\n"
    "1:  ldp x2, x3, [x4], #16\n"
    "    stp x2, x3, [x7], #16\n"
    "    subs x6, x6, #16\n"
    "    b.ne 1b\n"
    "    b 3f\n"
    "2:  ldr x5, =" PAD_STR(PAD_KERNEL_ENTRY) "\n"     // from the start of the image
    "    ldr x6, =" PAD_STR(PAD_SELECT_OFFSET) "\n"
    "    sub x7, x20, x6\n"
    "    add x5, x7, x5\n"
    "3:  dsb sy\n"
    "    ic iallu\n"
    "    dsb sy\n"
    "    isb\n"
    "    mov x0, x19\n"
    "    mov x1, xzr\n"
    "    mov x2, xzr\n"
    "    mov x3, xzr\n"
    "    br x5\n"
    "    .ltorg\n"
    ".section .bss.stack, \"aw\", @nobits\n"
    "    .balign 16\n"
    "    .skip 4096\n"
    "padBootStackTop:\n"
    ".text\n");
#endif

enum { FDT_MAGIC = 0xd00dfeed, BEGIN_NODE = 1, END_NODE = 2, PROP = 3, NOP = 4, MAX_TREE = 8 << 20, MAX_CONFIG = 32767 };

typedef struct { const u8 *start; u64 size; } Text;

static u32 big(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 little(const u8 *p) { return (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0]; }

static int same(const u8 *data, u64 space, const char *name)    // the whole string, with its end
{
    for (u64 i = 0; i < space; ++i) {
        if (data[i] != (u8)name[i]) return 0;
        if (!name[i]) return 1;
    }
    return 0;
}

// The word at the start of an entry of the command line or bootconfig, so that "xandroidboot.mode=..." does not count.
static int holds(Text text, const char *word)
{
    for (u64 i = 0; i < text.size; ++i) {
        if (i && text.start[i - 1] != ' ' && text.start[i - 1] != '\n') continue;
        u64 n = 0;
        while (word[n] && i + n < text.size && text.start[i + n] == (u8)word[n]) ++n;
        if (!word[n]) return 1;
    }
    return 0;
}

static u64 address(Text cell)
{
    if (cell.size == 8) return (u64)big(cell.start) << 32 | big(cell.start + 4);
    return cell.size == 4 ? big(cell.start) : 0;
}

// Text behind the ramdisk: text, its size, its checksum, "#BOOTCONFIG\n". Linux allows up to 3 bytes after it (init/main.c).
static Text bootconfig(u64 start, u64 end)
{
    const Text none = { 0, 0 };
    if (start < 0x80000000ul || end <= start || end - start > (1ul << 30) || end - start < 24) return none;
    for (u64 slack = 0; slack < 4; ++slack) {
        const u8 *magic = (const u8 *)(end - slack - 12);
        const char *expected = "#BOOTCONFIG\n";
        u32 n = 0;
        while (n < 12 && magic[n] == (u8)expected[n]) ++n;
        if (n < 12) continue;
        const u32 size = little(magic - 8);
        if (!size || size > MAX_CONFIG || size > (u64)magic - 8 - start) return none;
        const Text text = { magic - 8 - size, size };
        u32 sum = 0;
        for (u32 i = 0; i < size; ++i) sum += text.start[i];
        return sum == little(magic - 4) ? text : none;
    }
    return none;
}

// 1: our firmware, 0: the stock kernel.
int padBootSelect(const u8 *tree)
{
    if (!tree || ((u64)tree & 7) || big(tree) != FDT_MAGIC) return 0;
    const u32 total = big(tree + 4), structure = big(tree + 8), strings = big(tree + 12);
    const u32 stringsSize = big(tree + 32), structureSize = big(tree + 36);
    if (total > MAX_TREE || (structure & 3) || structure > total || structureSize > total - structure || strings > total ||
        stringsSize > total - strings) return 0;

    Text arguments = { 0, 0 }, first = { 0, 0 }, last = { 0, 0 };
    const u8 *base = tree + structure;
    int depth = 0, inside = 0;
    for (u32 at = 0; at + 4 <= structureSize;) {
        const u32 token = big(base + at);
        at += 4;
        if (token == NOP) continue;
        if (token == BEGIN_NODE) {
            ++depth;
            if (depth == 2 && same(base + at, structureSize - at, "chosen")) inside = 1;
            while (at < structureSize && base[at]) ++at;
            at = (at + 4) & ~3u;                               // the end of the string, then the next word
        } else if (token == END_NODE) {
            if (inside && depth == 2) break;
            --depth;
        } else if (token == PROP && at + 8 <= structureSize) {
            const u32 size = big(base + at), name = big(base + at + 4);
            at += 8;
            if (size > structureSize - at || name >= stringsSize) return 0;
            if (inside && depth == 2) {
                const Text value = { base + at, size };
                const u8 *key = tree + strings + name;
                if (same(key, stringsSize - name, "bootargs")) arguments = value;
                else if (same(key, stringsSize - name, "linux,initrd-start")) first = value;
                else if (same(key, stringsSize - name, "linux,initrd-end")) last = value;
            }
            at = (at + size + 3) & ~3u;
        } else {
            return 0;                                          // the end, or not a device tree
        }
    }
    if (!inside) return 0;
    const Text config = bootconfig(address(first), address(last));

    // Not here: mode=charger (switched off and connected to a charger). The stock system then starts Android completely (init.rc of `system`:
    // on charger, trigger late-init) and mounts and checks userdata, which holds macOS here. It ended in a crash dump on 2026-12-29.
    static const char stock[][32] = {
        "opd2404.boot=stock",                                  // in the header of an image for `fastboot boot`: try the recovery from memory
        "androidboot.mode=recovery", "oplusboot.mode=recovery",
    };
    for (u32 i = 0; i < sizeof(stock) / sizeof(stock[0]); ++i)
        if (holds(arguments, stock[i]) || holds(config, stock[i])) return 0;
    return holds(arguments, "androidboot.force_normal_boot=") || holds(config, "androidboot.force_normal_boot=");
}
