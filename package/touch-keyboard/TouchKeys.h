// SPDX-License-Identifier: BSD-2-Clause-Patent
// The keys of the on-screen keyboard and what they do. Plain C without macOS, so that tests/pad_touch_keyboard.c can try it.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { TK_CTRL = 1, TK_SHIFT = 2, TK_OPT = 4, TK_CMD = 8 };                 // modifiers of a boot keyboard report
enum { TK_CAPS = 0x39, TK_F1 = 0x3a, TK_F12 = 0x45 };
enum { TK_HIDE = 0xf1, TK_SPLIT = 0xf2, TK_FN = 0xf3 };                     // ours; fn has a bit of its own in the report
enum { TK_ROWS = 6 };
enum tk_part { TK_WHOLE, TK_LEFT, TK_RIGHT };                               // one keyboard, or a half for each thumb at the edges of the screen

// whole and split are the widths in quarters of a key; 0: not in that layout. Only the space bar is there twice when split.
struct tk_key { uint8_t row, side, whole, split, usage, mod; const char *label, *upper, *symbol; };

// The keys of a MacBook (14.5 keys wide), but no key is lower than the others: its arrows up and down have half the height, too small for a finger.
// Here up is above down, in the row of shift. Split, the place beside it holds the forward delete.
// In China its Caps Lock key says "中/英": macOS changes the language at a short press and locks the capitals at a long one. The place of esc and Touch ID, 2.5 keys, holds esc and our own two keys.
// Split, both halves are 8 keys wide; 6 and F6 go to the left hand, as on keyboards that are made in two parts.
#define L TK_LEFT
#define R TK_RIGHT
static const struct tk_key tk_keys[] = {
    {0, L, 4, 8, 0x29, 0, "esc", 0, 0}, {0, L, 4, 4, 0x3a, 0, "F1", 0, "sun.min"}, {0, L, 4, 4, 0x3b, 0, "F2", 0, "sun.max"},
    {0, L, 4, 4, 0x3c, 0, "F3", 0, "rectangle.3.group"}, {0, L, 4, 4, 0x3d, 0, "F4", 0, "magnifyingglass"},
    {0, L, 4, 4, 0x3e, 0, "F5", 0, "mic"}, {0, L, 4, 4, 0x3f, 0, "F6", 0, "moon"}, {0, R, 4, 4, 0x40, 0, "F7", 0, "backward.fill"},
    {0, R, 4, 4, 0x41, 0, "F8", 0, "playpause.fill"}, {0, R, 4, 4, 0x42, 0, "F9", 0, "forward.fill"},
    {0, R, 4, 4, 0x43, 0, "F10", 0, "speaker.slash.fill"}, {0, R, 4, 4, 0x44, 0, "F11", 0, "speaker.wave.1.fill"},
    {0, R, 4, 4, 0x45, 0, "F12", 0, "speaker.wave.3.fill"}, {0, R, 3, 4, TK_SPLIT, 0, "分开", 0, 0}, {0, R, 3, 4, TK_HIDE, 0, "收起", 0, 0},
    {1, L, 4, 8, 0x35, 0, "`", "~", 0}, {1, L, 4, 4, 0x1e, 0, "1", "!", 0}, {1, L, 4, 4, 0x1f, 0, "2", "@", 0},
    {1, L, 4, 4, 0x20, 0, "3", "#", 0}, {1, L, 4, 4, 0x21, 0, "4", "$", 0}, {1, L, 4, 4, 0x22, 0, "5", "%", 0},
    {1, L, 4, 4, 0x23, 0, "6", "^", 0}, {1, R, 4, 4, 0x24, 0, "7", "&", 0}, {1, R, 4, 4, 0x25, 0, "8", "*", 0},
    {1, R, 4, 4, 0x26, 0, "9", "(", 0}, {1, R, 4, 4, 0x27, 0, "0", ")", 0}, {1, R, 4, 4, 0x2d, 0, "-", "_", 0},
    {1, R, 4, 4, 0x2e, 0, "=", "+", 0}, {1, R, 6, 8, 0x2a, 0, "delete", 0, 0},
    {2, L, 6, 12, 0x2b, 0, "tab", 0, 0}, {2, L, 4, 4, 0x14, 0, "q", "Q", 0}, {2, L, 4, 4, 0x1a, 0, "w", "W", 0},
    {2, L, 4, 4, 0x08, 0, "e", "E", 0}, {2, L, 4, 4, 0x15, 0, "r", "R", 0}, {2, L, 4, 4, 0x17, 0, "t", "T", 0},
    {2, R, 4, 4, 0x1c, 0, "y", "Y", 0}, {2, R, 4, 4, 0x18, 0, "u", "U", 0}, {2, R, 4, 4, 0x0c, 0, "i", "I", 0},
    {2, R, 4, 4, 0x12, 0, "o", "O", 0}, {2, R, 4, 4, 0x13, 0, "p", "P", 0}, {2, R, 4, 4, 0x2f, 0, "[", "{", 0},
    {2, R, 4, 4, 0x30, 0, "]", "}", 0}, {2, R, 4, 4, 0x31, 0, "\\", "|", 0},
    {3, L, 7, 12, TK_CAPS, 0, "中/英", 0, 0}, {3, L, 4, 4, 0x04, 0, "a", "A", 0}, {3, L, 4, 4, 0x16, 0, "s", "S", 0},
    {3, L, 4, 4, 0x07, 0, "d", "D", 0}, {3, L, 4, 4, 0x09, 0, "f", "F", 0}, {3, L, 4, 4, 0x0a, 0, "g", "G", 0},
    {3, R, 4, 4, 0x0b, 0, "h", "H", 0}, {3, R, 4, 4, 0x0d, 0, "j", "J", 0}, {3, R, 4, 4, 0x0e, 0, "k", "K", 0},
    {3, R, 4, 4, 0x0f, 0, "l", "L", 0}, {3, R, 4, 4, 0x33, 0, ";", ":", 0}, {3, R, 4, 4, 0x34, 0, "'", "\"", 0},
    {3, R, 7, 8, 0x28, 0, "return", 0, 0},
    {4, L, 10, 12, 0, TK_SHIFT, "shift", 0, 0}, {4, L, 4, 4, 0x1d, 0, "z", "Z", 0}, {4, L, 4, 4, 0x1b, 0, "x", "X", 0},
    {4, L, 4, 4, 0x06, 0, "c", "C", 0}, {4, L, 4, 4, 0x19, 0, "v", "V", 0}, {4, L, 4, 4, 0x05, 0, "b", "B", 0},
    {4, R, 4, 4, 0x11, 0, "n", "N", 0}, {4, R, 4, 4, 0x10, 0, "m", "M", 0}, {4, R, 4, 4, 0x36, 0, ",", "<", 0},
    {4, R, 4, 4, 0x37, 0, ".", ">", 0}, {4, R, 4, 4, 0x38, 0, "/", "?", 0}, {4, R, 0, 4, 0, TK_SHIFT, "shift", 0, 0},
    {4, R, 4, 4, 0x52, 0, "↑", 0, 0}, {4, R, 4, 0, 0, TK_SHIFT, "shift", 0, 0}, {4, R, 0, 4, 0x4c, 0, "⌦", 0, 0},
    {5, L, 4, 4, TK_FN, 0, "fn", 0, "globe"}, {5, L, 4, 4, 0, TK_CTRL, "control", "⌃", 0}, {5, L, 4, 4, 0, TK_OPT, "option", "⌥", 0},
    {5, L, 5, 5, 0, TK_CMD, "command", "⌘", 0}, {5, L, 20, 15, 0x2c, 0, " ", 0, 0}, {5, R, 0, 11, 0x2c, 0, " ", 0, 0},
    {5, R, 5, 5, 0, TK_CMD, "command", "⌘", 0}, {5, R, 4, 4, 0, TK_OPT, "option", "⌥", 0}, {5, R, 4, 4, 0x50, 0, "←", 0, 0},
    {5, R, 4, 4, 0x51, 0, "↓", 0, 0}, {5, R, 4, 4, 0x4f, 0, "→", 0, 0},
};
#undef L
#undef R
enum { TK_COUNT = sizeof tk_keys / sizeof tk_keys[0] };

