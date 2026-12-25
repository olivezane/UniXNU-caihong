// Test for patches/iris33/opd2404-guest-surfaces.patch, see scripts/tablet_movie_jump.sh.
// jump FILE MODE: one VideoToolbox session in this process. burst: a jump (many pictures in flight and held at once, then ordinary playing). pause: playing, a stop of 1.5 s, playing.
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
#include <stdatomic.h>
#include <pthread.h>
static atomic_int done, bad; static CVImageBufferRef keep[256]; static int hold, n0; static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; static uint32_t ids[4096]; static int nid;
static void trim(int k) { while (n0 > k) { CVBufferRelease(keep[0]); memmove(keep, keep + 1, --n0 * sizeof *keep); } }
static void picture(void *c, void *ref, OSStatus st, VTDecodeInfoFlags f, CVImageBufferRef i, CMTime t, CMTime d) {
    if (st || !i) { bad++; return; } done++;
    pthread_mutex_lock(&m); uint32_t id = IOSurfaceGetID(CVPixelBufferGetIOSurface(i)); int k = 0; while (k < nid && ids[k] != id) ++k; if (k == nid && nid < 4096) ids[nid++] = id;
    if (n0 < 256) keep[n0++] = CVBufferRetain(i); trim(hold); pthread_mutex_unlock(&m); }
static void say(const char *w) { char c[200]; printf("%-22s done %d bad %d, %d surfaces so far, held %d: ", w, done, bad, nid, n0); fflush(stdout);
    snprintf(c, sizeof c, "footprint %d 2>/dev/null | grep -oE 'Footprint: [0-9]+ .B' | tr '\\n' ' '; heap %d 2>/dev/null | awk '/CVPixelBuffer  /{print \"objects \" $1}'", getpid(), getpid()); system(c); }
int main(int argc, char **argv) { @autoreleasepool { setvbuf(stdout, 0, _IOLBF, 0); int pause = !strcmp(argv[2], "pause");
    AVURLAsset *a = [AVURLAsset assetWithURL:[NSURL fileURLWithPath:@(argv[1])]]; AVAssetTrack *t = [a tracksWithMediaType:AVMediaTypeVideo].firstObject;
    AVAssetReader *r = [AVAssetReader assetReaderWithAsset:a error:0]; AVAssetReaderTrackOutput *o = [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:t outputSettings:nil]; [r addOutput:o]; [r startReading];
    NSMutableArray *s = [NSMutableArray new]; for (CMSampleBufferRef b; s.count < 480 && (b = [o copyNextSampleBuffer]);) { if (CMSampleBufferGetNumSamples(b)) [s addObject:(__bridge id)b]; CFRelease(b); }
    CMFormatDescriptionRef f = CMSampleBufferGetFormatDescription((__bridge CMSampleBufferRef)s[0]); VTDecompressionOutputCallbackRecord cb = {picture, 0}; VTDecompressionSessionRef v = 0;
    OSStatus x = VTDecompressionSessionCreate(0, f, 0, (__bridge CFDictionaryRef)@{(id)kCVPixelBufferIOSurfacePropertiesKey: @{}}, &cb, &v); if (x) { printf("session %d\n", (int)x); return 1; }
    __block NSUInteger at = 0; void (^play)(int, int, double) = ^(int n, int ahead, double fps) { NSDate *w = [NSDate date]; int first = at;
        for (int i = 0; i < n && at < s.count; ++i, ++at) { VTDecompressionSessionDecodeFrame(v, (__bridge CMSampleBufferRef)s[at], kVTDecodeFrame_EnableAsynchronousDecompression, 0, 0);
            while ((int)at - done - bad > ahead || (fps && -w.timeIntervalSinceNow < (at - first) / fps)) { usleep(1500); if (-w.timeIntervalSinceNow > 20) return; } } };
    hold = 6;
    if (pause) { for (int k = 0; k < 3; ++k) { play(70, 8, 60); say("before the stop"); usleep(1500000); } play(60, 8, 60); say("after"); }
    else { play(60, 8, 60); say("playing"); hold = 100; play(130, 40, 0); say("jump, pictures held"); pthread_mutex_lock(&m); hold = 6; trim(6); pthread_mutex_unlock(&m); say("let go"); for (int k = 0; k < 3; ++k) { play(70, 8, 60); say("playing"); } }
    VTDecompressionSessionFinishDelayedFrames(v); VTDecompressionSessionWaitForAsynchronousFrames(v); say("finished"); VTDecompressionSessionInvalidate(v); return 0; } }
