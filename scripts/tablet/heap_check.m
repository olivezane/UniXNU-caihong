// heap_check [SUBMITS] [SEED]: draws many small textures that come from one MTLHeap and share its memory, as Core Animation does for glass, copies
// them by sampling, and lets the GPU compare every pixel with what must be there. Prints the number of wrong textures.
// HEAP_CHECK_PLAIN=1: ordinary textures instead of a heap. HEAP_CHECK_KEEP=1: heap, but no memory is used twice within a submission.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <IOKit/IOKitLib.h>
@interface NSObject (PadDriver)
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end
// HEAP_CHECK_DRIVER=BUNDLE: use this Metal driver instead of the installed one, to test a new build without a restart.
static id<MTLDevice> device(void) {
    const char *path = getenv("HEAP_CHECK_DRIVER");
    if (!path) return MTLCreateSystemDefaultDevice();
    NSBundle *b = [NSBundle bundleWithPath:@(path)]; NSError *err = nil;
    if (![b loadAndReturnError:&err]) { fprintf(stderr, "driver: %s\n", err.description.UTF8String); exit(2); }
    io_iterator_t it = 0; io_service_t s = 0; IOServiceGetMatchingServices(0, IOServiceMatching("IOAccelerator"), &it);
    while ((s = IOIteratorNext(it))) {
        id<MTLDevice> d = [[b.principalClass alloc] initWithAcceleratorPort:s];
        if (d) { fprintf(stderr, "driver %s: %s\n", path, d.name.UTF8String); return d; }
    }
    fprintf(stderr, "driver %s: no device\n", path); exit(2);
}
static NSString *source = @"#include <metal_stdlib>\n"
"using namespace metal;\n"
"struct V { float4 p [[position]]; };\n"
"vertex V vs(uint i [[vertex_id]]) { V v; v.p = float4(i == 1 ? 3.0 : -1.0, i == 2 ? 3.0 : -1.0, 0, 1); return v; }\n"
"static uint4 pattern(uint2 p, uint s) { uint h = (p.x * 73u + p.y * 151u + s * 59u); return uint4(h & 255u, (h >> 3) * 7u & 255u, s & 255u, 255u); }\n"
"fragment float4 fill(V v [[stage_in]], constant uint &s [[buffer(0)]]) { return float4(pattern(uint2(v.p.xy), s)) / 255.0; }\n"
"fragment float4 next(V v [[stage_in]], float4 d [[color(0)]], constant uint &s [[buffer(0)]]) { return all(uint4(round(d * 255.0)) == pattern(uint2(v.p.xy), s)) ? float4(pattern(uint2(v.p.xy), s + 1)) / 255.0 : float4(1, 0, 0, 1); }\n"
"fragment float4 none(V v [[stage_in]]) { return float4(1, 0, 1, 0); }\n"
"fragment float4 copy(V v [[stage_in]], texture2d<float> t [[texture(0)]]) { constexpr sampler n(coord::pixel, filter::nearest); return t.sample(n, v.p.xy); }\n"
"kernel void cfill(texture2d<float, access::write> t [[texture(0)]], constant uint &s [[buffer(0)]], uint2 p [[thread_position_in_grid]]) { t.write(float4(pattern(p, s)) / 255.0, p); }\n"
"kernel void ccopy(texture2d<float, access::write> t [[texture(0)]], texture2d<float> f [[texture(1)]], uint2 p [[thread_position_in_grid]]) { constexpr sampler n(coord::pixel, filter::nearest); t.write(f.sample(n, float2(p) + 0.5), p); }\n"
"kernel void check(texture2d<float> t [[texture(0)]], constant uint4 &s [[buffer(0)]], device atomic_uint *bad [[buffer(1)]], uint2 p [[thread_position_in_grid]]) {\n"
"  uint4 have = uint4(round(t.read(p) * 255.0)); if (any(have != pattern(p, s.x + (all(p >= 4u && p < 4u + s.w) ? s.z : 0u)))) atomic_fetch_add_explicit(&bad[s.y], 1, memory_order_relaxed); }\n";
int main(int argc, char **argv) {
    @autoreleasepool {
        const int submits = argc > 1 ? atoi(argv[1]) : 200;
        srandom(argc > 2 ? atoi(argv[2]) : 1);
        const bool plain = getenv("HEAP_CHECK_PLAIN"), keep = getenv("HEAP_CHECK_KEEP"), fetch = !getenv("HEAP_CHECK_NOFETCH"), blend = getenv("HEAP_CHECK_BLEND");
        const int ahead = getenv("HEAP_CHECK_ASYNC") ? atoi(getenv("HEAP_CHECK_ASYNC")) : 0;   // submissions in flight
        const bool fences = getenv("HEAP_CHECK_FENCE");   // the heap is not tracked, every pass waits for the one before it by a MTLFence
        id<MTLDevice> dev = device(); id<MTLCommandQueue> q = [dev newCommandQueue]; NSError *err = nil;
        id<MTLFence> fence = [dev newFence]; NSMutableArray *flight = [NSMutableArray array];
        id<MTLLibrary> lib = [dev newLibraryWithSource:source options:nil error:&err];
        if (!lib) { fprintf(stderr, "library: %s\n", err.description.UTF8String); return 2; }
        const MTLPixelFormat formats[2] = {MTLPixelFormatBGRA8Unorm, MTLPixelFormatRGBA16Float};
        id<MTLRenderPipelineState> pipe[2][4];
        for (int f = 0; f < 2; ++f) for (int k = 0; k < 4; ++k) {
            MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new]; d.vertexFunction = [lib newFunctionWithName:@"vs"];
            d.fragmentFunction = [lib newFunctionWithName:(@[@"fill", @"copy", @"next", @"none"])[k]]; d.colorAttachments[0].pixelFormat = formats[f];
            if (k == 3) {       // blending that keeps the picture: it reads and writes every pixel through the colour cache
                d.colorAttachments[0].blendingEnabled = YES; d.colorAttachments[0].sourceRGBBlendFactor = d.colorAttachments[0].sourceAlphaBlendFactor = MTLBlendFactorZero;
                d.colorAttachments[0].destinationRGBBlendFactor = d.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOne;
            }
            if (!(pipe[f][k] = [dev newRenderPipelineStateWithDescriptor:d error:&err])) { fprintf(stderr, "pipeline: %s\n", err.description.UTF8String); return 2; }
        }
        id<MTLComputePipelineState> check = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"check"] error:&err];
        id<MTLComputePipelineState> cp[2] = {[dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"cfill"] error:&err], [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"ccopy"] error:&err]};
        const bool compute = !getenv("HEAP_CHECK_NOCOMPUTE");   // a third of the textures is written by compute shaders, as the blurs are
        MTLHeapDescriptor *hd = [MTLHeapDescriptor new]; hd.size = 16 << 20; hd.storageMode = MTLStorageModePrivate; hd.hazardTrackingMode = fences ? MTLHazardTrackingModeUntracked : MTLHazardTrackingModeTracked;
        id<MTLHeap> heap = plain ? nil : [dev newHeapWithDescriptor:hd];
        const int side[6][2] = {{68, 68}, {92, 92}, {92, 96}, {232, 70}, {64, 64}, {48, 48}};
        enum { LIVE = 5, STEPS = 60 };
        const int trace = getenv("HEAP_CHECK_TRACE") ? atoi(getenv("HEAP_CHECK_TRACE")) : -1;     // print the steps of this submission
        int wrong = 0, checks = 0, wrongSubmits = 0, byKind[2] = {0}, bySize[6] = {0}, noSpace = 0; NSMutableString *first = [NSMutableString string];
        for (int n = 0; n < submits; ++n) @autoreleasepool {
            id<MTLBuffer> bad = [dev newBufferWithLength:4 * STEPS options:MTLResourceStorageModeShared]; memset(bad.contents, 0, 4 * STEPS);
            id<MTLCommandBuffer> c = [q commandBuffer];
            id<MTLTexture> live[LIVE] = {nil}; int seed[LIVE] = {0}, adds[LIVE] = {0}, rect[LIVE] = {0}, size[LIVE] = {0}, form[LIVE] = {0}; int what[STEPS], sizes[STEPS]; NSMutableArray *held = [NSMutableArray array];
            for (int s = 0; s < STEPS; ++s) {
                const int slot = random() % LIVE; int from = random() % LIVE; if (from == slot || !live[from]) from = -1;
                if (live[slot]) { if (!keep && !plain) [live[slot] makeAliasable]; else [held addObject:live[slot]]; live[slot] = nil; }
                const int z = from >= 0 ? size[from] : (int)(random() % 6), f = random() % 2;
                MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:formats[f] width:side[z][0] height:side[z][1] mipmapped:NO];
                const bool byCompute = compute && random() % 3 == 0;
                d.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead | (byCompute ? MTLTextureUsageShaderWrite : 0); d.storageMode = MTLStorageModePrivate;
                id<MTLTexture> t = plain ? [dev newTextureWithDescriptor:d] : [heap newTextureWithDescriptor:d];
                if (!t) { ++noSpace; what[s] = -1; continue; }
                if (n == trace) printf("%2d %s %s slot %d %dx%d f%d at %lx..%lx%s", s, byCompute ? "compute" : "render ", from >= 0 ? "copy" : "fill", slot, side[z][0], side[z][1], (int)formats[f],
                                       (long)t.heapOffset, (long)(t.heapOffset + t.allocatedSize), from >= 0 ? [NSString stringWithFormat:@" from slot %d", from].UTF8String : "");
                if (byCompute) {
                    uint32_t v = from >= 0 ? seed[from] : (uint32_t)(random() & 0xffff); id<MTLComputeCommandEncoder> k = [c computeCommandEncoder];
                    if (fences) [k waitForFence:fence]; [k setComputePipelineState:cp[from >= 0]]; [k setTexture:t atIndex:0];
                    if (from >= 0) [k setTexture:live[from] atIndex:1]; else [k setBytes:&v length:4 atIndex:0];
                    [k dispatchThreads:MTLSizeMake(side[z][0], side[z][1], 1) threadsPerThreadgroup:MTLSizeMake(32, 32, 1)]; if (fences) [k updateFence:fence]; [k endEncoding];
                    live[slot] = t; seed[slot] = v; size[slot] = z; form[slot] = f; what[s] = from >= 0; sizes[s] = z;
                    adds[slot] = from >= 0 ? adds[from] : 0; rect[slot] = from >= 0 ? rect[from] : 48;
                } else {
                MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = t;
                p.colorAttachments[0].loadAction = random() % 2 ? MTLLoadActionClear : MTLLoadActionDontCare; p.colorAttachments[0].storeAction = MTLStoreActionStore;
                id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:p]; uint32_t v = from >= 0 ? seed[from] : (uint32_t)(random() & 0xffff);
                if (fences) [e waitForFence:fence beforeStages:MTLRenderStageFragment];
                [e setRenderPipelineState:pipe[f][from >= 0]];
                if (from >= 0) [e setFragmentTexture:live[from] atIndex:0]; else [e setFragmentBytes:&v length:4 atIndex:0];
                [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                // a few draws that read what they draw to, on a part of the texture; in the same pass or, loading it again, in one of their own
                int add = from >= 0 ? adds[from] : 0, w = from >= 0 ? rect[from] : 48;
                if (n == trace) printf(" load %d", (int)p.colorAttachments[0].loadAction);
                if (fetch && from < 0 && random() % 2) for (add = 0; add < 1 + n % 3; ++add) {
                    if (n == trace) printf(" fetch");
                    if (random() % 2) {
                        if (n == trace) printf("(new pass)");
                        if (fences) [e updateFence:fence afterStages:MTLRenderStageFragment];
                        [e endEncoding]; p.colorAttachments[0].loadAction = MTLLoadActionLoad; e = [c renderCommandEncoderWithDescriptor:p];
                        if (fences) [e waitForFence:fence beforeStages:MTLRenderStageFragment];
                    }
                    const uint32_t have = v + add; [e setRenderPipelineState:pipe[f][2]]; [e setScissorRect:(MTLScissorRect){4, 4, w - 8, w - 8}];
                    [e setFragmentBytes:&have length:4 atIndex:0]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                }
                if (fences) [e updateFence:fence afterStages:MTLRenderStageFragment];
                [e endEncoding]; adds[slot] = add; rect[slot] = w;
                live[slot] = t; seed[slot] = v; size[slot] = z; form[slot] = f; what[s] = from >= 0; sizes[s] = z;
                }
                if (blend && random() % 3 == 0) {
                    int over = random() % LIVE; if (!live[over]) over = slot;
                    if (n == trace) printf(" | blend slot %d", over);
                    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = live[over];
                    p.colorAttachments[0].loadAction = MTLLoadActionLoad; p.colorAttachments[0].storeAction = MTLStoreActionStore;
                    id<MTLRenderCommandEncoder> e = [c renderCommandEncoderWithDescriptor:p]; if (fences) [e waitForFence:fence beforeStages:MTLRenderStageFragment];
                    [e setRenderPipelineState:pipe[form[over]][3]]; [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                    if (fences) [e updateFence:fence afterStages:MTLRenderStageFragment]; [e endEncoding];
                }
                if (random() % 3 == 0) {        // look at any live texture, also an older one
                    int look = random() % LIVE; if (!live[look]) look = slot;
                    if (n == trace) printf(" | check slot %d", look);
                    id<MTLComputeCommandEncoder> k = [c computeCommandEncoder]; if (fences) [k waitForFence:fence]; [k setComputePipelineState:check]; uint32_t a[4] = {seed[look], s, adds[look], rect[look] - 8}; sizes[s] = size[look];
                    [k setTexture:live[look] atIndex:0]; [k setBytes:a length:16 atIndex:0]; [k setBuffer:bad offset:0 atIndex:1];
                    [k dispatchThreads:MTLSizeMake(side[size[look]][0], side[size[look]][1], 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)]; if (fences) [k updateFence:fence]; [k endEncoding]; ++checks;
                }
                if (n == trace) printf("\n");
            }
            for (int i = 0; i < LIVE; ++i) if (live[i] && !keep && !plain) [live[i] makeAliasable];
            [c commit];
            NSMutableData *k = [NSMutableData dataWithBytes:what length:sizeof what]; [k appendBytes:sizes length:sizeof sizes];
            [flight addObject:@[c, bad, k, @(n)]];
            while (flight.count && ((int)flight.count > ahead || n == submits - 1)) {
            NSArray *old = flight.firstObject; [flight removeObjectAtIndex:0]; id<MTLCommandBuffer> oc = old[0]; [oc waitUntilCompleted];
            const int *owhat = [old[2] bytes], *osizes = owhat + STEPS, on = [old[3] intValue];
            if (oc.error) { fprintf(stderr, "submission %d: %s\n", on, oc.error.description.UTF8String); return 3; }
            const uint32_t *b = [(id<MTLBuffer>)old[1] contents]; int here = 0;
            for (int s = 0; s < STEPS; ++s) if (b[s]) { ++here; if (owhat[s] >= 0) ++byKind[owhat[s]]; ++bySize[osizes[s]]; if (first.length < 200) [first appendFormat:@" %d/%d:%dx%d=%u", on, s, side[osizes[s]][0], side[osizes[s]][1], b[s]]; }
            wrong += here; wrongSubmits += here != 0;
            }
        }
        printf("submissions %d with errors %d, checks %d wrong %d, no space %d, by size 68:%d 92:%d 92x96:%d 232:%d 64:%d 48:%d; first:%s\n", submits, wrongSubmits, checks, wrong, noSpace,
               bySize[0], bySize[1], bySize[2], bySize[3], bySize[4], bySize[5], first.UTF8String);
    }
    return 0;
}
