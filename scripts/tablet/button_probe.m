// button_probe: opens one window of its own and holds a finger on each of its three window buttons for a moment, through the touch driver
// (hw.opd2404_touch_inject). With "mouse" as third argument it uses mouse events instead; macOS enlarges the buttons only for a finger. The buttons
// of this window do nothing. Meanwhile it saves what the panel really shows of the corner with the buttons (hw.opd2404_dpu_region, only in images
// built with UNIXNU_PAD_SCREEN_DIAG=1) and, after each press, how that corner should look. Only this window is recorded: it stays
// above the windows of all other programs. Built and started by scripts/tablet_button_probe.sh.
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#include <pthread.h>
#include <sys/sysctl.h>
enum { W = 480, H = 240, MARGIN = 80 };    // the enlarged buttons are a window of their own, larger than the corner
@interface ProbeWindow : NSWindow @end   // its buttons do nothing
@implementation ProbeWindow
- (void)performClose:(id)s {}
- (void)close {}
- (void)miniaturize:(id)s {}
- (void)performMiniaturize:(id)s {}
- (void)zoom:(id)s {}
- (void)performZoom:(id)s {}
- (void)toggleFullScreen:(id)s {}
@end
static NSWindow *win;
static FILE *out;
static unsigned origin[2];
static volatile int state;      // which button, 0 = none
static volatile bool done;
static double t0;

