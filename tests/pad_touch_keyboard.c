// SPDX-License-Identifier: BSD-2-Clause-Patent
// The keys and rules of the on-screen keyboard (package/touch-keyboard/TouchKeys.h).
#include <assert.h>
#include <stdio.h>
#include "../package/touch-keyboard/TouchKeys.h"

static struct tk_report r[2];
static bool is(const struct tk_report *x, uint8_t mods, uint8_t key) {
    return x->mods == mods && x->keys[0] == key && !x->keys[1] && !x->reserved && !x->bits[0] && !x->bits[1];
}

static void layout(enum tk_part part, int seen[256]) {
    int width[TK_ROWS] = {0};
    for (int i = 0; i < tk_count; ++i) {
        const struct tk_key *k = &tk_table[i];
        const int w = tk_width(i, part), left = width[k->row];
        assert(k->row < TK_ROWS && (i == 0 || k->row > k[-1].row || (k->row == k[-1].row && k->side >= k[-1].side)) && k->label && !k->usage != !k->mod);
        assert(tk_left(i, part) == left);
        if (!w) continue;
        assert(w >= 3 && tk_hit(part, left, k->row) == i && tk_hit(part, left + w - 0.01, k->row + 0.99) == i);
        width[k->row] += w;
        if (k->usage) seen[k->usage]++;
    }
    for (int i = 0; i < TK_ROWS; ++i) assert(width[i] == tk_units(part));
    assert(tk_hit(part, -0.1, 0) == -1 && tk_hit(part, tk_units(part), 0) == -1 && tk_hit(part, 0, TK_ROWS) == -1 && tk_hit(part, 0, -0.1) == -1);
}

static int at(enum tk_part part, uint8_t usage) {
    for (int i = 0; i < tk_count; ++i) if (tk_table[i].usage == usage && tk_width(i, part)) return i;
    return -1;
}

// The arrows are as large as a letter, up is above down, left and right beside it.
static void arrows(enum tk_part part) {
    const int up = at(part, 0x52), down = at(part, 0x51), left = at(part, 0x50), right = at(part, 0x4f), letter = at(part, 0x0d), all[] = {up, down, left, right};
    for (int i = 0; i < 4; ++i) assert(all[i] >= 0 && tk_width(all[i], part) == tk_width(letter, part));
    assert(tk_table[up].row == tk_table[down].row - 1 && tk_left(up, part) == tk_left(down, part));
    assert(tk_table[left].row == tk_table[down].row && tk_table[right].row == tk_table[down].row);
    assert(tk_left(left, part) + tk_width(left, part) == tk_left(down, part) && tk_left(down, part) + tk_width(down, part) == tk_left(right, part));
}

// Every key once in both layouts; only the space bar has a piece in each half, and only the split one has a forward delete.
static void complete(void) {
    int whole[256] = {0}, split[256] = {0};
    layout(TK_WHOLE, whole); layout(TK_LEFT, split); layout(TK_RIGHT, split);
    for (int u = 0x04; u <= TK_F12; ++u) if (u != 0x32) assert(whole[u] == 1);  // all a MacBook has; 0x32 is the non-US number sign
    for (int u = 0x4f; u <= 0x52; ++u) assert(whole[u] == 1);
    for (int u = 0; u < 256; ++u) assert(split[u] == (u == 0x2c ? 2 : u == 0x4c ? 1 : whole[u]) && whole[u] <= 1);
    assert(whole[TK_FN] && whole[TK_HIDE] && whole[TK_SPLIT]);
    // Shift, option and command on both sides, control on the left, as on a MacBook.
    int mods[2][9] = {0};
    for (int split_too = 0; split_too < 2; ++split_too) {
        memset(mods, 0, sizeof mods);
        for (int i = 0; i < tk_count; ++i)
            if (tk_table[i].mod && (split_too ? tk_table[i].split : tk_table[i].whole)) mods[tk_table[i].side == TK_RIGHT][tk_table[i].mod]++;
        for (int side = 0; side < 2; ++side) assert(mods[side][TK_SHIFT] == 1 && mods[side][TK_OPT] == 1 && mods[side][TK_CMD] == 1 && mods[side][TK_CTRL] == !side);
    }
    arrows(TK_WHOLE); arrows(TK_RIGHT);
    assert(tk_units(TK_LEFT) == tk_units(TK_RIGHT));                        // the halves are equally wide
}

