// SPDX-License-Identifier: BSD-2-Clause-Patent
// TouchKeyboard.app: a keyboard for the fingers at the edge of the screen. It is an input method of the kind "palette", as Apple's own Assistive
// Control.app and CharacterPalette.app of 26C91 are: macOS tells it when a text field gets the focus, without any permission to read other programs.
// The keys go out as key events (CGEventPost), which reach the Chinese input method and shortcuts too. The owner allows that
// once, in System Settings. The program must stay out of the trust lists of the boot image: macOS denies it to a program that it takes for its own.
// It never writes down which keys were pressed. The stock firmware has no counterpart: there the keyboard is an Android program.
#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>
#import <IOKit/IOKitLib.h>
#import <IOKit/hid/IOHIDKeys.h>
#import <IOKit/hidsystem/IOHIDLib.h>
#import <IOKit/hidsystem/IOHIDParameter.h>
#import <IOKit/hidsystem/ev_keymap.h>
#import <InputMethodKit/InputMethodKit.h>
#include <dlfcn.h>
#include <os/log.h>
#include "TouchKeys.h"

#define PRODUCT "OPD2404 Touch Keyboard"
#ifdef TK_TRIAL
#define TOGGLE @"org.unixnu.opd2404.touchkeyboard.trial.toggle"
#else
#define TOGGLE @"org.unixnu.opd2404.touchkeyboard.toggle"      // --toggle asks the running program
#endif
static const NSTimeInterval kHideDelay = 0.25;      // the focus goes from one field to the next: do not flicker
static const CGFloat kRowLandscape = 56, kRowPortrait = 52, kEdge = 6;
// Split: about 9 mm for each key (6 points are 1 mm on this panel), so that the thumbs of both hands reach every key from the edges.
static const CGFloat kLockGap = 400;
static const CGFloat kSplitKey = 54;       // both ways; the setting "splitkey"
#define SPLIT_SETTING @"split"
#define LOCKED @"com.apple.screenIsLocked"
#define UNLOCKED @"com.apple.screenIsUnlocked"

// defaults write org.unixnu.inputmethod.ScreenKeyboard row -int 64: higher or lower keys, without a new build that has to be allowed again.
static CGFloat row_height(bool landscape) {
    const NSInteger set = [NSUserDefaults.standardUserDefaults integerForKey:@"row"];
    return set >= 40 && set <= 90 ? set : landscape ? kRowLandscape : kRowPortrait;
}

static os_log_t tk_log(void) {
    static os_log_t log;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ log = os_log_create("org.unixnu.opd2404.touchkeyboard", "keyboard"); });
    return log;
}

/* ---------- the owner's permission ---------- */

static bool g_caps;                         // the light
static void redraw(void);
static void update(void);
static struct tk_show g_show;
static bool g_login;               // started by the login window, before anyone is logged in

// Typing for a person needs the owner's yes: System & App Protection Override in System Settings (kTCCServicePostEvent). 26C91 shows no window for
// it (universalAccessAuthWarn: only with com.apple.developer.assistive-technology); asking puts the program under "+", Recently Requested, on that page.
#ifdef TK_TRIAL
static bool g_allowed = true;       // it only shows the keys
#else
static bool g_allowed;
#endif
static bool g_asked, g_looking;
static int g_looks;

static void look_again(void) {      // in a new process: this one may go on seeing the old answer
    NSTask *task = [NSTask new];
    task.executableURL = NSBundle.mainBundle.executableURL;
    task.arguments = @[ @"--allowed" ];
    task.terminationHandler = ^(NSTask *done) {
        const bool yes = done.terminationStatus == 0;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, yes ? 0 : 2 * (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            g_allowed |= yes;
            g_looking = !g_allowed && --g_looks > 0;
            if (g_allowed) os_log(tk_log(), "allowed to type"), update();
            else if (g_looking) look_again();
        });
    };
    g_looking = [task launchAndReturnError:nil];
}

static bool allowed(void) {
    if (g_allowed || (g_allowed = CGPreflightPostEventAccess())) return true;
    if (!g_asked && !g_show.locked) {   // nobody can say yes there; the owner's yes in System Settings holds in the login window too
        g_asked = true;
        os_log(tk_log(), "asking to be allowed to type");
        CGRequestPostEventAccess();
    }
    g_looks = 90;                   // three minutes from now
    if (!g_looking) look_again();
    return false;
}

/* ---------- the keys go out ---------- */

static const CGKeyCode kNoKey = 0xffff;

static CGKeyCode key_code(uint8_t usage) {
    static const uint8_t letters[] = {      // usages 0x04 to 0x38, the codes of Apple's Events.h
        kVK_ANSI_A, kVK_ANSI_B, kVK_ANSI_C, kVK_ANSI_D, kVK_ANSI_E, kVK_ANSI_F, kVK_ANSI_G, kVK_ANSI_H, kVK_ANSI_I, kVK_ANSI_J, kVK_ANSI_K, kVK_ANSI_L, kVK_ANSI_M,
        kVK_ANSI_N, kVK_ANSI_O, kVK_ANSI_P, kVK_ANSI_Q, kVK_ANSI_R, kVK_ANSI_S, kVK_ANSI_T, kVK_ANSI_U, kVK_ANSI_V, kVK_ANSI_W, kVK_ANSI_X, kVK_ANSI_Y, kVK_ANSI_Z,
        kVK_ANSI_1, kVK_ANSI_2, kVK_ANSI_3, kVK_ANSI_4, kVK_ANSI_5, kVK_ANSI_6, kVK_ANSI_7, kVK_ANSI_8, kVK_ANSI_9, kVK_ANSI_0,
        kVK_Return, kVK_Escape, kVK_Delete, kVK_Tab, kVK_Space, kVK_ANSI_Minus, kVK_ANSI_Equal, kVK_ANSI_LeftBracket, kVK_ANSI_RightBracket, kVK_ANSI_Backslash,
        kVK_ANSI_Backslash, kVK_ANSI_Semicolon, kVK_ANSI_Quote, kVK_ANSI_Grave, kVK_ANSI_Comma, kVK_ANSI_Period, kVK_ANSI_Slash,
    };
    static const uint8_t functions[] = {    // F1 to F12
        kVK_F1, kVK_F2, kVK_F3, kVK_F4, kVK_F5, kVK_F6, kVK_F7, kVK_F8, kVK_F9, kVK_F10, kVK_F11, kVK_F12,
    };
    _Static_assert(sizeof letters == 0x38 - 0x04 + 1, "one for each usage");
    if (usage >= 0x04 && usage <= 0x38) return letters[usage - 0x04];
    if (usage >= TK_F1 && usage <= TK_F12) return functions[usage - TK_F1];
    switch (usage) {
        case 0x4a: return kVK_Home;
        case 0x4b: return kVK_PageUp;
        case 0x4c: return kVK_ForwardDelete;
        case 0x4d: return kVK_End;
        case 0x4e: return kVK_PageDown;
        case 0x4f: return kVK_RightArrow;
        case 0x50: return kVK_LeftArrow;
        case 0x51: return kVK_DownArrow;
        case 0x52: return kVK_UpArrow;
        case 0x58: return kVK_ANSI_KeypadEnter;
    }
    return kNoKey;
}