// The keys in use. A changed program has to be allowed again by the owner, other places for its keys are only a setting: five numbers for each key, row,
// side, whole, split, and its usage, or 256 + its modifier. tests/pad_touch_keyboard.c prints the table above in this form with --layout.
enum { TK_MAX = 100 };
static struct tk_key tk_own[TK_MAX];
static const struct tk_key *tk_table = tk_keys;
static int tk_count = TK_COUNT;

static inline int tk_units(enum tk_part part) {     // all rows are as wide as the first
    int units = 0;
    for (int i = 0; i < tk_count && !tk_table[i].row; ++i) units += part == TK_WHOLE ? tk_table[i].whole : tk_table[i].side == part ? tk_table[i].split : 0;
    return units;
}

// Takes such a table, or the one above when it is empty or wrong: rows from top to bottom, each from left to right and as wide as the others, and the
// two keys of ours in both layouts, to get back.
static inline bool tk_load(const char *text) {
    int n = 0, width[TK_ROWS][3] = {0}, ours[2][2] = {0};
    tk_table = tk_keys, tk_count = TK_COUNT;
    for (; text && *text; ++n) {
        long v[5];
        for (int i = 0; i < 5; ++i) {
            char *end;
            v[i] = strtol(text, &end, 0);
            if (end == text) return false;
            for (text = end; *text == ' ' || *text == ',' || *text == ';' || *text == '\n';) ++text;
        }
        if (n == TK_MAX || v[0] < 0 || v[0] >= TK_ROWS || (v[1] != TK_LEFT && v[1] != TK_RIGHT) || v[2] < 0 || v[2] > 60 || v[3] < 0 || v[3] > 60) return false;
        if (n && (v[0] < tk_own[n - 1].row || (v[0] == tk_own[n - 1].row && v[1] < tk_own[n - 1].side))) return false;
        int k = 0;
        while (k < TK_COUNT && v[4] != (tk_keys[k].mod ? 256 + tk_keys[k].mod : tk_keys[k].usage)) ++k;
        if (k == TK_COUNT) return false;
        tk_own[n] = tk_keys[k];
        tk_own[n].row = (uint8_t)v[0], tk_own[n].side = (uint8_t)v[1], tk_own[n].whole = (uint8_t)v[2], tk_own[n].split = (uint8_t)v[3];
        width[v[0]][TK_WHOLE] += (int)v[2], width[v[0]][v[1]] += (int)v[3];
        if (v[4] == TK_HIDE || v[4] == TK_SPLIT) ours[v[4] == TK_SPLIT][0] |= v[2] > 0, ours[v[4] == TK_SPLIT][1] |= v[3] > 0;
    }
    if (!n) return !text;
    for (int row = 0; row < TK_ROWS; ++row) for (int part = 0; part < 3; ++part) if (!width[row][part] || width[row][part] != width[0][part]) return false;
    if (!ours[0][0] || !ours[0][1] || !ours[1][0] || !ours[1][1]) return false;
    tk_table = tk_own, tk_count = n;
    return true;
}
static inline int tk_width(int key, enum tk_part part) {
    return part == TK_WHOLE ? tk_table[key].whole : tk_table[key].side == part ? tk_table[key].split : 0;
}
static inline int tk_left(int key, enum tk_part part) {
    int left = 0;
    for (int i = 0; i < key; ++i) if (tk_table[i].row == tk_table[key].row) left += tk_width(i, part);
    return left;
}

