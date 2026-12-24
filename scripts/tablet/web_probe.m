// web_probe URL|HTML_FILE OUT_PREFIX [SECONDS] [JS_FILE]: opens a page in a window of its own, runs the script of JS_FILE after SECONDS, and saves its result
// (OUT_PREFIX.json), what WebKit draws (OUT_PREFIX-web.png) and what WindowServer shows of this window (OUT_PREFIX-screen.png).
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#include <dlfcn.h>
static void save(CGImageRef i, NSString *path) {
    if (!i) { fprintf(stderr, "no picture for %s\n", path.UTF8String); return; }
    [[[[NSBitmapImageRep alloc] initWithCGImage:i] representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
}
int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc < 3) return 2;
        NSString *prefix = @(argv[2]); const double wait = argc > 3 ? atof(argv[3]) : 15;
        NSString *script = argc > 4 ? [NSString stringWithContentsOfFile:@(argv[4]) encoding:NSUTF8StringEncoding error:nil] : @"return document.title";
        [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 60, 1300, 860) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        w.title = @"Web probe"; WKWebViewConfiguration *c = [WKWebViewConfiguration new]; c.websiteDataStore = [WKWebsiteDataStore nonPersistentDataStore];
        c.mediaTypesRequiringUserActionForPlayback = WKAudiovisualMediaTypeNone; c.applicationNameForUserAgent = @"Version/27.0 Safari/605.1.15";
        [c.userContentController addUserScript:[[WKUserScript alloc] initWithSource:@"window.__e=[];addEventListener('error',e=>__e.push((e.target&&(e.target.src||e.target.href))||e.message),true);"
            "addEventListener('unhandledrejection',e=>__e.push('promise '+e.reason));HTMLMediaElement.prototype.__p=HTMLMediaElement.prototype.play;"
            "HTMLMediaElement.prototype.play=function(){this.muted=true;return this.__p()}" injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:NO]];
        WKWebView *v = [[WKWebView alloc] initWithFrame:w.contentView.bounds configuration:c]; w.contentView = v; [w makeKeyAndOrderFront:nil]; [NSApp activateIgnoringOtherApps:YES];
        if (argv[1][0] == '/') [v loadHTMLString:[NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil] baseURL:nil];   // a page of our own
        else [v loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@(argv[1])]]];
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(wait * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            [v callAsyncJavaScript:script arguments:nil inFrame:nil inContentWorld:WKContentWorld.pageWorld completionHandler:^(id r, NSError *e) {
                [[r isKindOfClass:NSString.class] ? r : [NSString stringWithFormat:@"%@ %@", r, e] writeToFile:[prefix stringByAppendingString:@".json"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
                // WebKit's own test interface: the CALayer tree behind the page
                NSMutableString *tree = [NSMutableString string]; void (^__block walk)(CALayer *, int) = nil;
                walk = ^(CALayer *l, int depth) {
                    CGRect f = [l convertRect:l.bounds toLayer:v.layer]; id k = l.contents;
                    [tree appendFormat:@"%*s%@ %@ [%.1f %.1f %.1f %.1f]%s op %.2f z %.0f%s%s%s contents %@ fmt %@\n", depth, "", l.class, l.name, f.origin.x, f.origin.y, f.size.width, f.size.height, l.hidden ? " HIDDEN" : "",
                        l.opacity, l.zPosition, l.opaque ? " opaque" : "", l.mask ? " mask" : "", l.masksToBounds ? " clip" : "", k ? [[k description] substringToIndex:MIN([[k description] length], 240)] : nil, l.contentsFormat];
                    for (CALayer *q in l.sublayers) walk(q, depth + 1);
                };
                walk(v.layer, 0); [tree writeToFile:[prefix stringByAppendingString:@"-tree.png"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
                CGImageRef (*shot)(CGRect, uint32_t, uint32_t, uint32_t) = dlsym(RTLD_DEFAULT, "CGWindowListCreateImage");
                if (shot) save(shot(CGRectNull, 8 /* this window */, (uint32_t)w.windowNumber, 1), [prefix stringByAppendingString:@"-screen.png"]);
                [v takeSnapshotWithConfiguration:nil completionHandler:^(NSImage *i, NSError *e2) {
                    save([i CGImageForProposedRect:nil context:nil hints:nil], [prefix stringByAppendingString:@"-web.png"]); exit(0); }];
            }];
        });
        [NSApp run];
    }
}