static CGEventFlags flags_of(uint8_t mods, uint8_t usage) {
    CGEventFlags flags = kCGEventFlagMaskNonCoalesced | (g_caps ? kCGEventFlagMaskAlphaShift : 0);
    if (mods & TK_CTRL) flags |= kCGEventFlagMaskControl | NX_DEVICELCTLKEYMASK;
    if (mods & TK_SHIFT) flags |= kCGEventFlagMaskShift | NX_DEVICELSHIFTKEYMASK;
    if (mods & TK_OPT) flags |= kCGEventFlagMaskAlternate | NX_DEVICELALTKEYMASK;
    if (mods & TK_CMD) flags |= kCGEventFlagMaskCommand | NX_DEVICELCMDKEYMASK;
    if (usage >= TK_F1 && usage <= TK_F12) flags |= kCGEventFlagMaskSecondaryFn;                        // as the events of a real keyboard say
    if (usage >= 0x4a && usage <= 0x52) flags |= kCGEventFlagMaskSecondaryFn;
    if (usage >= 0x4f && usage <= 0x52) flags |= kCGEventFlagMaskNumericPad;
    return flags;
}

// Where the keys enter macOS: as those of a driver. The setting "tap" 1: only into the session of the user.
static CGEventTapLocation tap(void) { return [NSUserDefaults.standardUserDefaults integerForKey:@"tap"] == 1 ? kCGSessionEventTap : kCGHIDEventTap; }

static void post_key(CGKeyCode code, bool down, CGEventFlags flags, bool modifier, bool again) {
    static CGEventSourceRef source;
    if (!source) source = CGEventSourceCreate(kCGEventSourceStateHIDSystemState);
    CGEventRef event = CGEventCreateKeyboardEvent(source, code, down);
    if (!event) return;
    if (modifier) CGEventSetType(event, kCGEventFlagsChanged);
    CGEventSetFlags(event, flags);
    if (again) CGEventSetIntegerValueField(event, kCGKeyboardEventAutorepeat, 1);
    CGEventPost(tap(), event);
    CFRelease(event);
}

// What the function row does without fn, in the order of a MacBook: brightness, Mission Control, Spotlight, dictation, do not disturb, music, sound.
// The keys of ev_keymap.h go out as "system defined" events. Spotlight is 0x81 in the tables of IOHIDKeyboard.cpp; dictation and do not disturb are
// in none of Apple's files that were searched. A changed program has to be allowed again, so the codes can be set: defaults write
// org.unixnu.inputmethod.ScreenKeyboard key5 -int CODE (key4 to key6).
static void post_function(int index, bool down, uint8_t mods, bool again) {
    static const int16_t aux[12] = {NX_KEYTYPE_BRIGHTNESS_DOWN, NX_KEYTYPE_BRIGHTNESS_UP, -1, -1, -1, -1,
                                    NX_KEYTYPE_REWIND, NX_KEYTYPE_PLAY, NX_KEYTYPE_FAST, NX_KEYTYPE_MUTE, NX_KEYTYPE_SOUND_DOWN, NX_KEYTYPE_SOUND_UP};
    static const uint8_t codes[12] = {[3] = 0x81, [4] = 176, [5] = 178};
    if (g_show.locked && index >= 2 && index <= 5) return;      // they open something behind the lock screen
    if (index == 2) {
        if (down && !again) [NSWorkspace.sharedWorkspace openApplicationAtURL:[NSURL fileURLWithPath:@"/System/Applications/Mission Control.app"]
                                                                configuration:NSWorkspaceOpenConfiguration.configuration completionHandler:nil];
        return;
    }
    const NSInteger set = aux[index] < 0 ? [NSUserDefaults.standardUserDefaults integerForKey:[NSString stringWithFormat:@"key%d", index + 1]] : 0;
    if (aux[index] < 0) return post_key(set > 0 && set < 0x100 ? (CGKeyCode)set : codes[index], down, flags_of(mods, 0) | kCGEventFlagMaskSecondaryFn, false, again);
    const int state = down ? NX_KEYDOWN : NX_KEYUP;
    NSEvent *event = [NSEvent otherEventWithType:NSEventTypeSystemDefined location:NSZeroPoint modifierFlags:flags_of(mods, 0) | state << 8
                                       timestamp:NSProcessInfo.processInfo.systemUptime windowNumber:0 context:nil subtype:NX_SUBTYPE_AUX_CONTROL_BUTTONS
                                           data1:aux[index] << 16 | state << 8 | again data2:-1];
    CGEventPost(tap(), event.CGEvent);
}

