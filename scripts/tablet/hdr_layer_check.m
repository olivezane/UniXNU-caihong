// SPDX-License-Identifier: BSD-2-Clause-Patent
// hdr_layer_check: draws one picture with six colours as a plain layer and as a movie layer, the kind Firefox and players use, and compares the
// colours. HDR movies go through HDRProcessing, whose tone mapping is a little brighter: 25 of 255 are allowed. HEAP_CHECK_DRIVER=BUNDLE: another driver.
#import <Cocoa/Cocoa.h>
#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
@interface NSObject (Port)
- (id)initWithAcceleratorPort:(io_service_t)port;
@end
enum { Sdr, Pq, Hlg, Colours = 6 };
static const int colour[Colours][3] = {{500, 512, 512}, {420, 440, 640}, {420, 440, 400}, {330, 660, 480}, {600, 470, 530}, {200, 512, 512}};   // Y, Cb, Cr of 10 bit
static id<MTLDevice> device(void) {
    const char *path = getenv("HEAP_CHECK_DRIVER"); if (!path) return MTLCreateSystemDefaultDevice();
    NSBundle *b = [NSBundle bundleWithPath:@(path)]; NSError *e = nil; if (![b loadAndReturnError:&e]) { printf("driver: %s\n", e.description.UTF8String); exit(2); }
    io_iterator_t it = 0; IOServiceGetMatchingServices(0, IOServiceMatching("IOAccelerator"), &it);
    for (io_service_t s; (s = IOIteratorNext(it));) { id<MTLDevice> d = [[b.principalClass alloc] initWithAcceleratorPort:s]; if (d) return d; }
    puts("driver: no device"); exit(2);
}
static CVPixelBufferRef picture(BOOL ten, int kind, size_t w, size_t h) {
    CVPixelBufferRef b = 0;
    CVPixelBufferCreate(0, w, h, ten ? kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
        (__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey: @{}, (id)kCVPixelBufferMetalCompatibilityKey: @YES}, &b);
    CVPixelBufferLockBaseAddress(b, 0);
    for (int p = 0; p < 2; ++p) {
        uint8_t *a = CVPixelBufferGetBaseAddressOfPlane(b, p); size_t row = CVPixelBufferGetBytesPerRowOfPlane(b, p), rows = CVPixelBufferGetHeightOfPlane(b, p);
        for (size_t y = 0; y < rows; ++y) { const int *c = colour[y * Colours / rows];
            for (size_t x = 0; x < w; ++x) { int v = p ? c[1 + (x & 1)] : c[0]; if (ten) ((uint16_t *)(a + y * row))[x] = v << 6; else a[y * row + x] = v >> 2; } }
    }
    CVPixelBufferUnlockBaseAddress(b, 0);
    CVBufferSetAttachment(b, kCVImageBufferColorPrimariesKey, kind ? kCVImageBufferColorPrimaries_ITU_R_2020 : kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(b, kCVImageBufferYCbCrMatrixKey, kind ? kCVImageBufferYCbCrMatrix_ITU_R_2020 : kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(b, kCVImageBufferTransferFunctionKey, kind == Pq ? kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ : kind == Hlg ? kCVImageBufferTransferFunction_ITU_R_2100_HLG
        : kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
    return b;
}
static int check(id<MTLDevice> dev, int kind, BOOL ten, size_t w, size_t h) { @autoreleasepool {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:400 height:200 mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [dev newTextureWithDescriptor:td]; id<MTLCommandQueue> q = [dev newCommandQueue];
    CARenderer *r = [CARenderer rendererWithMTLTexture:t options:@{kCARendererColorSpace: (__bridge id)CGColorSpaceCreateWithName(kCGColorSpaceSRGB), kCARendererMetalCommandQueue: q}];
    CALayer *root = [CALayer layer], *plain = [CALayer layer]; root.anchorPoint = CGPointZero; root.bounds = CGRectMake(0, 0, 400, 200);
    CVPixelBufferRef b = picture(ten, kind, w, h); plain.frame = CGRectMake(10, 10, 180, 180); plain.contents = (__bridge id)CVPixelBufferGetIOSurface(b); [root addSublayer:plain];
    AVSampleBufferDisplayLayer *movie = [AVSampleBufferDisplayLayer layer]; movie.frame = CGRectMake(210, 10, 180, 180); movie.videoGravity = AVLayerVideoGravityResize; [root addSublayer:movie];
    r.layer = root; r.bounds = root.bounds; [CATransaction flush];
    CMVideoFormatDescriptionRef d = 0; CMVideoFormatDescriptionCreateForImageBuffer(0, b, &d); CMSampleTimingInfo when = {kCMTimeInvalid, kCMTimeZero, kCMTimeInvalid}; CMSampleBufferRef s = 0;
    CMSampleBufferCreateReadyWithImageBuffer(0, b, d, &when, &s);
    CFDictionarySetValue((CFMutableDictionaryRef)CFArrayGetValueAtIndex(CMSampleBufferGetSampleAttachmentsArray(s, YES), 0), kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
    [movie enqueueSampleBuffer:s]; double last = 0;
    for (int i = 0; i < 16; ++i) {
        [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:.03]]; [CATransaction flush]; double from = CACurrentMediaTime();
        [r beginFrameAtTime:from timeStamp:0]; [r addUpdateRect:r.bounds]; [r render]; [r endFrame];
        id<MTLCommandBuffer> c = [q commandBuffer]; [c commit]; [c waitUntilCompleted]; last = (CACurrentMediaTime() - from) * 1000;
    }
    static uint8_t px[200 * 400 * 4]; [t getBytes:px bytesPerRow:1600 fromRegion:MTLRegionMake2D(0, 0, 400, 200) mipmapLevel:0];
    int worst = 0; char text[2][200] = {"", ""};
    for (int k = 0; k < Colours; ++k) { const uint8_t *a = px + ((25 + 30 * k) * 400 + 100) * 4, *m = a + 200 * 4;
        for (int c = 0; c < 3; ++c) worst = MAX(worst, abs(a[c] - m[c]));
        snprintf(text[0] + strlen(text[0]), 20, " %d,%d,%d", a[2], a[1], a[0]); snprintf(text[1] + strlen(text[1]), 20, " %d,%d,%d", m[2], m[1], m[0]); }
    printf("%s %s %zux%zu %2d bit: difference %3d, one frame %.1f ms\n", worst > 25 ? "WRONG" : "good ", (const char *[]){"SDR", "PQ ", "HLG"}[kind], w, h, ten ? 10 : 8, worst, last);
    if (worst > 25) printf("    plain%s\n    movie%s\n", text[0], text[1]);
    return worst > 25;
} }
int main(void) { @autoreleasepool { [NSApplication sharedApplication]; id<MTLDevice> dev = device(); int bad = 0;
    for (int kind = Sdr; kind <= Hlg; ++kind) for (int ten = 0; ten < 2; ++ten) bad += check(dev, kind, ten, 1280, 720);
    return (bad + check(dev, Sdr, YES, 3840, 2160) + check(dev, Pq, YES, 3840, 2160)) != 0; } }