// The table as the setting has it; from: written in place of the number at that position.
static const char *text(int from, int value) {
    static char out[8192];
    int n = 0;
    for (int i = 0; i < TK_COUNT; ++i) {
        const struct tk_key *k = &tk_keys[i];
        int v[5] = {k->row, k->side, k->whole, k->split, k->mod ? 256 + k->mod : k->usage};
        if (from / 5 == i && from >= 0) v[from % 5] = value;
        n += snprintf(out + n, sizeof out - (size_t)n, "%d %d %d %d %d%s", v[0], v[1], v[2], v[3], v[4], i == TK_COUNT - 1 ? "\n" : ", ");
    }
    return out;
}

static void own_layout(void) {
    // The same table again; then without a setting.
    assert(tk_load(text(-1, 0)) && tk_table == tk_own && tk_count == TK_COUNT);
    for (int i = 0; i < TK_COUNT; ++i) assert(tk_own[i].label == tk_keys[i].label && tk_own[i].usage == tk_keys[i].usage && tk_own[i].mod == tk_keys[i].mod);
    complete();
    assert(tk_load(NULL) && tk_table == tk_keys);
    // Wrong ones leave the built-in one: too wide, no such row, side or key, no number, cut off, too many keys, no hide key.
    int hide = 0;
    while (tk_keys[hide].usage != TK_HIDE) ++hide;
    const int wrong[][2] = {{2, 5}, {3, 9}, {0, 6}, {0, -1}, {1, 0}, {1, 3}, {4, 0x32}, {4, 1000}, {4, 0}, {2, -4}, {2, 300}, {5 * hide + 4, 4}, {5 * hide, 1}};
    for (size_t i = 0; i < sizeof wrong / sizeof wrong[0]; ++i) assert(!tk_load(text(wrong[i][0], wrong[i][1])) && tk_table == tk_keys && tk_count == TK_COUNT);
    static char many[TK_MAX * 16];
    many[0] = 0;
    for (int i = 0; i <= TK_MAX; ++i) strcat(many, "0 1 1 1 4 ");
    static const char *const bad[] = {"", "x", "0", "0 1 4 8", "0 1 4 8 41 x", " ", "0 1 4 8 41"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) assert(!tk_load(bad[i]) && tk_table == tk_keys);
    assert(!tk_load(many) && tk_table == tk_keys);
    char *cut = strdup(text(-1, 0));
    cut[strlen(cut) / 2] = 0;
    assert(!tk_load(cut) && tk_table == tk_keys);
    free(cut);
}

static void typing(void) {
    struct tk_state s = {0};
    assert(tk_key_down(&s, 4, r) == 1 && is(r, 0, 4));
    assert(tk_key_down(&s, 4, r) == 0);                                     // two fingers on one key
    // The next finger is down before the last one is up.
    assert(tk_key_down(&s, 5, r) == 1 && r[0].keys[0] == 4 && r[0].keys[1] == 5);
    assert(tk_key_up(&s, 4, r) == 1 && r[0].keys[0] == 0 && r[0].keys[1] == 5);
    assert(tk_key_up(&s, 5, r) == 1 && is(r, 0, 0) && tk_key_up(&s, 5, r) == 0);
    for (int u = 4; u < 10; ++u) assert(tk_key_down(&s, (uint8_t)u, r) == 1);
    assert(tk_key_down(&s, 10, r) == 0 && tk_key_up(&s, 10, r) == 0);       // a report has room for six
    assert(tk_release(&s, r) == 1 && is(r, 0, 0) && tk_release(&s, r) == 0);
    assert(tk_key_down(&s, TK_FN, r) == 0 && tk_key_down(&s, TK_HIDE, r) == 0 && tk_key_down(&s, TK_SPLIT, r) == 0 && tk_key_down(&s, 0, r) == 0);
}

