// group_check [GROUPS]: draws paths in translucent groups with CoreGraphics' accelerated IOSurface canvas, as WebKit draws icons with an opacity,
// and counts the groups that are missing. GROUP_CHECK_FLUSH=1: flush after each group. GROUP_CHECK_KIND=rect|path|clip. GROUP_CHECK_PNG=FILE.
#import <Cocoa/Cocoa.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#include <dlfcn.h>
int main(int argc, char **argv) {
    @autoreleasepool {
        const int groups = argc > 1 ? atoi(argv[1]) : 15, W = 1676, H = 200; const char *kind = getenv("GROUP_CHECK_KIND") ?: "path";
        NSDictionary *d = @{(id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfaceBytesPerRow: @(IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, W * 4)),
            (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA')};
        IOSurfaceRef s = IOSurfaceCreate((__bridge CFDictionaryRef)d); CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef (*make)(IOSurfaceRef, size_t, size_t, size_t, size_t, CGColorSpaceRef, uint32_t) = dlsym(RTLD_DEFAULT, "CGIOSurfaceContextCreate");
        CGContextRef c = make(s, W, H, 8, 32, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
        if (!c) { puts("no context"); return 2; }
        CGContextSetRGBFillColor(c, 1, 1, 1, 1); CGContextFillRect(c, CGRectMake(0, 0, W, H));
        for (int i = 0; i < groups; ++i) {
            const CGRect r = CGRectMake(10 + (i % 25) * 64, 20 + i / 25 * 60, 44, 44);
            CGContextSaveGState(c); CGContextClipToRect(c, r); CGContextSetAlpha(c, .9); 
            if (!getenv("GROUP_CHECK_NOGROUP")) CGContextBeginTransparencyLayer(c, NULL);
            if (!strcmp(kind, "clip")) CGContextClipToRect(c, CGRectInset(r, 1, 1));
            CGContextSetRGBFillColor(c, .75, 0, 0, 1); CGContextBeginPath(c);
            if (!strcmp(kind, "rect")) CGContextFillRect(c, CGRectInset(r, 4, 4));
            else { CGContextAddEllipseInRect(c, CGRectInset(r, 4, 4)); CGContextAddEllipseInRect(c, CGRectInset(r, 18, 18)); CGContextEOFillPath(c); }
            if (!getenv("GROUP_CHECK_NOGROUP")) CGContextEndTransparencyLayer(c);
            CGContextRestoreGState(c); if (getenv("GROUP_CHECK_FLUSH")) CGContextFlush(c);
        }
        CGContextFlush(c);
        if (getenv("GROUP_CHECK_VERBOSE")) {
            const uint8_t *z; IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL); z = IOSurfaceGetBaseAddress(s); printf("lock: background %d,%d,%d,%d\n", z[0], z[1], z[2], z[3]); IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL);
            CGImageRef (*image)(CGContextRef) = dlsym(RTLD_DEFAULT, "CGIOSurfaceContextCreateImage"); CGImageRef m = image ? image(c) : NULL;
            uint32_t *px = calloc(W * H, 4); CGContextRef b2 = CGBitmapContextCreate(px, W, H, 8, W * 4, cs, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
            if (m) CGContextDrawImage(b2, CGRectMake(0, 0, W, H), m); printf("image %p: background %08x type %d\n", m, px[0], ((int (*)(CGContextRef))dlsym(RTLD_DEFAULT, "CGContextGetType"))(c));
            usleep(500000); IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL); z = IOSurfaceGetBaseAddress(s); printf("after 0.5 s: background %d,%d,%d,%d seed %u\n", z[0], z[1], z[2], z[3], IOSurfaceGetSeed(s)); IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL);
            id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); printf("device %s\n", dev.name.UTF8String);
        }
        IOSurfaceLock(s, kIOSurfaceLockReadOnly, NULL);
        const uint8_t *p = IOSurfaceGetBaseAddress(s); const size_t b = IOSurfaceGetBytesPerRow(s); int missing = 0; NSMutableString *which = [NSMutableString string];
        for (int i = 0; i < groups; ++i) {      // a point in the ring
            const int x = 10 + (i % 25) * 64 + 10, y = H - 1 - (20 + i / 25 * 60 + 22); const uint8_t *q = p + y * b + x * 4;
            const bool ok = q[2] > 150 && q[1] < 80; if (!ok) { ++missing; [which appendFormat:@" %d(%d,%d,%d)", i, q[2], q[1], q[0]]; }
        }
        if (getenv("GROUP_CHECK_PNG")) { unsigned char *pl[1] = {(unsigned char *)p}; NSBitmapImageRep *r = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:pl pixelsWide:W pixelsHigh:H bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
            colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:NSBitmapFormatAlphaFirst | NSBitmapFormatThirtyTwoBitLittleEndian bytesPerRow:b bitsPerPixel:32]; [[r representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(getenv("GROUP_CHECK_PNG")) atomically:YES]; }
        IOSurfaceUnlock(s, kIOSurfaceLockReadOnly, NULL);
        printf("%s: %d groups, missing %d%.200s\n", kind, groups, missing, which.UTF8String);
    }
}
