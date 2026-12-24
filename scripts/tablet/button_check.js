// button_check.js OUT_DIR: opens one window of its own, holds each of its three window buttons down and lets go outside the button (so
// nothing happens), and saves pictures of this window only, frame by frame (crop them to the top left corner). Reads nothing of other programs.
// Run on the tablet: osascript -l JavaScript button_check.js /tmp/bc
ObjC.import('Cocoa'); ObjC.import('CoreGraphics');
ObjC.bindFunction('CGWindowListCreateImage', ['@', ['{CGRect={CGPoint=dd}{CGSize=dd}}', 'unsigned int', 'unsigned int', 'unsigned int']]);
const S = {images: [], ticks: 0, name: '', up: null, w: null, down: 14};
function grab(tag) { const i = $.CGWindowListCreateImage($.CGRectNull, 8, S.w.windowNumber, 1); if (i) S.images.push([`${S.name}-${tag}`, i]); }
ObjC.registerSubclass({name: 'UXTick', methods: {'tick:': {types: ['void', ['id']], implementation: function () {
    ++S.ticks; grab(String(S.ticks).padStart(2, '0'));
    if (S.ticks === S.down) $.NSApplication.sharedApplication.postEventAtStart(S.up, false);
}}}});
function run(argv) {
    const out = argv[0], app = $.NSApplication.sharedApplication; app.setActivationPolicy(0);
    const spin = s => $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(s));
    const w = $.NSWindow.alloc.initWithContentRectStyleMaskBackingDefer($.NSMakeRect(180, 160, 900, 620), 15, 2, false);
    w.title = 'UniXNU button check'; w.releasedWhenClosed = false; S.w = w;
    w.makeKeyAndOrderFront(null); app.activateIgnoringOtherApps(true); spin(1.5);
    const tick = $.UXTick.alloc.init;
    S.name = 'rest'; for (let i = 0; i < 4; ++i) { grab('0' + i); spin(0.05); }
    console.log('rest ' + S.images.length);
    [['close', 0], ['mini', 1], ['zoom', 2]].forEach(([name, kind]) => {
        const b = w.standardWindowButton(kind), g = b.frame, p = b.superview.frame;
        const at = $.NSMakePoint(p.origin.x + g.origin.x + g.size.width / 2, w.frame.size.height - p.size.height + g.origin.y + g.size.height / 2), away = $.NSMakePoint(400, 200);
         const ev = (type, p) => $.NSEvent.mouseEventWithTypeLocationModifierFlagsTimestampWindowNumberContextEventNumberClickCountPressure(
            type, p, 0, $.NSProcessInfo.processInfo.systemUptime, w.windowNumber, $(), 1, 1, type === 1 ? 1 : 0);
        console.log(`event ${name} at ${at.x} ${at.y}`); S.name = name; S.ticks = 0; S.up = ev(2, away);
        const t = $.NSTimer.timerWithTimeIntervalTargetSelectorUserInfoRepeats(0.03, tick, 'tick:', $(), true);
        $.NSRunLoop.currentRunLoop.addTimerForMode(t, 'kCFRunLoopCommonModes');
        $.NSRunLoop.currentRunLoop.addTimerForMode(t, 'NSEventTrackingRunLoopMode');
        console.log('press'); w.sendEvent(ev(1, at)); console.log('released ' + S.ticks); spin(0.6); t.invalidate; spin(0.2);
    });
    S.images.forEach(([n, i], k) => $.NSBitmapImageRep.alloc.initWithCGImage(i).representationUsingTypeProperties(4, $())
        .writeToFileAtomically(`${out}/${String(k).padStart(3, '0')}-${n}.png`, true));
    return `pictures ${S.images.length} active ${app.isActive}`;
}