static void post_step(const struct tk_step *step, bool again) {
    static const uint8_t codes[] = {kVK_Control, kVK_Shift, kVK_Option, kVK_Command};
    if (step->kind == TK_STEP_MOD) post_key(codes[tk_bit(step->what)], step->down, flags_of(step->mods, 0), true, false);
    else if (step->kind == TK_STEP_FN) post_key(kVK_Function, step->down, flags_of(step->mods, 0) | (step->down ? kCGEventFlagMaskSecondaryFn : 0), true, false);
    else if (step->kind == TK_STEP_FUNCTION) post_function(step->what, step->down, step->mods, again);
    else if (key_code(step->what) != kNoKey) post_key(key_code(step->what), step->down, flags_of(step->mods, step->what), false, again);
}

// A real keyboard is repeated by the driver; these are not. The last key that went down repeats, with the times of System Settings.
static dispatch_source_t g_repeat;
static struct tk_step g_repeated;

static void repeat_stop(void) {
    if (g_repeat) dispatch_source_cancel(g_repeat);
    g_repeat = nil;
}

static void repeat_start(const struct tk_step *step) {
    repeat_stop();
    if (!tk_repeats(step)) return;
    g_repeated = *step;
    g_repeat = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(g_repeat, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(NSEvent.keyRepeatDelay * NSEC_PER_SEC)),
                              (uint64_t)(MAX(NSEvent.keyRepeatInterval, 0.02) * NSEC_PER_SEC), NSEC_PER_MSEC);
    dispatch_source_set_event_handler(g_repeat, ^{ post_step(&g_repeated, true); });
    dispatch_resume(g_repeat);
}

static struct tk_report g_sent;

static void keys_send(const struct tk_report *reports, int count) {
    for (int i = 0; i < count; ++i) {
        struct tk_step steps[TK_STEPS];
        const int n = tk_steps(&g_sent, &reports[i], steps);
        for (int j = 0; j < n; ++j) {
            post_step(&steps[j], false);
            if (steps[j].kind == TK_STEP_MOD) continue;
            if (steps[j].down) repeat_start(&steps[j]);
            else if (steps[j].kind == g_repeated.kind && steps[j].what == g_repeated.what) repeat_stop();
        }
        g_sent = reports[i];
    }
}

/* ---------- 中/英 ---------- */

// The state of Caps Lock belongs to the driver (IOHIDSystem), as the light of every keyboard does.
static void caps_set(bool on) {
    static io_connect_t system;
    if (!system) {
        io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching(kIOHIDSystemClass));
        const kern_return_t rc = IOServiceOpen(service, mach_task_self(), kIOHIDParamConnectType, &system);
        IOObjectRelease(service);
        if (rc) os_log_error(tk_log(), "Caps Lock: 0x%x", rc);
    }
    const kern_return_t rc = system ? IOHIDSetModifierLockState(system, kIOHIDCapsLockState, on) : kIOReturnNotOpen;
    if (rc) os_log_error(tk_log(), "Caps Lock: 0x%x", rc);
    else g_caps = on;
}

static void next_input_source(void) {
    NSDictionary *want = @{(__bridge id)kTISPropertyInputSourceCategory : (__bridge id)kTISCategoryKeyboardInputSource,
                           (__bridge id)kTISPropertyInputSourceIsSelectCapable : @YES};
    NSArray *list = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)want, false));
    id now = CFBridgingRelease(TISCopyCurrentKeyboardInputSource());
    if (!list.count || !now) return;
    NSString *(^name)(id) = ^(id source) { return (__bridge NSString *)TISGetInputSourceProperty((__bridge TISInputSourceRef)source, kTISPropertyInputSourceID); };
    NSUInteger at = [list indexOfObjectPassingTest:^BOOL(id source, NSUInteger i, BOOL *stop) { (void)i; (void)stop; return [name(source) isEqual:name(now)]; }];
    const OSStatus rc = TISSelectInputSource((__bridge TISInputSourceRef)list[at == NSNotFound ? 0 : (at + 1) % list.count]);
    if (rc) os_log_error(tk_log(), "language: %d", (int)rc);
}

/* ---------- the keys on the screen ---------- */

@class KeyView;
static void place(void);

// One keyboard, also when it is split into two windows: shift under the left thumb counts for a letter under the right one.
static struct tk_state g_state;
static NSMutableDictionary<id, NSNumber *> *g_fingers;  // which key each finger went down on
static NSTimeInterval g_last_touch, g_mouse_down, g_caps_down;
static const NSTimeInterval kCapsHold = 0.4;    // shorter: the next language; longer, or while it is on: Caps Lock
static unsigned g_touches, g_clicks, g_most;            // since it was shown; never which keys
static bool g_split;

static void lift_all(void) {
    struct tk_report out[2];
    if (!g_show.locked && (g_touches || g_clicks)) os_log(     // on the lock screen it would tell how long the password is
        tk_log(), "touches=%u clicks=%u most at once=%u split=%d", g_touches, g_clicks, g_most, g_split);
    g_touches = g_clicks = g_most = 0;
    [g_fingers removeAllObjects];
    keys_send(out, tk_release(&g_state, out));
    redraw();
}

@interface KeyView : NSView
@property (nonatomic) enum tk_part part;
@end

@implementation KeyView

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent *)event { (void)event; return YES; }
- (BOOL)mouseDownCanMoveWindow { return NO; }

- (NSRect)rectOfKey:(int)key {
    const CGFloat unit = (NSWidth(self.bounds) - 2 * kEdge) / tk_units(self.part), row = (NSHeight(self.bounds) - 2 * kEdge) / TK_ROWS;
    const NSRect r = NSMakeRect(kEdge + tk_left(key, self.part) * unit, kEdge + tk_table[key].row * row, tk_width(key, self.part) * unit, row);
    if (NSWidth(r) <= 0) return NSZeroRect;
    return NSInsetRect(r, 3, 3);
}

