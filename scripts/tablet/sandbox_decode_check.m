// SPDX-License-Identifier: BSD-2-Clause-Patent
// sandbox_decode_check FILE [open|sandbox] [software]: decodes the first 120 frames of FILE the way a program with or without a sandbox does, and
// prints which kind of decoder took it, the speed, a checksum of all pictures and how many of them the kernel's decoder made.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <sys/sysctl.h>
#include <stdatomic.h>
extern int sandbox_init(const char *profile, uint64_t flags, char **error);
static uint64_t sum[4096]; static atomic_int done, bad; static OSType kind;
static void picture(void *c, void *ref, OSStatus status, VTDecodeInfoFlags f, CVImageBufferRef image, CMTime t, CMTime d) {
    long i = (long)ref; if (status || !image) { bad++; if (bad < 3) printf("  frame %ld: error %d flags %x\n", i, (int)status, (unsigned)f); return; }
    kind = CVPixelBufferGetPixelFormatType(image); CVPixelBufferLockBaseAddress(image, 1); uint64_t h = 14695981039346656037ull;
    for (int p = 0; p < 2; ++p) { const uint8_t *b = CVPixelBufferGetBaseAddressOfPlane(image, p); size_t s = CVPixelBufferGetBytesPerRowOfPlane(image, p), w = CVPixelBufferGetWidth(image);
        for (size_t y = 0; y < CVPixelBufferGetHeightOfPlane(image, p); ++y) for (size_t x = 0; x + 8 <= w; x += 8) { uint64_t v; memcpy(&v, b + y * s + x, 8); h = (h ^ v) * 1099511628211ull; } }
    CVPixelBufferUnlockBaseAddress(image, 1); sum[i] = h; done++;
}
static unsigned long pictures(void) { char s[2048]; size_t n = sizeof s; if (sysctlbyname("hw.opd2404_iris33_status", s, &n, 0, 0)) return 0; char *p = strstr(s, "vtpv: stage="); p = p ? strstr(p, " out=") : 0; return p ? strtoul(p + 5, 0, 10) : 0; }
int main(int argc, char **argv) { @autoreleasepool {
    const char *mode = argc > 2 ? argv[2] : "open", *which = argc > 3 ? argv[3] : "";
    AVURLAsset *asset = [AVURLAsset assetWithURL:[NSURL fileURLWithPath:@(argv[1])]];
    AVAssetTrack *track = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject; if (!track) { puts("no video"); return 1; }
    AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:0];
    AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil]; [reader addOutput:output]; [reader startReading];
    NSMutableArray *samples = [NSMutableArray new];
    for (CMSampleBufferRef s; samples.count < 120 && (s = [output copyNextSampleBuffer]);) { if (CMSampleBufferGetNumSamples(s)) [samples addObject:(__bridge id)s]; CFRelease(s); }
    unsigned long before = pictures();
    if (!strcmp(mode, "sandbox")) { char *e = 0; if (sandbox_init("(version 1)(allow default)(deny iokit-open* (iokit-user-client-class \"AppleVideoToolboxParavirtualizationUserClient\"))", 0, &e)) { printf("sandbox: %s\n", e); return 1; } }
    CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)samples[0]); OSType codec = CMFormatDescriptionGetMediaSubType(format);
    if (codec == 'vp09') VTRegisterSupplementalVideoDecoderIfAvailable(codec);
    NSMutableDictionary *want = [NSMutableDictionary new];
    if (!strcmp(which, "software")) want[@"EnableHardwareAcceleratedVideoDecoder"] = @NO;
    VTDecompressionOutputCallbackRecord back = {picture, 0}; VTDecompressionSessionRef session = 0;
    OSStatus r = VTDecompressionSessionCreate(0, format, (__bridge CFDictionaryRef)want, (__bridge CFDictionaryRef)@{(id)kCVPixelBufferPixelFormatTypeKey: @((int)kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), (id)kCVPixelBufferIOSurfacePropertiesKey: @{}}, &back, &session);
    printf("%.4s %s %s: listed as hardware %d, ", (char[]){codec >> 24, codec >> 16, codec >> 8, codec}, mode, *which ? which : "default", VTIsHardwareDecodeSupported(codec));
    if (r) { printf("no session, error %d\n", (int)r); return 1; }
    CFTypeRef hw = 0; VTSessionCopyProperty(session, kVTDecompressionPropertyKey_UsingHardwareAcceleratedVideoDecoder, 0, &hw);
    NSDate *start = [NSDate date];
    for (NSUInteger i = 0; i < samples.count; ++i) { OSStatus e = VTDecompressionSessionDecodeFrame(session, (__bridge CMSampleBufferRef)samples[i], kVTDecodeFrame_EnableAsynchronousDecompression, (void *)i, 0); if (e && i < 2) printf("decode %d ", (int)e); }
    VTDecompressionSessionWaitForAsynchronousFrames(session); double t = -start.timeIntervalSinceNow;
    uint64_t all = 0; for (NSUInteger i = 0; i < samples.count; ++i) all = all * 31 + sum[i];
    printf("uses hardware %s, %d of %lu pictures, %d bad, %.0f per second, checksum %016llx, %lu new pictures counted by the kernel\n", hw == kCFBooleanTrue ? "yes" : "no", (int)done, samples.count, (int)bad, done / t, all, pictures() - before);
    VTDecompressionSessionInvalidate(session); return bad || done != samples.count;
} }