static void modifiers(void) {
    struct tk_state s = {0};
    // Tapped: for one key, and macOS hears nothing before. Shift alone would switch the language of the Chinese input method.
    tk_mod_down(&s, TK_SHIFT, 1); assert(tk_mod_up(&s, TK_SHIFT, 1.1, r) == 0 && tk_mods(&s) == TK_SHIFT);
    assert(tk_key_down(&s, 4, r) == 2 && is(&r[0], TK_SHIFT, 0) && is(&r[1], TK_SHIFT, 4) && tk_mods(&s) == 0);
    assert(tk_key_up(&s, 4, r) == 2 && is(&r[0], TK_SHIFT, 0) && is(&r[1], 0, 0));
    assert(tk_key_down(&s, 4, r) == 1 && is(r, 0, 4)); tk_key_up(&s, 4, r);
    // Tapped again slowly: taken back. Twice quickly: locked, until the next tap.
    tk_mod_down(&s, TK_SHIFT, 2); tk_mod_up(&s, TK_SHIFT, 2.1, r); tk_mod_down(&s, TK_SHIFT, 3); tk_mod_up(&s, TK_SHIFT, 3.1, r); assert(!tk_mods(&s));
    tk_mod_down(&s, TK_SHIFT, 4); tk_mod_up(&s, TK_SHIFT, 4.1, r); tk_mod_down(&s, TK_SHIFT, 4.2); tk_mod_up(&s, TK_SHIFT, 4.3, r);
    for (int i = 0; i < 2; ++i) { assert(tk_key_down(&s, 4, r) == 2 && is(&r[1], TK_SHIFT, 4)); tk_key_up(&s, 4, r); }
    tk_mod_down(&s, TK_SHIFT, 5); tk_mod_up(&s, TK_SHIFT, 5.1, r); assert(!tk_mods(&s));
    // Command does not lock.
    tk_mod_down(&s, TK_CMD, 6); tk_mod_up(&s, TK_CMD, 6.1, r); tk_mod_down(&s, TK_CMD, 6.2); tk_mod_up(&s, TK_CMD, 6.3, r); assert(!tk_mods(&s));
    // Held: Command-Tab-Tab keeps Command down between the two, and letting go is no tap.
    tk_mod_down(&s, TK_CMD, 7);
    assert(tk_key_down(&s, 0x2b, r) == 2 && is(&r[1], TK_CMD, 0x2b) && tk_key_up(&s, 0x2b, r) == 1 && is(r, TK_CMD, 0));
    assert(tk_key_down(&s, 0x2b, r) == 1 && tk_key_up(&s, 0x2b, r) == 1);
    assert(tk_mod_up(&s, TK_CMD, 7.2, r) == 1 && is(r, 0, 0) && !tk_mods(&s));
    // Held long and not used: nothing.
    tk_mod_down(&s, TK_OPT, 8); assert(tk_mod_up(&s, TK_OPT, 9, r) == 0 && !tk_mods(&s));
    // Both Command keys: down until the last finger leaves.
    tk_mod_down(&s, TK_CMD, 10); tk_mod_down(&s, TK_CMD, 10.1); tk_mod_up(&s, TK_CMD, 10.2, r); assert(tk_mods(&s) == TK_CMD);
    tk_mod_up(&s, TK_CMD, 11, r); assert(!tk_mods(&s) && tk_mod_up(&s, TK_CMD, 11, r) == 0);
    // Taken away under the fingers: keys first, then the modifiers.
    tk_mod_down(&s, TK_CTRL, 12); tk_key_down(&s, 6, r);
    assert(tk_release(&s, r) == 2 && is(&r[0], TK_CTRL, 0) && is(&r[1], 0, 0) && !tk_mods(&s));
}

static bool bit(const struct tk_report *x, int n) { return (x->bits[n / 8] >> n % 8 & 1) && !x->keys[0]; }