- (int)keyAt:(NSPoint)p {
    const NSRect in = NSInsetRect(self.bounds, kEdge, kEdge);
    p.x = MIN(MAX(p.x, NSMinX(in)), NSMaxX(in) - 0.5);      // the border belongs to the outer keys
    p.y = MIN(MAX(p.y, NSMinY(in)), NSMaxY(in) - 0.5);
    return tk_hit(self.part, (p.x - kEdge) / NSWidth(in) * tk_units(self.part), (p.y - kEdge) / NSHeight(in) * TK_ROWS);
}

- (void)press:(id)finger at:(NSPoint)point {
    const int key = [self keyAt:point];
    if (key < 0 || g_fingers[finger]) return;
    const uint8_t before = tk_mods(&g_state);
    struct tk_report out[2];
    g_fingers[finger] = @(key);
    g_most = MAX(g_most, (unsigned)g_fingers.count);
    if (tk_table[key].mod) tk_mod_down(&g_state, tk_table[key].mod, NSProcessInfo.processInfo.systemUptime);
    else if (tk_table[key].usage == TK_FN) keys_send(out, tk_fn(&g_state, true, out)), redraw();
    else if (tk_table[key].usage == TK_CAPS) g_caps_down = NSProcessInfo.processInfo.systemUptime;
    else keys_send(out, tk_key_down(&g_state, tk_table[key].usage, out));
    [self changed:key from:before];
}

// The space bar has a piece in each half: it is up when both thumbs are.
- (BOOL)held:(uint8_t)usage {
    for (NSNumber *key in g_fingers.allValues) if (tk_table[key.intValue].usage == usage) return YES;
    return NO;
}

- (void)lift:(id)finger {
    NSNumber *held = g_fingers[finger];
    if (!held) return;
    [g_fingers removeObjectForKey:finger];
    const int key = held.intValue;
    const uint8_t before = tk_mods(&g_state), usage = tk_table[key].usage;
    struct tk_report out[2];
    if (tk_table[key].mod) keys_send(out, tk_mod_up(&g_state, tk_table[key].mod, NSProcessInfo.processInfo.systemUptime, out));
    else if (usage == TK_FN) keys_send(out, tk_fn(&g_state, false, out)), redraw();
    else if (usage == TK_CAPS) {
        if (g_caps || NSProcessInfo.processInfo.systemUptime - g_caps_down >= kCapsHold) caps_set(!g_caps), redraw();
        else if (!g_show.locked) next_input_source();
    }
    else if (![self held:usage]) keys_send(out, tk_key_up(&g_state, usage, out));
    [self changed:key from:before];
    if (usage == TK_SPLIT) dispatch_async(dispatch_get_main_queue(), ^{
        lift_all();
        g_split = !g_split;
        [NSUserDefaults.standardUserDefaults setBool:g_split forKey:SPLIT_SETTING];
        place();
    });
    if (usage == TK_HIDE) dispatch_async(dispatch_get_main_queue(), ^{ tk_toggle(&g_show); update(); });
}

- (void)changed:(int)key from:(uint8_t)mods {
    if (mods != tk_mods(&g_state)) redraw();
    else [self setNeedsDisplayInRect:[self rectOfKey:key]];
}

// The pointer of a trackpad or mouse. A touch can arrive as a click as well: it counts once.
- (void)mouseDown:(NSEvent *)event {
    const NSTimeInterval now = NSProcessInfo.processInfo.systemUptime;
    if (now - g_last_touch < 0.5) return;
    g_mouse_down = now;
    ++g_clicks;
    [self press:@"pointer" at:[self convertPoint:event.locationInWindow fromView:nil]];
}
- (void)mouseUp:(NSEvent *)event { (void)event; [self lift:@"pointer"]; }

- (void)touches:(NSEvent *)event phase:(NSTouchPhase)phase {
    for (NSTouch *touch in [event touchesMatchingPhase:phase inView:self]) {
        if (touch.type != NSTouchTypeDirect) continue;
        const id finger = touch.identity;
        g_last_touch = NSProcessInfo.processInfo.systemUptime;
        if (phase != NSTouchPhaseBegan) { [self lift:finger]; continue; }
        ++g_touches;
        NSNumber *clicked = g_fingers[@"pointer"];
        if (clicked && g_last_touch - g_mouse_down < 0.1) {     // the click of this very touch came first
            [g_fingers removeObjectForKey:@"pointer"];
            g_fingers[finger] = clicked;
        } else [self press:finger at:[touch locationInView:self]];
    }
}

static void write_text(NSString *text, NSRect r, CGFloat size, NSColor *ink) {
    NSMutableParagraphStyle *middle = [NSMutableParagraphStyle new];
    middle.alignment = NSTextAlignmentCenter;
    NSDictionary *style = @{NSFontAttributeName : [NSFont systemFontOfSize:size], NSForegroundColorAttributeName : ink, NSParagraphStyleAttributeName : middle};
    const CGFloat h = [text sizeWithAttributes:style].height;
    [text drawInRect:NSMakeRect(NSMinX(r), NSMidY(r) - h / 2, NSWidth(r), h) withAttributes:style];
}

static void draw_symbol(NSString *name, NSRect r, CGFloat size, NSColor *ink) {
    NSImageSymbolConfiguration *how = [NSImageSymbolConfiguration configurationWithPointSize:size weight:NSFontWeightRegular];
    how = [how configurationByApplyingConfiguration:[NSImageSymbolConfiguration configurationWithHierarchicalColor:ink]];
    NSImage *image = [[NSImage imageWithSystemSymbolName:name accessibilityDescription:nil] imageWithSymbolConfiguration:how];
    const NSSize s = image.size;
    [image drawInRect:NSMakeRect(NSMidX(r) - s.width / 2, NSMidY(r) - s.height / 2, s.width, s.height) fromRect:NSZeroRect
            operation:NSCompositingOperationSourceOver fraction:1 respectFlipped:YES hints:nil];
}