// The key under a point: x in quarters of a key, y in rows from the top. A key owns the gap around it, so no touch falls between two.
static inline int tk_hit(enum tk_part part, double x, double y) {
    if (!(x >= 0 && y >= 0 && y < TK_ROWS)) return -1;
    for (int i = 0; i < tk_count; ++i)
        if (tk_table[i].row == (int)y && x >= tk_left(i, part) && x < tk_left(i, part) + tk_width(i, part)) return i;
    return -1;
}

// bits: 0 is fn, 1 to 12 the function row.
struct tk_report { uint8_t mods, reserved, keys[6], bits[2]; };
#define TK_TAP_SECONDS 0.4

struct tk_state {
    struct tk_report now;       // what macOS has been told
    uint8_t held;               // a finger is on it
    uint8_t once, lock;         // tapped: for the next key; shift tapped twice: until tapped again
    uint8_t used;               // held and used with a key: letting go is not a tap
    uint8_t fingers[4];         // on each modifier; most are there twice
    double down[4], tap[4];
    bool standard;              // F1 to F12 without fn, a setting of macOS
    uint8_t sent[256];          // what a key that is down went out as: fn may have changed since
};

// Modifiers in force, for the labels.
static inline uint8_t tk_mods(const struct tk_state *s) { return s->held | s->once | s->lock; }
static inline bool tk_fn_down(const struct tk_state *s) { return s->now.bits[0] & 1; }

