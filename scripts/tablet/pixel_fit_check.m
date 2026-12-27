// SPDX-License-Identifier: BSD-2-Clause-Patent
// pixel_fit_check [FILE...]: whether the pixel buffers of a decoder session can be the video decoder's own buffers. When they cannot, the kernel
// copies every picture with the processor (VtHost.cpp, surfaceFits and copyFrame). Without FILE: CoreVideo's buffers for the request of the
// kernel (pixelBufferAttributes), as it was ("before") and with IOSurfaceAllocSize ("after"), merged with what programs ask for. With FILE: the
// buffers VideoToolbox really used for the movie.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#import <IOSurface/IOSurface.h>
static size_t up(size_t v, size_t a) { return (v + a - 1) / a * a; }
static bool fits(CVPixelBufferRef b, size_t width, size_t height, bool ten, char *why, size_t n) {
    IOSurfaceRef s = CVPixelBufferGetIOSurface(b); if (!s) { snprintf(why, n, "no surface"); return false; }
    const size_t stride = ten ? up(width * 2, 256) : up(width, 128), rows = up(height, 32), length = up(stride * rows * 3 / 2, 4096);
    IOSurfaceLock(s, 1, 0); const uintptr_t base = (uintptr_t)IOSurfaceGetBaseAddress(s), y = (uintptr_t)IOSurfaceGetBaseAddressOfPlane(s, 0), c = (uintptr_t)IOSurfaceGetBaseAddressOfPlane(s, 1); IOSurfaceUnlock(s, 1, 0);
    const size_t r0 = IOSurfaceGetBytesPerRowOfPlane(s, 0), r1 = IOSurfaceGetBytesPerRowOfPlane(s, 1), size = IOSurfaceGetAllocSize(s);
    const size_t before = y - base;
    snprintf(why, n, "rows %zu/%zu want %zu, chroma +%zu want +%zu, first plane +%zu, memory %zu want %zu", r0, r1, stride, (size_t)(c - y), stride * rows, before, size, before + length);
    return r0 == stride && r1 == stride && c - y == stride * rows && before + length <= size && !(y & 4095);
}
static NSDictionary *request(size_t w, size_t h, bool ten, bool after) {
    const size_t extend = up(h, 32) - h; NSMutableDictionary *d = [@{@"Width": @(w), @"Height": @(h), @"PixelFormatType": @[@(ten ? 'x420' : '420v')], @"BytesPerRowAlignment": @(ten ? 256 : 128), @"PlaneAlignment": @4096, @"IOSurfaceProperties": @{}} mutableCopy];
    if (extend) d[@"ExtendedPixelsBottom"] = @(extend);
    if (after) d[@"IOSurfaceProperties"] = @{@"IOSurfaceAllocSize": @(up((ten ? up(w * 2, 256) : up(w, 128)) * up(h, 32) * 3 / 2, 4096) + 4096)};
    return d;
}
static bool try(size_t w, size_t h, bool ten, bool after, NSDictionary *client, char *why, size_t n) {
    CFDictionaryRef merged = 0; NSArray *all = client ? @[request(w, h, ten, after), client] : @[request(w, h, ten, after)];
    if (CVPixelBufferCreateResolvedAttributesDictionary(0, (__bridge CFArrayRef)all, &merged)) { snprintf(why, n, "attributes do not merge"); return false; }
    CVPixelBufferPoolRef pool = 0; CVPixelBufferRef b = 0; bool ok = false;
    if (!CVPixelBufferPoolCreate(0, 0, merged, &pool) && !CVPixelBufferPoolCreatePixelBuffer(0, pool, &b)) ok = fits(b, w, h, ten, why, n); else snprintf(why, n, "no buffer");
    if (b) CFRelease(b); if (pool) CFRelease(pool); CFRelease(merged); return ok;
}
static CVPixelBufferRef last;
static void picture(void *c, void *ref, OSStatus status, VTDecodeInfoFlags f, CVImageBufferRef image, CMTime t, CMTime d) { @synchronized (@"last") { if (!status && image) { if (last) CFRelease(last); last = (CVPixelBufferRef)CFRetain(image); } } }
static void movie(const char *path) {
    AVURLAsset *asset = [AVURLAsset assetWithURL:[NSURL fileURLWithPath:@(path)]]; AVAssetTrack *track = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject; if (!track) { printf("%s: no video\n", path); return; }
    AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:0]; AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil]; [reader addOutput:output]; [reader startReading];
    VTDecompressionSessionRef session = 0; CMFormatDescriptionRef format = (__bridge CMFormatDescriptionRef)track.formatDescriptions[0]; const CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(format);
    const bool ten = [(__bridge NSNumber *)CMFormatDescriptionGetExtension(format, CFSTR("BitsPerComponent")) intValue] == 10 || strstr(path, "-10");
    if (CMFormatDescriptionGetMediaSubType(format) == 'vp09') VTRegisterSupplementalVideoDecoderIfAvailable('vp09');
    VTDecompressionOutputCallbackRecord back = {picture, 0};
    OSStatus r = VTDecompressionSessionCreate(0, format, 0, (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPixelFormatTypeKey: @(ten ? 'x420' : '420v'), (id)kCVPixelBufferIOSurfacePropertiesKey: @{}, (id)kCVPixelBufferMetalCompatibilityKey: @YES}, &back, &session);
    if (r) { printf("%s: no session, error %d\n", path, (int)r); return; }
    unsigned given = 0;
    for (CMSampleBufferRef s; given < 120 && (s = [output copyNextSampleBuffer]);) { if (CMSampleBufferGetNumSamples(s)) { VTDecompressionSessionDecodeFrame(session, s, kVTDecodeFrame_EnableAsynchronousDecompression, 0, 0); ++given; } CFRelease(s); }
    VTDecompressionSessionWaitForAsynchronousFrames(session);
    CFTypeRef hw = 0; VTSessionCopyProperty(session, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder, 0, &hw);
    char why[256] = "no picture"; const bool ok = last && fits(last, size.width, size.height, ten, why, sizeof why);
    printf("%s: %dx%d %s-bit, hardware %s, %u given: %s (%s)\n", strrchr(path, '/') ? strrchr(path, '/') + 1 : path, size.width, size.height, ten ? "10" : "8", hw == kCFBooleanTrue ? "yes" : "no", given, ok ? "direct" : "COPIED", why);
    if (last) CFRelease(last); last = 0; VTDecompressionSessionInvalidate(session);
}
int main(int argc, char **argv) { @autoreleasepool {
    if (argc > 1) { for (int i = 1; i < argc; ++i) @autoreleasepool { movie(argv[i]); } return 0; }
    const size_t sizes[][2] = {{256, 144}, {426, 240}, {640, 360}, {854, 480}, {852, 480}, {848, 480}, {640, 480}, {720, 480}, {720, 576}, {960, 540}, {1024, 576}, {1280, 720}, {1280, 534}, {1440, 1080}, {1920, 800}, {1920, 1080}, {1080, 1920}, {720, 1280}, {2560, 1440}, {3840, 1600}, {3840, 2160}};
    NSDictionary *clients[] = {nil, @{(id)kCVPixelBufferIOSurfacePropertiesKey: @{}}, @{(id)kCVPixelBufferIOSurfacePropertiesKey: @{}, (id)kCVPixelBufferMetalCompatibilityKey: @YES}};
    char why[256];
    for (int ten = 0; ten < 2; ++ten) for (size_t i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        printf("%4zux%-4zu %2d-bit:", sizes[i][0], sizes[i][1], ten ? 10 : 8);
        for (int after = 0; after < 2; ++after) { printf(after ? "  after" : " before"); for (int c = 0; c < 3; ++c) printf(" %s", try(sizes[i][0], sizes[i][1], ten, after, clients[c], why, sizeof why) ? "fits" : "COPY"); }
        try(sizes[i][0], sizes[i][1], ten, false, clients[2], why, sizeof why); printf("  [%s]\n", why);
    }
    for (int ten = 0; ten < 2; ++ten) for (int after = 0; after < 2; ++after) { unsigned all = 0, good = 0; for (size_t w = 96; w <= 1920; w += 2) for (int shape = 0; shape < 2; ++shape) @autoreleasepool { const size_t t = shape ? w * 3 / 4 : w * 9 / 16, h = up(t < 96 ? 96 : t, 2); ++all; good += try(w, h, ten, after, clients[2], why, sizeof why); } printf("even widths 96 to 1920, 16:9 and 4:3, %d-bit, %s: %u of %u fit\n", ten ? 10 : 8, after ? "after" : "before", good, all); }
    return 0;
} }