- (void)drawRect:(NSRect)dirty {
    const uint8_t mods = tk_mods(&g_state);
    const BOOL shift = (mods & TK_SHIFT) != 0;
    for (int i = 0; i < tk_count; ++i) {
        const NSRect r = [self rectOfKey:i];
        if (NSIsEmptyRect(r) || !NSIntersectsRect(r, dirty)) continue;
        const struct tk_key *k = &tk_table[i];
        const BOOL types = k->upper && k->usage, letter = types && k->upper[0] >= 'A' && k->upper[0] <= 'Z', narrow = NSWidth(r) < 56;
        const BOOL lit = [g_fingers.allValues containsObject:@(i)] || (k->mod & mods);
        [(lit ? NSColor.controlAccentColor : types || k->usage == 0x2c ? NSColor.controlColor : NSColor.quaternaryLabelColor) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:r xRadius:9 yRadius:9] fill];
        NSColor *ink = lit ? NSColor.whiteColor : NSColor.labelColor, *faint = lit ? NSColor.whiteColor : NSColor.secondaryLabelColor;
        const NSRect top = NSMakeRect(NSMinX(r), NSMinY(r) + 4, NSWidth(r), NSHeight(r) * 0.55), low = NSMakeRect(NSMinX(r), NSMaxY(r) - 19, NSWidth(r), 15);
        if (types) {
            write_text(@(shift || (letter && g_caps) ? k->upper : k->label), r, narrow ? 21 : 23, ink);
            if (!letter && !shift)          // the sign above
                [@(k->upper) drawAtPoint:NSMakePoint(NSMinX(r) + (narrow ? 5 : 7), NSMinY(r) + (narrow ? 2 : 4))
                          withAttributes:@{NSFontAttributeName : [NSFont systemFontOfSize:narrow ? 10 : 12], NSForegroundColorAttributeName : faint}];
        } else if (k->usage >= TK_F1 && k->usage <= TK_F12 && tk_fn_down(&g_state) != g_state.standard) {
            write_text(@(k->label), r, 16, ink);    // now it is F1 and so on
        } else if (k->symbol) {
            draw_symbol(@(k->symbol), top, 15, ink);
            write_text(@(k->label), low, 10, faint);
        } else if (k->upper) {              // control, option, command
            write_text(@(k->upper), top, 17, ink);
            write_text(@(k->label), low, narrow ? 10 : 11, faint);
        } else {
            write_text(@(k->usage == TK_SPLIT && g_split ? "合并" : k->label), r, k->usage >= 0x4c && k->usage <= 0x52 ? 21 : narrow ? 13 : 15, ink);
        }
        if (k->mod == TK_SHIFT && (g_state.lock & TK_SHIFT)) {
            [NSColor.whiteColor setFill];
            NSRectFill(NSMakeRect(NSMidX(r) - 9, NSMaxY(r) - 10, 18, 2));
        }
        if (k->usage == TK_CAPS && g_caps) {        // the light, in the corner as on the real one
            [NSColor.systemGreenColor setFill];
            [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMinX(r) + 7, NSMinY(r) + 7, 6, 6)] fill];
        }
    }
}
@end

// Fingers on a screen reach gesture recognizers, not the touch methods of a view (NSResponder.h of the SDK).
@interface KeyTouches : NSGestureRecognizer
@end

@implementation KeyTouches
- (void)touchesBeganWithEvent:(NSEvent *)event {
    [super touchesBeganWithEvent:event];
    [(KeyView *)self.view touches:event phase:NSTouchPhaseBegan];
    self.state = self.state == NSGestureRecognizerStatePossible ? NSGestureRecognizerStateBegan : NSGestureRecognizerStateChanged;
}
- (void)finish:(NSEvent *)event phase:(NSTouchPhase)phase {
    [(KeyView *)self.view touches:event phase:phase];
    if (![event touchesMatchingPhase:NSTouchPhaseTouching inView:self.view].count) self.state = NSGestureRecognizerStateEnded;
}
- (void)touchesEndedWithEvent:(NSEvent *)event { [super touchesEndedWithEvent:event]; [self finish:event phase:NSTouchPhaseEnded]; }
- (void)touchesCancelledWithEvent:(NSEvent *)event { [super touchesCancelledWithEvent:event]; [self finish:event phase:NSTouchPhaseCancelled]; }
- (BOOL)canPreventGestureRecognizer:(NSGestureRecognizer *)other { (void)other; return YES; }
- (BOOL)canBePreventedByGestureRecognizer:(NSGestureRecognizer *)other { (void)other; return NO; }
@end

/* ---------- the panels ---------- */

@interface KeyPanel : NSPanel
@end
@implementation KeyPanel
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

static KeyPanel *g_panels[2];               // the second one only when split
static KeyView *g_views[2];
static __weak id g_client;                  // the text field with the focus

static NSScreen *tablet_screen(void) {
    for (NSScreen *screen in NSScreen.screens)
        if (CGDisplayIsBuiltin([screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue])) return screen;
    return NSScreen.screens.firstObject;
}

static void redraw(void) { for (int i = 0; i < 2; ++i) g_views[i].needsDisplay = YES; }