static void functions(void) {
    struct tk_state s = {0};
    // The function row as on a MacBook: its functions, and F1 to F12 with fn. A setting turns that around.
    for (int i = 0; i < 12; ++i) {
        const uint8_t f = (uint8_t)(TK_F1 + i);
        s.standard = false;
        assert(tk_key_down(&s, f, r) == 1 && bit(r, i + 1) && tk_key_up(&s, f, r) == 1 && is(r, 0, 0));
        assert(tk_fn(&s, true, r) == 1 && bit(r, 0) && tk_key_down(&s, f, r) == 1 && r[0].keys[0] == f && r[0].bits[0] == 1 && !r[0].bits[1]);
        // fn is let go first: the same key goes up, not another one.
        assert(tk_fn(&s, false, r) == 1 && r[0].keys[0] == f && tk_key_up(&s, f, r) == 1 && is(r, 0, 0));
        s.standard = true;
        assert(tk_key_down(&s, f, r) == 1 && is(r, 0, f) && tk_key_up(&s, f, r) == 1);
        tk_fn(&s, true, r); assert(tk_key_down(&s, f, r) == 1 && r[0].bits[(i + 1) / 8] >> (i + 1) % 8 & 1); tk_key_up(&s, f, r); tk_fn(&s, false, r);
        assert(is(&s.now, 0, 0));
    }
    // fn with the arrows, delete and return: home, page up, forward delete, end, page down, enter.
    static const uint8_t pairs[][2] = {{0x50, 0x4a}, {0x52, 0x4b}, {0x2a, 0x4c}, {0x4f, 0x4d}, {0x51, 0x4e}, {0x28, 0x58}};
    tk_fn(&s, true, r);
    for (int i = 0; i < 6; ++i) assert(tk_key_down(&s, pairs[i][0], r) == 1 && r[0].keys[0] == pairs[i][1] && tk_key_up(&s, pairs[i][0], r) == 1 && !r[0].keys[0]);
    assert(tk_key_down(&s, 4, r) == 1 && r[0].keys[0] == 4);
    assert(tk_release(&s, r) == 1 && is(r, 0, 0) && s.standard);             // the setting is no key
    // Two functions at once, and a modifier with one.
    s.standard = false;
    tk_key_down(&s, TK_F1 + 10, r); tk_key_down(&s, TK_F12, r); assert(tk_key_up(&s, TK_F12, r) == 1 && bit(r, 11) && !bit(r, 12)); tk_key_up(&s, TK_F1 + 10, r);
    tk_mod_down(&s, TK_OPT, 1); assert(tk_key_down(&s, TK_F12, r) == 2 && r[0].mods == TK_OPT && !r[0].bits[1] && r[1].mods == TK_OPT && bit(&r[1], 12));
    assert(tk_key_up(&s, TK_F12, r) == 1 && is(r, TK_OPT, 0) && tk_mod_up(&s, TK_OPT, 1.1, r) == 1 && is(r, 0, 0));
}

static bool step(const struct tk_step *s, uint8_t kind, uint8_t what, uint8_t mods, bool down) {
    return s->kind == kind && s->what == what && s->mods == mods && s->down == down;
}

