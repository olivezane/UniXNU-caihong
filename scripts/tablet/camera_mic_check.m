// camera_mic_check: one picture from each camera and the holes in the microphone signal. An app of its own (scripts/tablet_camera_mic.sh), so that macOS asks the
// owner for the camera and the microphone. The sound is only measured: nothing of it is stored.
#import <AppKit/AppKit.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreImage/CoreImage.h>
static FILE *out;
#define SAY(...) do { fprintf(out, __VA_ARGS__); fflush(out); } while (0)
@interface Grab : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate> { @public int frames; CVPixelBufferRef last; } @end
@implementation Grab
- (void)captureOutput:(AVCaptureOutput *)o didOutputSampleBuffer:(CMSampleBufferRef)s fromConnection:(AVCaptureConnection *)c {
    CVPixelBufferRef p = CMSampleBufferGetImageBuffer(s);
    if (!p) return;
    CVPixelBufferRetain(p);
    @synchronized(self) { if (last) CVPixelBufferRelease(last); last = p; frames++; }
}
@end
static BOOL ask(AVMediaType type) {
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    __block BOOL ok = NO;
    [AVCaptureDevice requestAccessForMediaType:type completionHandler:^(BOOL g) { ok = g; dispatch_semaphore_signal(done); }];
    if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 240 * NSEC_PER_SEC))) { SAY("%s: no answer\n", type.UTF8String); return NO; }
    SAY("%s: %s\n", type.UTF8String, ok ? "allowed" : "refused");
    return ok;
}
static void cameras(void) {
    AVCaptureDeviceDiscoverySession *found = [AVCaptureDeviceDiscoverySession
        discoverySessionWithDeviceTypes:@[AVCaptureDeviceTypeExternal, AVCaptureDeviceTypeBuiltInWideAngleCamera]
        mediaType:AVMediaTypeVideo position:AVCaptureDevicePositionUnspecified];
    int index = 0;
    for (AVCaptureDevice *device in found.devices) {
        NSError *error = nil;
        AVCaptureSession *session = [AVCaptureSession new];
        AVCaptureDeviceInput *input = [AVCaptureDeviceInput deviceInputWithDevice:device error:&error];
        if (!input) { SAY("%s: %s\n", device.localizedName.UTF8String, error.description.UTF8String); continue; }
        [session addInput:input];
        AVCaptureVideoDataOutput *data = [AVCaptureVideoDataOutput new];
        Grab *grab = [Grab new];
        [data setSampleBufferDelegate:grab queue:dispatch_queue_create("frames", 0)];
        [session addOutput:data];
        [session startRunning];
        [NSThread sleepForTimeInterval:4];
        [session stopRunning];
        CVPixelBufferRef picture; int frames;
        @synchronized(grab) { picture = grab->last; frames = grab->frames; }
        SAY("camera %d %s: %d frames in 4 s\n", index, device.localizedName.UTF8String, frames);
        if (picture) {
            NSString *file = [NSString stringWithFormat:@"%@/camera-%d.jpg", NSProcessInfo.processInfo.environment[@"OUT"] ?: @"/tmp/pad-check", index];
            CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            [[CIContext context] writeJPEGRepresentationOfImage:[CIImage imageWithCVPixelBuffer:picture] toURL:[NSURL fileURLWithPath:file]
                                                     colorSpace:srgb options:@{} error:&error];
        }
        index++;
    }
}
// A hole is a run of frames that are exactly zero on all channels: the room is never that quiet.
static void microphone(void) {
    AVAudioEngine *engine = [AVAudioEngine new];
    AVAudioFormat *format = [engine.inputNode inputFormatForBus:0];
    __block long total = 0, holes = 0, zero = 0, longest = 0, run = 0; __block float peak = 0;
    [engine.inputNode installTapOnBus:0 bufferSize:4096 format:format block:^(AVAudioPCMBuffer *b, AVAudioTime *t) {
        for (AVAudioFrameCount i = 0; i < b.frameLength; i++, total++) {
            BOOL silent = YES;
            for (AVAudioChannelCount c = 0; c < b.format.channelCount; c++) {
                const float v = fabsf(b.floatChannelData[c][i]);
                if (v > peak) peak = v;
                if (v != 0) silent = NO;
            }
            if (silent) { run++; zero++; if (run == 24) holes++; if (run > longest) longest = run; } else run = 0;
        }
    }];
    NSError *error = nil;
    if (![engine startAndReturnError:&error]) { SAY("microphone: %s\n", error.description.UTF8String); return; }
    [NSThread sleepForTimeInterval:8];
    [engine stop];
    SAY("microphone: %.0f Hz, %u channels, %ld frames, peak %.4f, holes %ld, silent frames %ld (%.1f %%), longest %ld\n", format.sampleRate,
        format.channelCount, total, peak, holes, zero, total ? 100.0 * zero / total : 0, longest);
}
int main(void) {
    @autoreleasepool {
        out = fopen("/tmp/pad-check/result.txt", "w");
        if (!out) return 1;
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        dispatch_async(dispatch_get_global_queue(0, 0), ^{
            const BOOL video = ask(AVMediaTypeVideo), sound = ask(AVMediaTypeAudio);
            if (video) cameras();
            if (sound) microphone();
            SAY("done\n");
            exit(0);
        });
        [NSApp activateIgnoringOtherApps:YES];
        [NSApp run];
    }
}