static void place(void) {
    NSScreen *screen = tablet_screen();
    if (!screen) return;
    const NSRect all = screen.frame, free = screen.visibleFrame;
    NSRect frames[2] = {NSZeroRect, NSZeroRect}, line = NSZeroRect;
    if (g_split) {
        const NSInteger set = [NSUserDefaults.standardUserDefaults integerForKey:@"splitkey"];
        const CGFloat size = set >= 40 && set <= 80 ? set : kSplitKey, height = TK_ROWS * size + 2 * kEdge, most = floor(NSWidth(all) / 2);      // narrower keys on a small screen, never one half over the other
        const CGFloat left = MIN(tk_units(TK_LEFT) * size / 4 + 2 * kEdge, most), right = MIN(tk_units(TK_RIGHT) * size / 4 + 2 * kEdge, most);
        frames[0] = NSMakeRect(NSMinX(all), NSMinY(all), left, height);
        frames[1] = NSMakeRect(NSMaxX(all) - right, NSMinY(all), right, height);
    } else {
        frames[0] = NSMakeRect(NSMinX(all), NSMinY(all), NSWidth(all), TK_ROWS * row_height(NSWidth(all) > NSHeight(all)) + 2 * kEdge);
    }
    // Under the menu bar instead, when the keyboard would cover the line that is written.
    if (!g_show.locked) @try { [g_client attributesForCharacterIndex:0 lineHeightRectangle:&line]; } @catch (NSException *e) { (void)e; }
    line.size.width = MAX(NSWidth(line), 1);
    const CGFloat height = NSHeight(frames[0]);
    if (NSHeight(line) > 0 && (NSIntersectsRect(line, frames[0]) || NSIntersectsRect(line, frames[1])) && NSMaxY(line) < NSMaxY(free) - height)
        frames[0].origin.y = frames[1].origin.y = NSMaxY(free) - height;
    // The lock screen has its password field in the middle, near the lower edge: beside the halves when there is room between them, else we go up.
    const NSInteger where = [NSUserDefaults.standardUserDefaults integerForKey:@"lockplace"];       // 1: always down, 2: always up
    if (g_show.locked && (where == 2 || (where != 1 && !(g_split && NSMinX(frames[1]) - NSMaxX(frames[0]) >= kLockGap))))
        frames[0].origin.y = frames[1].origin.y = NSMaxY(free) - height;
    for (int i = 0; i < 2; ++i) {
        g_views[i].part = !g_split ? TK_WHOLE : i ? TK_RIGHT : TK_LEFT;
        if (i && !g_split) { [g_panels[i] orderOut:nil]; continue; }
        [g_panels[i] setFrame:frames[i] display:YES];
        [g_panels[i] orderFrontRegardless];
    }
    redraw();
}

static void make_panel(int i) {
    KeyPanel *panel = g_panels[i] = [[KeyPanel alloc] initWithContentRect:NSMakeRect(0, 0, 800, 330)
                                                                styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                                                  backing:NSBackingStoreBuffered defer:NO];
    panel.level = CGWindowLevelForKey(kCGPopUpMenuWindowLevelKey) - 1;      // above the Dock, below the candidates of the input method
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary |
                               NSWindowCollectionBehaviorStationary | NSWindowCollectionBehaviorIgnoresCycle;
    panel.canBecomeVisibleWithoutLogin = YES;
    panel.hidesOnDeactivate = NO;
    panel.releasedWhenClosed = NO;
    panel.opaque = NO;
    panel.backgroundColor = NSColor.clearColor;
    panel.animationBehavior = NSWindowAnimationBehaviorNone;
    NSVisualEffectView *glass = [[NSVisualEffectView alloc] initWithFrame:panel.contentLayoutRect];
    glass.material = NSVisualEffectMaterialMenu;
    glass.blendingMode = NSVisualEffectBlendingModeBehindWindow;
    glass.state = NSVisualEffectStateActive;
    KeyView *view = g_views[i] = [[KeyView alloc] initWithFrame:glass.bounds];
    view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    KeyTouches *touches = [[KeyTouches alloc] initWithTarget:nil action:NULL];
    touches.allowedTouchTypes = NSTouchTypeMaskDirect;
    [view addGestureRecognizer:touches];
    [glass addSubview:view];
    panel.contentView = glass;
}

/* ---------- the lock screen ---------- */

// The lock screen is a space of its own above all others (level 300). Apple's on-screen keyboard gets over it with the space of VoiceOver (level 600):
// AXVMutableWindowSpace of AccessibilityVisuals (26C91), automaticallyRiseToVoiceOverLevelInLockScreen. Its class for that is used here as it is.
@protocol WindowSpace
+ (id<WindowSpace>)sharedSpaceAtVoiceOverLevel;
- (void)addWindow:(NSWindow *)window;
@end

static NSPanel *g_button;

static void over_lock(NSWindow *window) {
    static id<WindowSpace> space;
    if (!space) {
        dlopen("/System/Library/PrivateFrameworks/AccessibilitySupport.framework/Versions/A/Frameworks/AccessibilityVisuals.framework/AccessibilityVisuals", RTLD_LAZY);
        Class class = NSClassFromString(@"AXVWindowSpace");
        if ([class respondsToSelector:@selector(sharedSpaceAtVoiceOverLevel)]) space = [(Class<WindowSpace>)class sharedSpaceAtVoiceOverLevel];
        os_log(tk_log(), "space over the lock screen: %d", space != nil);
    }
    if ([(id)space respondsToSelector:@selector(addWindow:)]) [space addWindow:window];
}

static void make_button(id target, SEL action) {
    g_button = [[KeyPanel alloc] initWithContentRect:NSMakeRect(0, 0, 72, 52) styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                             backing:NSBackingStoreBuffered defer:NO];
    g_button.level = g_panels[0].level;
    g_button.collectionBehavior = g_panels[0].collectionBehavior;
    g_button.canBecomeVisibleWithoutLogin = YES;
    g_button.hidesOnDeactivate = NO;
    g_button.releasedWhenClosed = NO;
    g_button.opaque = NO;
    g_button.backgroundColor = NSColor.clearColor;
    NSImage *image = [NSImage imageWithSystemSymbolName:@"keyboard" accessibilityDescription:@"Touch keyboard"];
    NSButton *button = [NSButton buttonWithImage:[image imageWithSymbolConfiguration:[NSImageSymbolConfiguration configurationWithPointSize:26 weight:NSFontWeightRegular]]
                                          target:target action:action];
    button.frame = NSMakeRect(0, 0, 72, 52);
    button.bordered = NO;
    button.contentTintColor = NSColor.whiteColor;
    button.wantsLayer = YES;
    button.layer.backgroundColor = [NSColor colorWithWhite:0.14 alpha:0.9].CGColor;
    button.layer.cornerRadius = 12;
    g_button.contentView = button;
}

