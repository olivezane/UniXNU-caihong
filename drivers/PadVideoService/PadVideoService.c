// SPDX-License-Identifier: BSD-2-Clause-Patent
// Hardware video decoding for programs in a sandbox (the media processes of Firefox and Chromium, apps from the App Store).
//
// Such a program may not open the decoder. On a Mac it asks VTDecoderXPCService instead. That service may open ours, but it leaves out
// every "paravirtualized" decoder, which is what the kernel offers (VtHost.cpp), unless it is asked for by its name. This plug-in is
// listed as an ordinary hardware decoder; when it is chosen it asks for the kernel's decoder by name and hands it over.
//
// The way was found by yzddmr6 (onepluspad-2pro-macos, userland/video-service, BSD-2-Clause-Patent).
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CMFormatDescription.h>
#include <VideoToolbox/VTErrors.h>

extern const CFStringRef kVTVideoDecoderSpecification_DecoderID;
extern OSStatus VTSelectAndCreateVideoDecoderInstance(CMVideoCodecType codec, CFAllocatorRef allocator, CFDictionaryRef specification,
                                                      CFTypeRef *decoder);

// The factory named in Info.plist (scripts/build_pad_video_service.py). VideoToolbox puts "paravirtualized:" before the kernel's names.
__attribute__((visibility("default")))
OSStatus PadVideoServiceCreateInstance(CMVideoCodecType codec, CFAllocatorRef allocator, CFTypeRef *decoder)
{
    CFStringRef name;
    switch (codec) {
    case 'avc1': name = CFSTR("paravirtualized:com.unixnu.videodecoder.iris.avc"); break;
    case 'hvc1': name = CFSTR("paravirtualized:com.unixnu.videodecoder.iris.hevc"); break;
    case 'vp09': name = CFSTR("paravirtualized:com.unixnu.videodecoder.iris.vp9"); break;
    case 'av01': name = CFSTR("paravirtualized:com.unixnu.videodecoder.iris.av1"); break;
    default: return kVTCouldNotFindVideoDecoderErr;
    }
    const void *key = kVTVideoDecoderSpecification_DecoderID, *value = name;
    CFDictionaryRef specification = CFDictionaryCreate(allocator, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks,
                                                       &kCFTypeDictionaryValueCallBacks);
    if (!specification) return kVTAllocationFailedErr;
    OSStatus status = VTSelectAndCreateVideoDecoderInstance(codec, allocator, specification, decoder);
    CFRelease(specification);
    return status;
}