// Every function below writes the reports that have to be sent, in order, and returns how many (2 at most). Modifiers go down before a key and up after it.
static inline int tk_send(struct tk_state *s, const struct tk_report *want, bool keys_first, struct tk_report out[2]) {
    int n = 0;
    for (int step = 0; step < 2; ++step) {
        struct tk_report next = (step == 0) == keys_first ? *want : s->now;
        next.mods = (step == 0) == keys_first ? s->now.mods : want->mods;
        if (memcmp(&next, &s->now, sizeof next)) out[n++] = s->now = next;
    }
    return n;
}

// 0xc0 and up: a function of the function row. fn with an arrow and so on: FnKeyboardUsageMap of AppleHIDKeyboard.kext (26C91).
static inline uint8_t tk_translate(const struct tk_state *s, uint8_t usage) {
    static const uint8_t with_fn[][2] = {{0x50, 0x4a}, {0x52, 0x4b}, {0x2a, 0x4c}, {0x4f, 0x4d}, {0x51, 0x4e}, {0x28, 0x58}};
    if (usage >= TK_F1 && usage <= TK_F12) return tk_fn_down(s) == s->standard ? (uint8_t)(0xc0 + usage - TK_F1) : usage;
    if (tk_fn_down(s)) for (size_t i = 0; i < sizeof with_fn / sizeof with_fn[0]; ++i) if (with_fn[i][0] == usage) return with_fn[i][1];
    return usage;
}

static inline bool tk_put(struct tk_report *r, uint8_t code, bool down) {
    if (code >= 0xc0) {
        const int bit = code - 0xc0 + 1;
        r->bits[bit / 8] = (uint8_t)((r->bits[bit / 8] & ~(1 << bit % 8)) | down << bit % 8);
        return true;
    }
    uint8_t *slot = memchr(r->keys, down ? 0 : code, 6);
    if (slot) *slot = down ? code : 0;
    return slot;
}

static inline int tk_key_down(struct tk_state *s, uint8_t usage, struct tk_report out[2]) {
    if (!usage || usage >= 0xe0 || s->sent[usage]) return 0;
    struct tk_report want = s->now;
    const uint8_t code = tk_translate(s, usage);
    if (!tk_put(&want, code, true)) return 0;
    s->sent[usage] = code;
    want.mods = tk_mods(s);
    s->used |= s->held;
    s->once = 0;
    return tk_send(s, &want, false, out);
}

static inline int tk_key_up(struct tk_state *s, uint8_t usage, struct tk_report out[2]) {
    static const uint8_t none[256];
    if (!s->sent[usage]) return 0;
    struct tk_report want = s->now;
    tk_put(&want, s->sent[usage], false);
    s->sent[usage] = 0;
    // A held modifier that was used stays down: Command-Tab goes on until the finger leaves Command.
    if (!memcmp(s->sent, none, sizeof none)) want.mods = s->held & s->used;
    return tk_send(s, &want, true, out);
}

// As a real one: macOS itself decides what fn alone does.
static inline int tk_fn(struct tk_state *s, bool down, struct tk_report out[2]) {
    struct tk_report want = s->now;
    want.bits[0] = (uint8_t)((want.bits[0] & ~1) | down);
    return tk_send(s, &want, true, out);
}

static inline int tk_bit(uint8_t mod) { return mod == TK_CTRL ? 0 : mod == TK_SHIFT ? 1 : mod == TK_OPT ? 2 : 3; }

static inline void tk_mod_down(struct tk_state *s, uint8_t mod, double time) {
    const int i = tk_bit(mod);
    if (s->fingers[i]++) return;
    s->held |= mod;
    s->used &= (uint8_t)~mod;
    s->down[i] = time;
}

