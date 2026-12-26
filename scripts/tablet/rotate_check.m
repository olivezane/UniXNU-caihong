// rotate_check.m: can macOS turn the built-in display of this tablet? Turns it by 180, 90 and 270 degrees, some seconds each, and says what
// changed. It always goes back to 0: at the end, at a signal, and through a second process should this one die. Started by
// scripts/tablet_rotate_check.sh. The person at the tablet has to look at the picture and touch the marked corner: no program can judge that.
#import <Cocoa/Cocoa.h>
#include <dlfcn.h>
#include <signal.h>
#include <sys/sysctl.h>
#include <sys/wait.h>

static void *setter;
static CGDirectDisplayID display;

static double angle(void) { return CGDisplayRotation(display); }
// The argument is not documented: a float in the systems seen so far, a whole number is tried as well. Read back, never assumed.
static const char *turn(int degrees) {
    const int a = ((int (*)(uint32_t, float))setter)(display, (float)degrees);
    for (int i = 0; i < 20 && fabs(angle() - degrees) > 1; ++i) usleep(100000);
    if (fabs(angle() - degrees) <= 1) return "float";
    const int b = ((int (*)(uint32_t, int))setter)(display, degrees);
    for (int i = 0; i < 20 && fabs(angle() - degrees) > 1; ++i) usleep(100000);
    if (fabs(angle() - degrees) <= 1) return "int";
    static char text[80];
    snprintf(text, sizeof text, "no (answers %d and %d)", a, b);
    return text;
}
static void back(int s) { (void)s; ((int (*)(uint32_t, float))setter)(display, 0.0f); _exit(3); }

static void state(const char *name) {
    char v[4096] = ""; size_t n = sizeof v - 1;
    if (sysctlbyname(name, v, &n, NULL, 0)) { printf("  %s: no value\n", name); return; }
    v[n < sizeof v ? n : sizeof v - 1] = 0;
    const char *only = strstr(name, "sensors") ? strstr(v, "accel(") : v;
    if (!only) only = v;
    printf("  %s: %.*s\n", name + strlen("hw.opd2404_"), (int)strcspn(only, "\n"), only);
}

@interface Mark : NSView @property(copy) NSString *text; @property int touches; @end
@implementation Mark
- (void)drawRect:(NSRect)r {
    [NSColor.blackColor setFill]; NSRectFill(self.bounds);
    [NSColor.systemRedColor setFill]; NSRectFill(NSMakeRect(0, self.bounds.size.height - 200, 200, 200));   // top left
    [self.text drawAtPoint:NSMakePoint(260, self.bounds.size.height - 160)
            withAttributes:@{NSFontAttributeName: [NSFont boldSystemFontOfSize:40], NSForegroundColorAttributeName: NSColor.whiteColor}];
}
- (void)mouseDown:(NSEvent *)e {
    const NSPoint p = [self convertPoint:e.locationInWindow fromView:nil];
    const BOOL hit = p.x < 200 && p.y > self.bounds.size.height - 200;
    self.touches += hit;
    printf("  touch at %.0f, %.0f from the top left: %s\n", p.x, self.bounds.size.height - p.y, hit ? "on the red corner" : "elsewhere");
}
@end

static void spin(double seconds) {
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:seconds];
    for (NSEvent *e; (e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end inMode:NSDefaultRunLoopMode dequeue:YES]);) [NSApp sendEvent:e];
}

int main(int argc, char **argv) {
    const BOOL restore = argc > 1 && !strcmp(argv[1], "back");
    const int seconds = argc > 1 && !restore ? atoi(argv[1]) : 8;
    setvbuf(stdout, NULL, _IOLBF, 0);
    display = CGMainDisplayID();
    setter = dlsym(dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_NOW), "SLSSetDisplayRotation");
    if (!setter || seconds < 2 || seconds > 20) { puts("no function to turn the display, or a bad number of seconds"); return 1; }
    if (restore) { if (angle() != 0) turn(0); return angle() != 0; }
    if (!CGDisplayIsBuiltin(display)) { puts("the main display is not the built-in one; nothing done"); return 1; }
    if (angle() != 0) { printf("the display is turned already (%.0f); nothing done\n", angle()); return 1; }

    // Brings the picture back when this process is gone or hangs.
    const pid_t me = getpid();
    if (!fork()) {
        setsid();
        for (int i = 0; i < seconds * 4 + 60 && !kill(me, 0); ++i) sleep(1);
        kill(me, SIGKILL);
        execl(argv[0], argv[0], "back", NULL);          // a new image: frameworks do not work after fork alone
        _exit(0);
    }
    for (int s = 0; s < 4; ++s) signal((int[]){SIGINT, SIGTERM, SIGHUP, SIGSEGV}[s], back);

    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        state("hw.opd2404_sensors_status");
        int failed = 0;
        const int turns[] = {180, 90, 270};
        for (int i = 0; i < 3; ++i) {
            printf("%d degrees\n", turns[i]);
            const char *how = turn(turns[i]);
            const CGRect b = CGDisplayBounds(display);
            const BOOL turned = fabs(angle() - turns[i]) <= 1;
            printf("  turned: %s, now %.0f degrees, %.0f x %.0f points\n", how, angle(), b.size.width, b.size.height);
            if (!turned) { ++failed; continue; }
            if (turns[i] != 180 && b.size.width > b.size.height) { puts("  the picture did not become upright"); ++failed; }
            NSWindow *w = [[NSWindow alloc] initWithContentRect:NSScreen.mainScreen.frame styleMask:NSWindowStyleMaskBorderless
                                                        backing:NSBackingStoreBuffered defer:NO];
            Mark *m = [Mark new];
            m.text = [NSString stringWithFormat:@"%d°  请点红色方块", turns[i]];
            w.level = NSScreenSaverWindowLevel; w.contentView = m; w.releasedWhenClosed = NO;
            [w makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
            spin(seconds);
            printf("  touches on the red corner: %d\n", m.touches);
            state("hw.opd2404_display_pacing");
            [w orderOut:nil]; spin(0.2);
        }
        printf("back to 0: %s\n", turn(0));
        return failed || angle() != 0;
    }
}
