// window_check.js OUT_DIR ROUNDS: opens one window of its own with fixed content, zooms, minimizes and restores it, and saves pictures of
// this window only. Every picture of the same state must be equal; differences are garbled pixels. Reads nothing of other programs.
// Run on the tablet: osascript -l JavaScript window_check.js /tmp/wc 6
ObjC.import('Cocoa'); ObjC.import('CoreGraphics'); ObjC.import('ImageIO');
ObjC.bindFunction('CGWindowListCreateImage', ['@', ['{CGRect={CGPoint=dd}{CGSize=dd}}', 'unsigned int', 'unsigned int', 'unsigned int']]);
function run(argv) {
    const out = argv[0], rounds = Number(argv[1] || 4), log = [];
    const app = $.NSApplication.sharedApplication;
    app.setActivationPolicy(0);
    const spin = s => $.NSRunLoop.currentRunLoop.runUntilDate($.NSDate.dateWithTimeIntervalSinceNow(s));
    const w = $.NSWindow.alloc.initWithContentRectStyleMaskBackingDefer($.NSMakeRect(180, 160, 900, 620), 15, 2, false);
    w.title = 'UniXNU display check'; w.releasedWhenClosed = false;
    const v = w.contentView; v.wantsLayer = true;
    for (let y = 0; y < 14; ++y) for (let x = 0; x < 5; ++x) {
        const t = $.NSTextField.labelWithString(`row ${y} column ${x} 0123456789`);
        t.frame = $.NSMakeRect(10 + x * 176, 10 + y * 42, 172, 20); t.autoresizingMask = 0;
        t.drawsBackground = (x + y) % 2 === 1; t.backgroundColor = $.NSColor.colorWithSRGBRedGreenBlueAlpha(x / 5, y / 14, 0.5, 1);
        v.addSubview(t);
    }
    w.makeKeyAndOrderFront(null); app.activateIgnoringOtherApps(true); spin(1.5);
    let n = 0;
    const shot = name => {
        const image = $.CGWindowListCreateImage($.CGRectNull, 8, w.windowNumber, 1);
        if (!image || image.isNil && image.isNil()) { log.push(name + ' no image'); return; }
        const rep = $.NSBitmapImageRep.alloc.initWithCGImage(image);
        rep.representationUsingTypeProperties(4, $()).writeToFileAtomically(`${out}/${String(n++).padStart(3, '0')}-${name}.png`, true);
    };
    shot('small'); 
    for (let r = 0; r < rounds; ++r) {
        w.zoom(null); spin(0.15); shot('move'); spin(1.0); shot('big');
        w.zoom(null); spin(1.0); shot('small');
        w.miniaturize(null); spin(1.0); w.deminiaturize(null); spin(1.2); shot('small');
    }
    log.push(`pictures ${n} active ${app.isActive} scale ${w.backingScaleFactor}`);
    w.close(); spin(0.2);
    return log.join('\n');
}