static inline int tk_mod_up(struct tk_state *s, uint8_t mod, double time, struct tk_report out[2]) {
    const int i = tk_bit(mod);
    if (!s->fingers[i] || --s->fingers[i]) return 0;
    s->held &= (uint8_t)~mod;
    if (!(s->used & mod) && time - s->down[i] < TK_TAP_SECONDS) {
        if (s->lock & mod) s->lock &= (uint8_t)~mod;
        else if (!(s->once & mod)) s->once |= mod;
        else {
            s->once &= (uint8_t)~mod;
            if (mod == TK_SHIFT && time - s->tap[i] < TK_TAP_SECONDS) s->lock |= mod;
        }
        s->tap[i] = time;
    }
    s->used &= (uint8_t)~mod;
    struct tk_report want = s->now;
    want.mods &= (uint8_t)~mod;
    return tk_send(s, &want, true, out);
}

// Everything up, for a keyboard that goes away under the fingers.
static inline int tk_release(struct tk_state *s, struct tk_report out[2]) {
    const struct tk_report none = {0};
    const int n = tk_send(s, &none, true, out);
    *s = (struct tk_state){.standard = s->standard};
    return n;
}

// From one report to the next, as single events: a modifier goes down before the keys and up after them.
enum { TK_STEP_MOD, TK_STEP_KEY, TK_STEP_FN, TK_STEP_FUNCTION };            // what: the modifier, the usage, nothing, 0 to 11 in the function row
struct tk_step { uint8_t kind, what, mods; bool down; };                    // mods: in force after it
enum { TK_STEPS = 4 + 6 + 6 + 1 + 12 + 4 };

static inline int tk_steps(const struct tk_report *from, const struct tk_report *to, struct tk_step out[TK_STEPS]) {
    int n = 0;
    uint8_t mods = from->mods;
    for (uint8_t bit = 1; bit <= TK_CMD; bit <<= 1) if (to->mods & ~from->mods & bit) out[n++] = (struct tk_step){TK_STEP_MOD, bit, mods |= bit, true};
    for (int i = 0; i < 6; ++i) if (from->keys[i] && !memchr(to->keys, from->keys[i], 6)) out[n++] = (struct tk_step){TK_STEP_KEY, from->keys[i], mods, false};
    for (int i = 0; i < 6; ++i) if (to->keys[i] && !memchr(from->keys, to->keys[i], 6)) out[n++] = (struct tk_step){TK_STEP_KEY, to->keys[i], mods, true};
    for (int i = 0; i < 13; ++i) {
        const bool was = from->bits[i / 8] >> i % 8 & 1, is = to->bits[i / 8] >> i % 8 & 1;
        if (was != is) out[n++] = (struct tk_step){i ? TK_STEP_FUNCTION : TK_STEP_FN, (uint8_t)(i ? i - 1 : 0), mods, is};
    }
    for (uint8_t bit = 1; bit <= TK_CMD; bit <<= 1) if (from->mods & ~to->mods & bit) out[n++] = (struct tk_step){TK_STEP_MOD, bit, mods &= (uint8_t)~bit, false};
    return n;
}

// Keys repeat while they are held, except esc; of the function row brightness and volume do.
static inline bool tk_repeats(const struct tk_step *s) {
    if (s->kind == TK_STEP_KEY) return s->what != 0x29;
    return s->kind == TK_STEP_FUNCTION && (s->what < 2 || s->what > 9);
}

// When the keyboard is on the screen. As Android and iPadOS do: not by itself while a real keyboard is there.
// On the lock screen no field tells us that it wants keys: there it is up from the start, and a small button calls it when a real keyboard is there.
struct tk_show { bool focus, real, dismissed, asked, locked, open; };

static inline bool tk_visible(const struct tk_show *s) { return s->locked ? s->open : s->asked || (s->focus && !s->real && !s->dismissed); }
// A text field got or lost the focus.
static inline void tk_focus(struct tk_show *s, bool focus) {
    if (focus) s->dismissed = false;
    s->focus = focus;
}
// The hide key, or the symbol in the menu bar.
static inline void tk_toggle(struct tk_show *s) {
    if (s->locked) { s->open = !s->open; return; }
    const bool shown = tk_visible(s);
    s->asked = !shown;
    s->dismissed = shown;
}
static inline void tk_real(struct tk_show *s, bool real) {
    if (real && !s->real) s->asked = false;
    if (real != s->real) s->open = !real;
    s->real = real;
}
// What was asked for before it was locked holds again afterwards.
static inline void tk_lock(struct tk_show *s, bool locked) {
    if (locked && !s->locked) s->open = !s->real;
    s->locked = locked;
}
static inline bool tk_button(const struct tk_show *s) { return s->locked && !s->open; }
