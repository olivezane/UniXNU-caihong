// SPDX-License-Identifier: BSD-2-Clause-Patent
// step_decode_check FILE [FIRST] [nowait|wait] [async] [pause] [metal|bgra|none]: decodes FILE as FFmpeg's players do: every frame synchronously, then
// VTDecompressionSessionWaitForAsynchronousFrames. FIRST: the frame a new session starts at (not a sync sample: as after a restart).
// "pause": 2.5 s without a frame before frames 10 and 40. Prints the pictures that came and the slowest call. Stops at the first call over 3 s. "FILE 0 wait" and "FILE 5" show the faults, "FILE 0 nowait" none.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
static int good, dropped, bad;
static void picture(void *c, void *ref, OSStatus status, VTDecodeInfoFlags f, CVImageBufferRef image, CMTime t, CMTime d) { if (status) { if (!bad) printf("  first error %d\n", (int)status); ++bad; } else if (image) ++good; else ++dropped; }
int main(int argc, char **argv) { @autoreleasepool {
    const int first = argc > 2 ? atoi(argv[2]) : 0; const bool wait = !(argc > 3 && !strcmp(argv[3], "nowait")); setvbuf(stdout, 0, _IONBF, 0);
    AVURLAsset *asset = [AVURLAsset assetWithURL:[NSURL fileURLWithPath:@(argv[1])]]; AVAssetTrack *track = [asset tracksWithMediaType:AVMediaTypeVideo].firstObject;
    AVAssetReader *reader = [AVAssetReader assetReaderWithAsset:asset error:0]; AVAssetReaderTrackOutput *output = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:nil]; [reader addOutput:output]; [reader startReading];
    NSMutableArray *samples = [NSMutableArray new]; for (CMSampleBufferRef s; samples.count < 60 && (s = [output copyNextSampleBuffer]);) { if (CMSampleBufferGetNumSamples(s)) [samples addObject:(__bridge id)s]; CFRelease(s); }
    bool async = false, rest = false; NSMutableDictionary *want = [@{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), (id)kCVPixelBufferIOSurfacePropertiesKey: @{}} mutableCopy];
    for (int i = 4; i < argc; ++i) { if (!strcmp(argv[i], "async")) async = true; if (!strcmp(argv[i], "pause")) rest = true; if (!strcmp(argv[i], "metal")) want[(id)kCVPixelBufferMetalCompatibilityKey] = @YES; if (!strcmp(argv[i], "bgra")) want[(id)kCVPixelBufferPixelFormatTypeKey] = @(kCVPixelFormatType_32BGRA); if (!strcmp(argv[i], "none")) want = nil; }
    VTDecompressionOutputCallbackRecord back = {picture, 0}; VTDecompressionSessionRef session = 0;
    OSStatus r = VTDecompressionSessionCreate(0, CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)samples[0]), 0, (__bridge CFDictionaryRef)want, &back, &session);
    if (r) { printf("no session %d\n", (int)r); return 1; }
    double slowest = 0; int at = -1, given = 0; NSDate *begin = [NSDate date];
    for (NSUInteger i = first; i < samples.count; ++i) {
        if (rest && (i == 10 || i == 40)) usleep(2500000);
        NSDate *t = [NSDate date]; const int had = good; OSStatus a = VTDecompressionSessionDecodeFrame(session, (__bridge CMSampleBufferRef)samples[i], async ? kVTDecodeFrame_EnableAsynchronousDecompression : 0, 0, 0); const double one = -t.timeIntervalSinceNow;
        t = [NSDate date]; OSStatus b = wait ? VTDecompressionSessionWaitForAsynchronousFrames(session) : 0; const double two = -t.timeIntervalSinceNow; ++given;
        if (one + two > slowest) { slowest = one + two; at = (int)i; }
        if (a || b || one + two > 0.5 || (good == had && dropped + bad < 4)) printf("  frame %d: decode %d in %.0f ms, wait %d in %.0f ms, picture %s\n", (int)i, (int)a, one * 1000, (int)b, two * 1000, good > had ? "yes" : "NO");
        if (one + two > 3) break;
    }
    printf("from frame %d%s: %d given, %d pictures, %d dropped, %d failed, %.2f s, slowest %.0f ms at frame %d\n", first, wait ? "" : " without the wait", given, good, dropped, bad, -begin.timeIntervalSinceNow, slowest * 1000, at);
    return 0;
} }
