// Inserted into a test program (DYLD_INSERT_LIBRARIES): OpenGL then runs on the driver HEAP_CHECK_DRIVER=BUNDLE instead of the installed one.
// clang -dynamiclib -fobjc-arc gl_driver.m -framework Foundation -framework Metal -framework IOKit -o gl_driver.dylib
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <Metal/Metal.h>
@interface NSObject (PadDriver)
- (instancetype)initWithAcceleratorPort:(io_service_t)port;
@end
static id<MTLDevice> driver(void) {
    static id<MTLDevice> d; static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSBundle *b = [NSBundle bundleWithPath:@(getenv("HEAP_CHECK_DRIVER"))]; NSError *err = nil;
        if (![b loadAndReturnError:&err]) { fprintf(stderr, "driver: %s\n", err.description.UTF8String); exit(2); }
        io_iterator_t it = 0; io_service_t s; IOServiceGetMatchingServices(0, IOServiceMatching("IOAccelerator"), &it);
        while (!d && (s = IOIteratorNext(it))) d = [[b.principalClass alloc] initWithAcceleratorPort:s];
        printf("driver under test: %s\n", d ? [NSBundle bundleForClass:[(id)d class]].bundlePath.UTF8String : "none"); if (!d) exit(2);
    });
    return d;
}
static id<MTLDevice> create(void) NS_RETURNS_RETAINED { return driver(); }
static NSArray *all(void) NS_RETURNS_RETAINED { return @[driver()]; }
#define SWAP(new, old) __attribute__((used, section("__DATA,__interpose"))) static struct { const void *n, *o; } swap_##old = { (const void *)new, (const void *)old };
SWAP(create, MTLCreateSystemDefaultDevice)
SWAP(all, MTLCopyAllDevices)