static void lock(bool locked) {
    if (locked == g_show.locked) return;
    lift_all();
    tk_lock(&g_show, locked);
    // New windows each time: taken out of the high space again, a window that is not shown at that moment is in no space at all and stays unseen.
    for (int i = 0; i < 2; ++i) {
        [g_panels[i] orderOut:nil];
        make_panel(i);
        if (locked) over_lock(g_panels[i]);
    }
    if (locked) over_lock(g_button);    // shown only there
    update();
}

static void look(void) {            // a second after a change on the lock screen: is it covered?
#ifndef TK_TRIAL
    if (!g_show.locked) return;
#endif
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        char seen[3];
        NSWindow *all[] = {g_panels[0], g_panels[1], g_button};
        for (int i = 0; i < 3; ++i) seen[i] = !all[i].visible ? '-' : all[i].occlusionState & NSWindowOcclusionStateVisible ? 'y' : 'n';
        os_log(tk_log(), "locked %d, to be seen: keys %c%c button %c%{public}s", g_show.locked, seen[0], seen[1], seen[2],
               CGDisplayIsAsleep(CGMainDisplayID()) ? ", but the screen is off" : "");
#ifdef TK_TRIAL
        CFArrayRef (*spaces)(int, int, CFArrayRef) = dlsym(RTLD_DEFAULT, "SLSCopySpacesForWindows");
        int (*connection)(void) = dlsym(RTLD_DEFAULT, "SLSMainConnectionID");
        for (int i = 0; i < 3 && spaces && connection; ++i)
            os_log(tk_log(), "window %d in spaces %{public}@", i, CFBridgingRelease(spaces(connection(), 15, (__bridge CFArrayRef)@[ @(all[i].windowNumber) ])));
#endif
    });
}

static void update(void) {
    look();
    const bool show = tk_visible(&g_show) && allowed();
    NSScreen *screen = tk_button(&g_show) && allowed() ? tablet_screen() : nil;
    if (screen) [g_button setFrameOrigin:NSMakePoint(NSMaxX(screen.frame) - 92, NSMinY(screen.frame) + 20)], [g_button orderFrontRegardless];
    else [g_button orderOut:nil];
    if (show == g_panels[0].visible) return;
    os_log(tk_log(), "%{public}s focus=%d real=%d asked=%d split=%d", show ? "shown" : "hidden", g_show.focus, g_show.real, g_show.asked, g_split);
    if (!show) {
        lift_all();
        for (int i = 0; i < 2; ++i) [g_panels[i] orderOut:nil];
        return;
    }
    // "Use F1, F2, etc. keys as standard function keys" of System Settings.
    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    g_state.standard = [CFBridgingRelease(CFPreferencesCopyAppValue(CFSTR("com.apple.keyboard.fnState"), kCFPreferencesAnyApplication)) boolValue];
    // Other places for the keys, without a new build: defaults write org.unixnu.inputmethod.ScreenKeyboard layout "..." (tk_load in TouchKeys.h).
    NSString *layout = [NSUserDefaults.standardUserDefaults stringForKey:@"layout"];
    if (!tk_load(layout.UTF8String)) os_log(tk_log(), "the layout of the setting does not fit, using the built-in one");
    place();
#ifdef TK_TRIAL
    for (int i = 0; i < 1 + g_split; ++i) {             // only the keyboard itself
        KeyView *view = g_views[i];
        NSBitmapImageRep *picture = [view bitmapImageRepForCachingDisplayInRect:view.bounds];
        [view cacheDisplayInRect:view.bounds toBitmapImageRep:picture];
        [[picture representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:[NSString stringWithFormat:@"/tmp/touch-keyboard-%d.png", i] atomically:YES];
        os_log(tk_log(), "frame %{public}@", NSStringFromRect(g_panels[i].frame));
    }
#endif
}

/* ---------- what macOS and the hardware tell ---------- */

static NSUInteger g_focus_change;

@interface TouchKeyboardController : IMKInputController
@end

@implementation TouchKeyboardController
- (void)activateServer:(id)sender {
    [super activateServer:sender];
    ++g_focus_change;
    g_client = sender;
    tk_focus(&g_show, true);
    update();
}
- (void)deactivateServer:(id)sender {
    [super deactivateServer:sender];
    const NSUInteger change = ++g_focus_change;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(kHideDelay * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (change != g_focus_change) return;
        tk_focus(&g_show, false);
        update();
    });
}
@end

static long number(io_service_t service, CFStringRef key) {
    CFTypeRef v = IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0);
    long n = -1;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID()) CFNumberGetValue(v, kCFNumberLongType, &n);
    if (v) CFRelease(v);
    return n;
}

static bool real_keyboard(void) {
    io_iterator_t all = 0;
    bool found = false;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOHIDDeviceKey), &all)) return false;
    for (io_service_t s; (s = IOIteratorNext(all)); IOObjectRelease(s)) {
        if (number(s, CFSTR(kIOHIDPrimaryUsagePageKey)) != 1 || number(s, CFSTR(kIOHIDPrimaryUsageKey)) != 6) continue;
        NSString *how = CFBridgingRelease(IORegistryEntryCreateCFProperty(s, CFSTR(kIOHIDTransportKey), kCFAllocatorDefault, 0));
        if (![how isEqual:@"Virtual"]) found = true;        // ours is a virtual one
    }
    IOObjectRelease(all);
    return found;
}

static void keyboards_changed(void *context, io_iterator_t some) {
    (void)context;
    for (io_service_t s; (s = IOIteratorNext(some));) IOObjectRelease(s);
    tk_real(&g_show, real_keyboard());
    update();
}

static void watch_keyboards(void) {
    static io_iterator_t come, gone;
    IONotificationPortRef port = IONotificationPortCreate(kIOMainPortDefault);
    IONotificationPortSetDispatchQueue(port, dispatch_get_main_queue());
    if (!IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, IOServiceMatching(kIOHIDDeviceKey), keyboards_changed, NULL, &come))
        keyboards_changed(NULL, come);
    if (!IOServiceAddMatchingNotification(port, kIOTerminatedNotification, IOServiceMatching(kIOHIDDeviceKey), keyboards_changed, NULL, &gone))
        keyboards_changed(NULL, gone);
}

