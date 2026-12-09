// SPDX-License-Identifier: GPL-2.0-or-later
// macOS 카메라 형식 목록 (D-062). ARC 사용.
// "supported_format" 값은 macos-avcapture 플러그인의 AVCaptureDeviceFormat+OBSListable.m
// (obsPropertyListInternalRepresentation)과 글자 하나까지 같아야 한다. 다르면 플러그인이 형식을 찾지 못한다.
#include "core/Devices.h"

#include <media-io/video-io.h>
#include <util/base.h>

#import <AVFoundation/AVFoundation.h>
#import <AppKit/AppKit.h>
#import <ColorSync/ColorSync.h>

namespace goyo::core::devices {

namespace {

AVCaptureDevice *deviceOf(const std::string &cameraId)
{
	NSString *uid = [NSString stringWithUTF8String:cameraId.c_str()];
	return uid.length ? [AVCaptureDevice deviceWithUniqueID:uid] : nil;
}

int colorspaceOf(CMFormatDescriptionRef d)
{
	auto matrix = static_cast<CFStringRef>(CMFormatDescriptionGetExtension(d, kCMFormatDescriptionExtension_YCbCrMatrix));
	if (!matrix)
		return VIDEO_CS_DEFAULT;
	if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_601_4))
		return VIDEO_CS_601;
	if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2))
		return VIDEO_CS_709;
	if (CFEqual(matrix, kCVImageBufferYCbCrMatrix_ITU_R_2020)) {
		auto tf = static_cast<CFStringRef>(
			CMFormatDescriptionGetExtension(d, kCMFormatDescriptionExtension_TransferFunction));
		if (tf && CFEqual(tf, kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ))
			return VIDEO_CS_2100_PQ;
		if (tf && CFEqual(tf, kCVImageBufferTransferFunction_ITU_R_2100_HLG))
			return VIDEO_CS_2100_HLG;
	}
	return VIDEO_CS_DEFAULT;
}

// vMix 목록과 같은 이름. rank: 기본값으로 고르는 순서 (변환이 적고 가벼운 것 먼저, HDR은 뒤)
std::string pixelName(FourCharCode code, int &rank)
{
	switch (code) {
	case kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange:
		rank = 0;
		return "NV12";
	case kCVPixelFormatType_420YpCbCr8BiPlanarFullRange:
		rank = 1;
		return "NV12 (Full)";
	case kCVPixelFormatType_422YpCbCr8:
		rank = 2;
		return "UYVY";
	case kCVPixelFormatType_422YpCbCr8_yuvs:
		rank = 3;
		return "YUY2";
	case kCVPixelFormatType_32BGRA:
		rank = 4;
		return "ARGB32";
	case kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange:
		rank = 5;
		return "P010";
	case kCVPixelFormatType_420YpCbCr10BiPlanarFullRange:
		rank = 6;
		return "P010 (Full)";
	default:
		break;
	}
	rank = 10;
	std::string s;
	for (int shift = 24; shift >= 0; shift -= 8) {
		const char c = char((code >> shift) & 0xFF);
		s += c >= 32 && c < 127 ? c : '?';
	}
	return s;
}

FrameRate rateOf(CMTime frameDuration, double fallback)
{
	if (CMTIME_IS_NUMERIC(frameDuration) && frameDuration.value > 0 && frameDuration.value <= UINT32_MAX)
		return {uint32_t(frameDuration.timescale), uint32_t(frameDuration.value)};
	return {uint32_t(fallback * 1000.0 + 0.5), 1000};
}

} // namespace

static AVMediaType mediaOf(Capture type)
{
	return type == Capture::Video ? AVMediaTypeVideo : AVMediaTypeAudio;
}

bool requestAccess(Capture type)
{
	const AVMediaType media = mediaOf(type);
	if ([AVCaptureDevice authorizationStatusForMediaType:media] == AVAuthorizationStatusNotDetermined) {
		dispatch_semaphore_t answered = dispatch_semaphore_create(0);
		[AVCaptureDevice requestAccessForMediaType:media
					 completionHandler:^(BOOL) {
						 dispatch_semaphore_signal(answered);
					 }];
		dispatch_semaphore_wait(answered, DISPATCH_TIME_FOREVER);
	}
	const bool ok = [AVCaptureDevice authorizationStatusForMediaType:media] == AVAuthorizationStatusAuthorized;
	blog(ok ? LOG_INFO : LOG_WARNING, "[devices] %s 권한: %s", type == Capture::Video ? "카메라" : "마이크", ok ? "허용" : "꺼짐");
	return ok;
}

bool accessDenied(Capture type)
{
	const AVAuthorizationStatus s = [AVCaptureDevice authorizationStatusForMediaType:mediaOf(type)];
	return s == AVAuthorizationStatusDenied || s == AVAuthorizationStatusRestricted;
}