static void steps(void) {
    struct tk_step o[TK_STEPS];
    const struct tk_report none = {0}, a = {.keys = {4}}, ab = {.keys = {4, 5}}, b = {.keys = {0, 5}}, shift_a = {.mods = TK_SHIFT, .keys = {4}}, all = {.mods = 15, .keys = {4, 5, 6, 7, 8, 9}, .bits = {0xff, 0x1f}};
    assert(tk_steps(&none, &none, o) == 0 && tk_steps(&none, &a, o) == 1 && step(o, TK_STEP_KEY, 4, 0, true) && tk_steps(&a, &none, o) == 1 && step(o, TK_STEP_KEY, 4, 0, false));
    assert(tk_steps(&a, &ab, o) == 1 && step(o, TK_STEP_KEY, 5, 0, true) && tk_steps(&ab, &b, o) == 1 && step(o, TK_STEP_KEY, 4, 0, false));
    assert(tk_steps(&a, &b, o) == 2 && step(o, TK_STEP_KEY, 4, 0, false) && step(o + 1, TK_STEP_KEY, 5, 0, true));
    assert(tk_steps(&none, &shift_a, o) == 2 && step(o, TK_STEP_MOD, TK_SHIFT, TK_SHIFT, true) && step(o + 1, TK_STEP_KEY, 4, TK_SHIFT, true));
    assert(tk_steps(&shift_a, &none, o) == 2 && step(o, TK_STEP_KEY, 4, TK_SHIFT, false) && step(o + 1, TK_STEP_MOD, TK_SHIFT, 0, false));
    // Never more than there is room for, and everything that went down comes up again.
    int down = 0, n = tk_steps(&none, &all, o);
    for (int i = 0; i < n; ++i) down += o[i].down;
    assert(n == 4 + 6 + 13 && down == n && step(o + 10, TK_STEP_FN, 0, 15, true) && step(o + 22, TK_STEP_FUNCTION, 11, 15, true));
    n = tk_steps(&all, &none, o); down = 0;
    for (int i = 0; i < n; ++i) down += o[i].down;
    assert(n == 23 && !down && o[n - 1].mods == 0);
    // Repeats: letters, delete, arrows, brightness, volume; not esc, mute, play, modifiers, fn.
    static const uint8_t yes[] = {4, 0x2a, 0x2c, 0x50}, turns[] = {0, 1, 10, 11}, once[] = {2, 3, 4, 5, 6, 7, 8, 9};
    for (int i = 0; i < 4; ++i) assert(tk_repeats(&(struct tk_step){.kind = TK_STEP_KEY, .what = yes[i]}) && tk_repeats(&(struct tk_step){.kind = TK_STEP_FUNCTION, .what = turns[i]}));
    for (int i = 0; i < 8; ++i) assert(!tk_repeats(&(struct tk_step){.kind = TK_STEP_FUNCTION, .what = once[i]}));
    assert(!tk_repeats(&(struct tk_step){.kind = TK_STEP_KEY, .what = 0x29}) && !tk_repeats(&(struct tk_step){.kind = TK_STEP_MOD, .what = 1}) && !tk_repeats(&(struct tk_step){.kind = TK_STEP_FN}));
}

static void showing(void) {
    struct tk_show s = {0};
    assert(!tk_visible(&s)); tk_focus(&s, true); assert(tk_visible(&s)); tk_focus(&s, false); assert(!tk_visible(&s));
    tk_focus(&s, true); tk_toggle(&s); assert(!tk_visible(&s));             // hidden by hand, until the next field
    tk_focus(&s, false); tk_focus(&s, true); assert(tk_visible(&s));
    tk_real(&s, true); assert(!tk_visible(&s));                             // a real keyboard
    tk_toggle(&s); assert(tk_visible(&s)); tk_focus(&s, false); assert(tk_visible(&s)); // asked for in spite of it: stays
    tk_toggle(&s); assert(!tk_visible(&s)); tk_focus(&s, true); assert(!tk_visible(&s));
    tk_real(&s, false); assert(tk_visible(&s));                             // taken off
    s = (struct tk_show){0}; tk_toggle(&s); assert(tk_visible(&s)); tk_real(&s, true); assert(!tk_visible(&s));
    // Locked: up at once, away and back with the button; unlocked, it is as before.
    s = (struct tk_show){0};
    assert(!tk_button(&s)); tk_lock(&s, true); assert(tk_visible(&s) && !tk_button(&s));
    tk_toggle(&s); assert(!tk_visible(&s) && tk_button(&s)); tk_lock(&s, true); assert(!tk_visible(&s)); tk_toggle(&s); assert(tk_visible(&s) && !tk_button(&s));
    tk_lock(&s, false); assert(!tk_visible(&s) && !tk_button(&s)); tk_focus(&s, true); assert(tk_visible(&s));
    tk_toggle(&s); tk_lock(&s, true); assert(tk_visible(&s)); tk_lock(&s, false); assert(!tk_visible(&s));  // hidden by hand before
    // With a real keyboard only the button; taken off, the keyboard comes, and goes when it is back.
    s = (struct tk_show){.real = true}; tk_toggle(&s); tk_lock(&s, true); assert(!tk_visible(&s) && tk_button(&s));
    tk_toggle(&s); assert(tk_visible(&s)); tk_real(&s, true); assert(tk_visible(&s)); tk_real(&s, false); assert(tk_visible(&s));
    tk_real(&s, true); assert(!tk_visible(&s) && tk_button(&s)); tk_real(&s, false); tk_lock(&s, false); assert(!tk_button(&s));
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--layout")) return fputs(text(-1, 0), stdout) < 0;
    complete(); own_layout(); typing(); modifiers(); functions(); steps(); showing();
    puts("pad_touch_keyboard: OK");
}