@interface Main : NSObject <NSApplicationDelegate>
@end

@implementation Main {
    NSStatusItem *_item;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note {
    (void)note;
    g_fingers = [NSMutableDictionary dictionary];
    g_split = [NSUserDefaults.standardUserDefaults boolForKey:SPLIT_SETTING];
    make_panel(0);
    make_panel(1);
    make_button(self, @selector(toggle:));
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(turned:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
    if (g_login) {                  // as on the lock screen, until macOS ends us at the login
        watch_keyboards();
        lock(true);
        os_log(tk_log(), "started in the login window, real keyboard %d, allowed %d", g_show.real, g_allowed);
        return;
    }
    _item = [NSStatusBar.systemStatusBar statusItemWithLength:NSSquareStatusItemLength];
    _item.button.image = [NSImage imageWithSystemSymbolName:@"keyboard" accessibilityDescription:@"Touch keyboard"];
    _item.button.target = self;
    _item.button.action = @selector(toggle:);
    [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(toggle:) name:TOGGLE object:nil
                                            suspensionBehavior:NSNotificationSuspensionBehaviorDeliverImmediately];
    watch_keyboards();
    for (NSString *name in @[ LOCKED, UNLOCKED ])
        [NSDistributedNotificationCenter.defaultCenter addObserver:self selector:@selector(locked:) name:name object:nil
                                                suspensionBehavior:NSNotificationSuspensionBehaviorDeliverImmediately];
    // Restarted while it was locked, the tablet logs in and is locked again, perhaps before we run.
    NSDictionary *session = CFBridgingRelease(CGSessionCopyCurrentDictionary());
    lock([session[@"CGSSessionScreenIsLocked"] boolValue]);
#ifdef TK_TRIAL
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"unlock"])           // as if it were unlocked and called, then locked again
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            lock(false), tk_toggle(&g_show), update();
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * (int64_t)NSEC_PER_SEC), dispatch_get_main_queue(), ^{ lock(true), tk_toggle(&g_show), update(); });
        });
#endif
    os_log(tk_log(), "started, real keyboard %d locked %d", g_show.real, g_show.locked);
}
- (void)locked:(NSNotification *)note { lock([note.name isEqual:LOCKED]); }
- (void)toggle:(id)sender {
    (void)sender;
    const bool again = g_asked;
    if (g_allowed || !tk_visible(&g_show)) tk_toggle(&g_show);      // while it waits for the yes, a second press does not call it off
    update();
    if (again && !g_allowed && !g_login)        // macOS asks only once; from then on the switch is on this page
        [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.settings.PrivacySecurity.extension?Privacy_Accessibility"]];
}
- (void)turned:(NSNotification *)note { (void)note; if (g_panels[0].visible) { lift_all(); place(); } else update(); }
@end

/* ---------- switching it on and off ---------- */

static TISInputSourceRef palette(void) {
    NSDictionary *ours = @{(__bridge id)kTISPropertyBundleID : NSBundle.mainBundle.bundleIdentifier};
    NSArray *list = CFBridgingRelease(TISCreateInputSourceList((__bridge CFDictionaryRef)ours, true));
    return list.count ? (TISInputSourceRef)CFBridgingRetain(list[0]) : NULL;
}

static int command(const char *what) {
    if (!strcmp(what, "--toggle")) {
        [NSDistributedNotificationCenter.defaultCenter postNotificationName:TOGGLE object:nil userInfo:nil deliverImmediately:YES];
        return 0;
    }
    if (!strcmp(what, "--allowed")) return !CGPreflightPostEventAccess();
    const bool on = !strcmp(what, "--on"), choose = !strcmp(what, "--select");
    if (!on && !choose && strcmp(what, "--off")) return fprintf(stderr, "TouchKeyboard [--on | --off | --toggle]\n"), 2;
    if (on) TISRegisterInputSource((__bridge CFURLRef)NSBundle.mainBundle.bundleURL);
    TISInputSourceRef source = palette();
    if (!source) return fprintf(stderr, "macOS does not know this input method yet\n"), 1;
    OSStatus rc = noErr;
    if (choose) rc = TISSelectInputSource(source);
    else if (!on) TISDeselectInputSource(source), rc = TISDisableInputSource(source);
    else if ((rc = TISSelectInputSource(source))) {
        // For an input method that is not Apple's this opens System Settings, where the owner is asked. (TSMEnableInputSourceWithOptions of
        // HIToolbox, 26C91.) It is asked once; this process goes on seeing the old answer, so new ones look for it.
        TISEnableInputSource(source);
        printf("Please allow it in System Settings.\n");
        fflush(stdout);
        for (int i = 0; rc && i < 60; ++i) {
            sleep(1);
            NSTask *task = [NSTask new];
            task.executableURL = NSBundle.mainBundle.executableURL;
            task.arguments = @[ @"--select" ];
            if (![task launchAndReturnError:nil]) break;
            [task waitUntilExit];
            rc = task.terminationStatus;
        }
    }
    CFRelease(source);
    if (!choose) printf("%s\n", rc ? "not done" : on ? "on" : "off");
    return rc != noErr;
}

int main(int argc, char **argv) {
    @autoreleasepool {
        g_login = argc > 1 && !strcmp(argv[1], "--login");
        if (!g_login && argc > 1 && argv[1][0] == '-' && argv[1][1] == '-') return command(argv[1]);
        static IMKServer *server;
        static Main *delegate;
        if (!g_login) server = [[IMKServer alloc] initWithName:NSBundle.mainBundle.infoDictionary[@"InputMethodConnectionName"]
                                bundleIdentifier:NSBundle.mainBundle.bundleIdentifier];
        NSApplication *app = NSApplication.sharedApplication;
        delegate = [Main new];
        app.delegate = delegate;
        app.activationPolicy = NSApplicationActivationPolicyAccessory;
        if (!server && !g_login) os_log_error(tk_log(), "no input method server");
        [app run];
    }
    return 0;
}