std::vector<CameraFormat> cameraFormatsImpl(const std::string &cameraId)
{
	std::vector<CameraFormat> out;
	@autoreleasepool {
		for (AVCaptureDeviceFormat *format in deviceOf(cameraId).formats) {
			CMFormatDescriptionRef d = format.formatDescription;
			const CMVideoDimensions size = CMVideoFormatDescriptionGetDimensions(d);
			const FourCharCode code = CMFormatDescriptionGetMediaSubType(d);
			NSArray<AVFrameRateRange *> *ranges = [format.videoSupportedFrameRateRanges
				sortedArrayUsingComparator:^NSComparisonResult(AVFrameRateRange *a, AVFrameRateRange *b) {
					if (a.maxFrameRate != b.maxFrameRate)
						return a.maxFrameRate > b.maxFrameRate ? NSOrderedDescending : NSOrderedAscending;
					if (a.minFrameRate != b.minFrameRate)
						return a.minFrameRate > b.minFrameRate ? NSOrderedDescending : NSOrderedAscending;
					return NSOrderedSame;
				}];
			if (size.width <= 0 || size.height <= 0 || ranges.count == 0)
				continue;
			CameraFormat f;
			f.width = size.width;
			f.height = size.height;
			f.pixel = pixelName(code, f.rank);
			NSMutableString *text = [NSMutableString string];
			for (AVFrameRateRange *r in ranges) {
				[text appendFormat:@"%.3f-%.3f", r.minFrameRate, r.maxFrameRate];
				for (const FrameRate &rate : ratesInRange(rateOf(r.maxFrameDuration, r.minFrameRate),
									  rateOf(r.minFrameDuration, r.maxFrameRate)))
					f.rates.push_back(rate);
			}
			NSString *plain = [NSString stringWithFormat:@"%dx%d %@ %i %i", size.width, size.height, text,
								     colorspaceOf(d), int(code)];
			f.key = [[plain dataUsingEncoding:NSUTF8StringEncoding] base64EncodedStringWithOptions:0].UTF8String;
			out.push_back(f);
		}
	}
	return out;
}

std::string linkedAudioImpl(const std::string &cameraId)
{
	@autoreleasepool {
		// 오디오 AVCaptureDevice의 uniqueID는 CoreAudio 장치 UID(= 오디오 입력의 "device_id")와 같다
		for (AVCaptureDevice *d in deviceOf(cameraId).linkedDevices)
			if ([d hasMediaType:AVMediaTypeAudio])
				return d.uniqueID.UTF8String;
	}
	return {};
}

std::vector<Device> displays()
{
	std::vector<Device> out;
	for (NSScreen *screen in NSScreen.screens) {
		const CGDirectDisplayID id = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
		CFUUIDRef uuid = CGDisplayCreateUUIDFromDisplayID(id);
		if (!uuid)
			continue;
		NSString *text = CFBridgingRelease(CFUUIDCreateString(kCFAllocatorDefault, uuid));
		CFRelease(uuid);
		NSString *name = [NSString stringWithFormat:@"%@ (%.0fx%.0f)", screen.localizedName, screen.frame.size.width,
							    screen.frame.size.height];
		out.push_back({text.UTF8String, name.UTF8String});
	}
	return out;
}

std::vector<Device> windows()
{
	std::vector<Device> out;
	// 창 제목은 화면 기록 권한이 있어야 나온다. 없으면 앱 이름만 보인다 (권한을 묻지는 않는다)
	NSArray *list = CFBridgingRelease(CGWindowListCopyWindowInfo(
		kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID));
	for (NSDictionary *w in list) {
		if ([w[(id)kCGWindowLayer] intValue] != 0 || [w[(id)kCGWindowOwnerPID] intValue] == getpid())
			continue;
		CGRect box = CGRectZero;
		CGRectMakeWithDictionaryRepresentation((__bridge CFDictionaryRef)w[(id)kCGWindowBounds], &box);
		if (box.size.width < 80 || box.size.height < 60)
			continue;
		NSString *owner = w[(id)kCGWindowOwnerName] ?: @"", *title = w[(id)kCGWindowName] ?: @"";
		NSString *name = title.length ? [NSString stringWithFormat:@"%@ - %@", owner, title] : owner;
		out.push_back({[w[(id)kCGWindowNumber] stringValue].UTF8String, name.UTF8String});
	}
	return out;
}

std::vector<Device> applications()
{
	std::vector<Device> out;
	for (NSRunningApplication *app in NSWorkspace.sharedWorkspace.runningApplications)
		if (app.activationPolicy == NSApplicationActivationPolicyRegular && app.bundleIdentifier &&
		    app.processIdentifier != getpid())
			out.push_back({app.bundleIdentifier.UTF8String, (app.localizedName ?: app.bundleIdentifier).UTF8String});
	return out;
}

} // namespace goyo::core::devices
