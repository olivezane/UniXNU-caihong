// surface_read_check [SECONDS]: draws a picture into an IOSurface, waits in one of the ways apps do, reads it with the CPU and compares it with the finished
// picture. "scheduled" is what Photo Booth does when it saves a picture; a driver that returns too early leaves black parts.
// HEAP_CHECK_DRIVER=BUNDLE as in heap_check.m. The way "commit" does not wait at all and is only printed for information.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
@interface NSObject (PadDriver)
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end
static id<MTLDevice> device(void) {
    const char *path = getenv("HEAP_CHECK_DRIVER");
    if (!path) return MTLCreateSystemDefaultDevice();
    NSBundle *b = [NSBundle bundleWithPath:@(path)]; NSError *err = nil;
    if (![b loadAndReturnError:&err]) { fprintf(stderr, "driver: %s\n", err.description.UTF8String); exit(2); }
    io_iterator_t it = 0; io_service_t s = 0; IOServiceGetMatchingServices(0, IOServiceMatching("IOAccelerator"), &it);
    while ((s = IOIteratorNext(it))) { id<MTLDevice> d = [[b.principalClass alloc] initWithAcceleratorPort:s]; if (d) return d; }
    exit(2);
}
static NSString *source = @"#include <metal_stdlib>\nusing namespace metal;\nstruct V { float4 p [[position]]; };\n"
"vertex V v(uint i [[vertex_id]]) { float2 q[6] = {{-1,-1},{1,-1},{-1,1},{1,-1},{1,1},{-1,1}}; return V{float4(q[i], 0, 1)}; }\n"
"fragment float4 f(V a [[stage_in]]) { float x = 0.5; for (int i = 0; i < 60; i++) x = fract(x * 1.7 + a.p.x * .001 + a.p.y * .003); return float4(.3 + .5 * x, .4, .6, 1); }\n";
int main(int argc, char **argv) {
    @autoreleasepool {
        const double seconds = argc > 1 ? atof(argv[1]) : 4; const size_t W = 1440, H = 960, N = W * H * 4; int failed = 0;
        id<MTLDevice> dev = device(); id<MTLCommandQueue> q = [dev newCommandQueue]; NSError *err = nil;
        id<MTLLibrary> lib = [dev newLibraryWithSource:source options:nil error:&err];
        MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [lib newFunctionWithName:@"v"]; d.fragmentFunction = [lib newFunctionWithName:@"f"];
        d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        id<MTLRenderPipelineState> ps = [dev newRenderPipelineStateWithDescriptor:d error:&err];
        if (!ps) { fprintf(stderr, "pipeline: %s\n", err.description.UTF8String); return 2; }
        IOSurfaceRef surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{(id)kIOSurfaceWidth: @(W), (id)kIOSurfaceHeight: @(H), (id)kIOSurfacePixelFormat: @((uint32_t)'BGRA'), (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfaceBytesPerRow: @(W * 4), (id)kIOSurfaceAllocSize: @(N)});
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:W height:H mipmapped:NO]; td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead; td.storageMode = MTLStorageModeShared;
        id<MTLTexture> t = [dev newTextureWithDescriptor:td iosurface:surface plane:0]; NSMutableData *have = [NSMutableData dataWithLength:N]; NSData *want = nil;
        const char *ways[] = {"completed", "scheduled", "scheduled-empty", "commit"};      // -empty: the wait is on a second, empty command buffer
        for (int way = 0; way < 4; ++way) {
            int n = 0, bad = 0; double spent = 0; const double end = CFAbsoluteTimeGetCurrent() + seconds;
            while (CFAbsoluteTimeGetCurrent() < end) @autoreleasepool {
                IOSurfaceLock(surface, 0, NULL); memset(IOSurfaceGetBaseAddress(surface), 0, N); IOSurfaceUnlock(surface, 0, NULL);
                id<MTLCommandBuffer> c = [q commandBuffer], last = c; MTLRenderPassDescriptor *r = [MTLRenderPassDescriptor renderPassDescriptor];
                r.colorAttachments[0].texture = t; r.colorAttachments[0].loadAction = MTLLoadActionClear; r.colorAttachments[0].storeAction = MTLStoreActionStore;
                id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:r]; [e setRenderPipelineState:ps]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:6]; [e endEncoding];
                const double start = CFAbsoluteTimeGetCurrent(); [c commit];
                if (way == 2) { last = [q commandBuffer]; [last commit]; }
                if (way == 0) [last waitUntilCompleted]; else if (way < 3) [last waitUntilScheduled];
                spent += CFAbsoluteTimeGetCurrent() - start;
                IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL); memcpy(have.mutableBytes, IOSurfaceGetBaseAddress(surface), N); IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
                [last waitUntilCompleted]; [c waitUntilCompleted]; ++n;
                if (!want) want = [have copy]; else if (![have isEqualToData:want]) ++bad;
            }
            printf("%-16s %d pictures, %d incomplete, %.2f ms\n", ways[way], n, bad, 1000 * spent / n); fflush(stdout); if (way < 2) failed |= bad;
        }
        return failed ? 1 : 0;
    }
}