static void record(int kind, double when, const void *pixels) {
    struct { char tag[4]; int kind, state; float when; unsigned w, h; } head = {"PIX", kind, state, (float)when, W, H};
    flockfile(out); fwrite(&head, sizeof head, 1, out); fwrite(pixels, 4, W * H, out); funlockfile(out);
}
static void *watch(void *unused) {
    static uint32_t px[W * H];
    int fails = 0;
    while (!done) {
        if (!state || getenv("PROBE_OFFSCREEN")) { usleep(2000); continue; }
        unsigned r[4] = {origin[0] - MARGIN, origin[1] - MARGIN, W, H};
        size_t n = sizeof px;
        const double at = CACurrentMediaTime() - t0;
        if (sysctlbyname("hw.opd2404_dpu_region", px, &n, r, sizeof r)) { if (!fails++) perror("region"); usleep(20000); continue; }
        record(0, at, px);
    }
    fprintf(stderr, "failed captures %d\n", fails);
    return NULL;
}
static void expected(void) {    // the window server's own picture of this window
    typedef CGImageRef (*Shot)(CGRect, uint32_t, uint32_t, uint32_t);
    Shot shot = (Shot)dlsym(RTLD_DEFAULT, "CGWindowListCreateImage");
    CGImageRef image = shot ? shot(CGRectNull, 8, (uint32_t)win.windowNumber, 1) : NULL;
    fprintf(stderr, "expected: state %d %s\n", state, image ? "ok" : "no image");
    if (!image) return;
    static uint32_t px[W * H]; memset(px, 0, sizeof px);
    CGColorSpaceRef space = CGImageGetColorSpace(image);
    CGContextRef c = CGBitmapContextCreate(px, W, H, 8, W * 4, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    if (!c) fprintf(stderr, "no context\n");
    if (c) { CGContextDrawImage(c, CGRectMake(MARGIN, H - MARGIN - (double)CGImageGetHeight(image), CGImageGetWidth(image), CGImageGetHeight(image)), image);
             CGContextRelease(c); record(1, CACurrentMediaTime() - t0, px); }
    CGImageRelease(image);
}
static bool finger(NSPoint p, bool down) {   // p in window coordinates
    const double scale = win.backingScaleFactor;
    unsigned t[3] = {origin[0] + p.x * scale, origin[1] + (win.frame.size.height - p.y) * scale, down};
    if (!sysctlbyname("hw.opd2404_touch_inject", NULL, NULL, t, sizeof t)) return true;
    perror("touch"); return false;
}
static NSInteger windowAt(NSPoint p) {
    return [NSWindow windowNumberAtPoint:NSMakePoint(win.frame.origin.x + p.x, win.frame.origin.y + p.y) belowWindowWithWindowNumber:0];
}
static void dump(CALayer *l, int depth) {
    NSMutableString *f = [NSMutableString string];
    for (NSString *key in @[@"filters", @"backgroundFilters", @"compositingFilter", @"effect", @"shadowOpacity", @"cornerRadius", @"mask", @"contents", @"backgroundColor", @"groupName", @"captureOnly", @"scale"]) {
        @try { id v = [l valueForKey:key]; if (v && ![v isEqual:@0]) [f appendFormat:@" %@=%@", key, [[v description] stringByReplacingOccurrencesOfString:@"\n" withString:@" "]]; } @catch (id e) {}
    }
    fprintf(stderr, "%*s%s op=%.2f hid=%d frame=%s%s\n", depth * 2, "", object_getClassName(l), l.opacity, l.hidden, NSStringFromRect(l.frame).UTF8String, f.UTF8String);
    for (CALayer *s in l.sublayers) dump(s, depth + 1);
}
static void dumpWindows(void) {
    for (NSWindow *w in NSApp.windows) {
        fprintf(stderr, "window %ld %s visible %d frame %s\n", (long)w.windowNumber, object_getClassName(w), w.visible, NSStringFromRect(w.frame).UTF8String);
        if (w != win && w.visible && [w.contentView.superview ?: w.contentView layer] && w.frame.size.width < 400) dump([w.contentView.superview ?: w.contentView layer], 1);
    }
}
// PROBE_OFFSCREEN=FRAMES: take the layers of the enlarged buttons (a window of this program) and let Core Animation draw them into a texture with
// this program's own Metal device, so that the switches of the Metal driver (NM_*) can be tried through the environment.
static void offscreen(int frames) {
    NSWindow *big = nil;
    for (NSWindow *w in NSApp.windows) if (w.visible && [NSStringFromClass(w.class) containsString:@"StopLight"]) big = w;
    if (!big) { for (NSWindow *w in NSApp.windows) if (w != win && w.visible && w.frame.size.width < 400) big = w; }
    CALayer *layer = big.contentView.layer;
    if (!layer) { fprintf(stderr, "offscreen: no layers\n"); return; }
    id<MTLDevice> device = MTLCreateSystemDefaultDevice(); id<MTLCommandQueue> queue = [device newCommandQueue];
    enum { S = 2 };
    // PROBE_BIG: a target as large as the panel, buttons where they are on the panel. PROBE_PARTIAL: update only the area around them.
    // PROBE_FORMAT: a MTLPixelFormat. PROBE_LIVE: leave the sizes to the animation that is running.
    const bool huge = getenv("PROBE_BIG"), partial = getenv("PROBE_PARTIAL"), live = getenv("PROBE_LIVE");
    const MTLPixelFormat format = getenv("PROBE_FORMAT") ? atoi(getenv("PROBE_FORMAT")) : MTLPixelFormatBGRA8Unorm;
    const int tw = huge ? 3000 : 240 * S, th = huge ? 2120 : 120 * S, w = 240 * S, h = 120 * S, cx = huge ? 726 : w / 2, cy = huge ? 1458 : h / 2;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:tw height:th mipmapped:NO];
    d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; d.storageMode = MTLStorageModePrivate;
    id<MTLTexture> t = [device newTextureWithDescriptor:d];
    id<MTLBuffer> back = [device newBufferWithLength:w * h * 8 options:MTLResourceStorageModeShared];
    CARenderer *renderer = [CARenderer rendererWithMTLTexture:t options:@{kCARendererMetalCommandQueue: queue}];
    [layer removeFromSuperlayer];
    CALayer *root = [CALayer layer]; root.frame = CGRectMake(0, 0, tw, th); root.backgroundColor = CGColorCreateGenericGray(0.2, 1);
    CALayer *scaled = [CALayer layer]; scaled.frame = root.bounds; scaled.sublayerTransform = CATransform3DMakeScale(S, S, 1);
    CALayer *shift = [CALayer layer]; shift.anchorPoint = CGPointZero; shift.bounds = CGRectMake(0, 0, 282, 192); shift.position = CGPointZero;
    [root addSublayer:scaled]; [scaled addSublayer:shift]; [shift addSublayer:layer];
    scaled.anchorPoint = CGPointZero; scaled.position = CGPointZero; scaled.bounds = CGRectMake(0, 0, tw, th);
    // the capsule with the three buttons: the first layer that is much smaller than the window
    CALayer *capsule = layer;
    while (capsule.sublayers.count && capsule.bounds.size.width > 200) capsule = capsule.sublayers.firstObject;
    renderer.layer = root; renderer.bounds = root.bounds; [CATransaction flush];
    const int bytes = format == MTLPixelFormatRGBA16Float || format == MTLPixelFormatBGRA10_XR ? 8 : 4;
    int garbled = 0, kept = 0;
    for (int i = 0; i < frames; ++i) {
        if (!partial) root.backgroundColor = CGColorCreateGenericGray(0.2 + 0.001 * (i & 1), 1); // as in the animation: another size in every frame, centred
        [CATransaction begin]; [CATransaction setDisableActions:YES];
        const double k = live ? S : S * (0.45 + 0.7 * i / MAX(frames - 1, 1));
        scaled.sublayerTransform = CATransform3DMakeScale(k, k, 1);
        const CGPoint mid = [capsule convertPoint:CGPointMake(CGRectGetMidX(capsule.bounds), CGRectGetMidY(capsule.bounds)) toLayer:root];
        shift.position = CGPointMake(shift.position.x + (cx - mid.x) / k, shift.position.y + (cy - mid.y) / k);
        [CATransaction commit]; [CATransaction flush];
        if (i < 2) fprintf(stderr, "offscreen: capsule %s %s centre %.0f,%.0f k %.2f layer %s\n", object_getClassName(capsule), NSStringFromRect(capsule.bounds).UTF8String, mid.x, mid.y, k, NSStringFromRect(layer.frame).UTF8String);
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.004]];
        [renderer beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL]; if (!partial || !i) [renderer addUpdateRect:renderer.bounds]; [renderer render]; [renderer endFrame];
        id<MTLCommandBuffer> c = [queue commandBuffer]; id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
        [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(cx - w / 2, cy - h / 2, 0) sourceSize:MTLSizeMake(w, h, 1) toBuffer:back destinationOffset:0 destinationBytesPerRow:w * bytes destinationBytesPerImage:w * h * bytes];
        [e endEncoding]; [c commit]; [c waitUntilCompleted];
        // coloured pixels in each third of the capsule; a button without its colour has hardly any
        if (format == MTLPixelFormatRGBA16Float) { const __fp16 *f = back.contents; uint32_t *q = back.contents;
            for (int j = 0; j < w * h; ++j) { uint32_t v = 0xff; for (int m = 0; m < 3; ++m) v = v << 8 | (uint32_t)(MIN(MAX(f[j * 4 + m], 0), 1) * 255); q[j] = v; } }
        else if (format != MTLPixelFormatBGRA8Unorm) { uint32_t *q = back.contents;     // BGR10 layouts
            for (int j = 0; j < w * h; ++j) q[j] = (q[j] >> 22 & 255) << 16 | (q[j] >> 12 & 255) << 8 | (q[j] >> 2 & 255); }
        const uint32_t *px = back.contents; int full[3] = {0};
        const double half = 55 * k; const double r = 13 * k;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const double dx = (x - w / 2.0 + half) / (2 * half) * 3; if (dx < 0 || dx >= 3) continue;
            const int R = px[y * w + x] >> 16 & 255, G = px[y * w + x] >> 8 & 255, B = px[y * w + x] & 255;
            full[(int)dx] += MAX(R, MAX(G, B)) - MIN(R, MIN(G, B)) > 90;
        }
        bool bad = false; for (int j = 0; j < 3; ++j) bad |= full[j] < 0.7 * M_PI * r * r;
        garbled += bad;
        if (bad ? ++kept <= 30 : i % (frames / 6 + 1) == 0) { state = bad ? 2 : 0; record(2, k, px); state = 1; }
    }
    fprintf(stderr, "offscreen: %d frames, garbled %d\n", frames, garbled);
}
static NSEvent *mouse(NSEventType type, NSPoint p) {
    return [NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                          windowNumber:win.windowNumber context:nil eventNumber:1 clickCount:1 pressure:type == NSEventTypeLeftMouseDown];
}
int main(int argc, char **argv) {
    @autoreleasepool {
        const int rounds = argc > 2 ? atoi(argv[2]) : 3;
        const bool useMouse = argc > 3 && !strcmp(argv[3], "mouse");
        out = fopen(argc > 1 ? argv[1] : "/tmp/button_probe.bin", "w");
        freopen("/tmp/button_probe.log", "w", stderr); setlinebuf(stderr);
        NSApplication *app = NSApplication.sharedApplication;
        [app setActivationPolicy:NSApplicationActivationPolicyRegular];
        [app finishLaunching];
        win = [[ProbeWindow alloc] initWithContentRect:NSMakeRect(300, 300, 700, 420) styleMask:15 backing:NSBackingStoreBuffered defer:NO];
        // a plain board of our own behind it, so that nothing of other programs gets into the pictures
        NSWindow *board = [[NSWindow alloc] initWithContentRect:NSInsetRect(win.frame, -140, -140) styleMask:0 backing:NSBackingStoreBuffered defer:NO];
        board.backgroundColor = NSColor.darkGrayColor; board.level = NSFloatingWindowLevel; board.releasedWhenClosed = NO; [board orderFront:nil];
        win.title = @"UniXNU button probe"; win.level = NSFloatingWindowLevel; win.releasedWhenClosed = NO;
        [win makeKeyAndOrderFront:nil]; [app activateIgnoringOtherApps:YES];
        void (^spin)(double) = ^(double s) {
            NSDate *until = [NSDate dateWithTimeIntervalSinceNow:s];
            for (NSEvent *e; (e = [app nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES]);) {
                if (e.type == NSEventTypeDirectTouch || (e.type >= NSEventTypeLeftMouseDown && e.type <= NSEventTypeLeftMouseUp)) fprintf(stderr, "%.2f event %lu sub %d at %.0f,%.0f\n", CACurrentMediaTime() - t0, (unsigned long)e.type, e.type == NSEventTypeDirectTouch ? 0 : (int)e.subtype, e.locationInWindow.x, e.locationInWindow.y);
                [app sendEvent:e];
            }
        };
        spin(1.5);
        const double scale = win.backingScaleFactor; const NSRect f = win.frame, s = win.screen.frame;
        origin[0] = f.origin.x * scale; origin[1] = (NSMaxY(s) - NSMaxY(f)) * scale;
        fprintf(stderr, "active %d scale %g at %u,%u\n", app.active, scale, origin[0], origin[1]);
        t0 = CACurrentMediaTime(); expected();
        pthread_t thread; pthread_create(&thread, NULL, watch, NULL);
        for (int round = 0; round < rounds; ++round) for (int kind = 0; kind < 3; ++kind) {
            NSButton *b = [win standardWindowButton:kind]; const NSRect r = [b convertRect:b.bounds toView:nil];
            const NSPoint at = NSMakePoint(NSMidX(r), NSMidY(r));
            state = kind + 1;
            if (useMouse) {
                NSEvent *up = mouse(NSEventTypeLeftMouseUp, NSMakePoint(350, 100));
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 400 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{ [app postEvent:up atStart:NO]; });
                [win sendEvent:mouse(NSEventTypeLeftMouseDown, at)];
                spin(0.35); expected(); spin(0.45);
            } else {
                if (windowAt(at) != win.windowNumber) fprintf(stderr, "window %ld lies above the button\n", (long)windowAt(at));
                // the panel repeats a resting finger at its scan rate
                const int holdOff = getenv("PROBE_AT") ? atoi(getenv("PROBE_AT")) : 25;
                const int hold = getenv("PROBE_OFFSCREEN") ? 60 : 8 + (round * 3 + kind) * 7 % 60;   // let go at other moments each time
                for (int i = 0; i < hold && finger(at, true); ++i) {
                    spin(0.008);
                    if (getenv("PROBE_DUMP") && i == 30) dumpWindows();
                    if (getenv("PROBE_OFFSCREEN") && i == holdOff) { offscreen(atoi(getenv("PROBE_OFFSCREEN"))); finger(at, false); done = true; fflush(out); usleep(600000); fclose(out); fprintf(stderr, "finished\n"); exit(0); }
                }
                finger(at, false); spin(0.05); finger(at, false); spin(0.35);
            }
            state = 0; spin(0.1);
        }
        expected(); done = true; spin(0.3); fclose(out); [win orderOut:nil]; [board orderOut:nil]; spin(0.1);
        fprintf(stderr, "finished\n");
    }
    return 0;
}
