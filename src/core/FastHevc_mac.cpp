// SPDX-License-Identifier: GPL-2.0-or-later
// 패킷 만들기(Annex B, 키프레임 앞의 VPS · SPS · PPS)는 OBS의 plugins/mac-videotoolbox/encoder.c 와 같은 방식이다.
// 다른 점: 속도 우선으로 열고, B 프레임을 쓰지 않는다 (pts = dts).
#include "core/FastHevc.h"

#include <obs.h>

#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

namespace goyo::core::fasthevc {

namespace {

// CoreFoundation 객체 하나를 소유
template<typename T> struct Cf {
	T ref = nullptr;
	Cf() = default;
	explicit Cf(T r) : ref(r) {}
	~Cf()
	{
		if (ref)
			CFRelease(ref);
	}
	Cf(const Cf &) = delete;
	Cf &operator=(const Cf &) = delete;
};

struct Encoder {
	obs_encoder_t *self = nullptr;
	uint32_t width = 0, height = 0, fpsNum = 0, fpsDen = 1;
	VTCompressionSessionRef session = nullptr; // 소유
	std::mutex mutex;
	std::deque<CMSampleBufferRef> ready; // mutex. 참조 1개씩 소유
	bool failed = false;                 // mutex
	std::vector<uint8_t> packet, header;

	~Encoder()
	{
		if (session) {
			VTCompressionSessionCompleteFrames(session, kCMTimeInvalid); // 콜백이 더 오지 않게
			VTCompressionSessionInvalidate(session);
			CFRelease(session);
		}
		for (CMSampleBufferRef b : ready)
			CFRelease(b);
	}

	bool check(OSStatus code, const char *what, int level = LOG_WARNING)
	{
		if (code != noErr)
			blog(level, "[fast hevc] %s: %d", what, int(code));
		return code == noErr;
	}
	void setNumber(CFStringRef key, double value, const char *what)
	{
		Cf<CFNumberRef> n(CFNumberCreate(nullptr, kCFNumberDoubleType, &value));
		check(VTSessionSetProperty(session, key, n.ref), what);
	}
	void setInt(CFStringRef key, int32_t value, const char *what)
	{
		Cf<CFNumberRef> n(CFNumberCreate(nullptr, kCFNumberSInt32Type, &value));
		check(VTSessionSetProperty(session, key, n.ref), what);
	}
	void set(CFStringRef key, CFTypeRef value, const char *what) { check(VTSessionSetProperty(session, key, value), what); }

	// VideoToolbox의 스레드
	static void encoded(void *param, void *, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef buffer)
	{
		auto *e = static_cast<Encoder *>(param);
		std::lock_guard lock(e->mutex);
		if (status != noErr) {
			e->check(status, "인코딩 실패", LOG_ERROR);
			e->failed = true;
		} else if ((flags & kVTEncodeInfo_FrameDropped) || !buffer) {
			blog(LOG_WARNING, "[fast hevc] 인코더가 프레임을 버림");
		} else {
			CFRetain(buffer);
			e->ready.push_back(buffer);
		}
	}

	bool open(obs_data_t *settings)
	{
		const video_output_info *voi = video_output_get_info(obs_encoder_video(self));
		if (!voi || voi->format != VIDEO_FORMAT_NV12) {
			obs_encoder_set_last_error(self, "The HEVC recording encoder needs NV12 video");
			return false;
		}
		width = obs_encoder_get_width(self);
		height = obs_encoder_get_height(self);
		fpsNum = voi->fps_num;
		fpsDen = voi->fps_den;
		const double fps = double(fpsNum) / fpsDen;

		const int32_t format = voi->range == VIDEO_RANGE_FULL ? kCVPixelFormatType_420YpCbCr8BiPlanarFullRange
								      : kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange;
		const int32_t w = int32_t(width), h = int32_t(height);
		Cf<CFNumberRef> fmt(CFNumberCreate(nullptr, kCFNumberSInt32Type, &format)), cw(CFNumberCreate(nullptr, kCFNumberSInt32Type, &w)),
			ch(CFNumberCreate(nullptr, kCFNumberSInt32Type, &h));
		Cf<CFDictionaryRef> surface(CFDictionaryCreate(nullptr, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
		const void *pk[] = {kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferWidthKey, kCVPixelBufferHeightKey, kCVPixelBufferIOSurfacePropertiesKey};
		const void *pv[] = {fmt.ref, cw.ref, ch.ref, surface.ref};
		Cf<CFDictionaryRef> pixels(CFDictionaryCreate(nullptr, pk, pv, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
		const void *sk[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder}, *sv[] = {kCFBooleanTrue};
		Cf<CFDictionaryRef> spec(CFDictionaryCreate(nullptr, sk, sv, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
		if (!check(VTCompressionSessionCreate(nullptr, w, h, kCMVideoCodecType_HEVC, spec.ref, pixels.ref, nullptr, &Encoder::encoded, this, &session),
			   "하드웨어 HEVC 인코더를 열지 못함", LOG_ERROR)) {
			obs_encoder_set_last_error(self, "Unable to open the hardware HEVC encoder");
			return false;
		}
		set(kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue, "속도 우선");
		set(kVTCompressionPropertyKey_RealTime, kCFBooleanFalse, "RealTime");
		set(kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse, "B 프레임 끄기");
		set(kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_HEVC_Main_AutoLevel, "프로필");
		setNumber(kVTCompressionPropertyKey_ExpectedFrameRate, fps, "프레임 속도");
		const int keySec = std::max(1, int(obs_data_get_int(settings, "keyint_sec")));
		setInt(kVTCompressionPropertyKey_MaxKeyFrameInterval, int32_t(keySec * fps), "키프레임 간격");
		setNumber(kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, keySec, "키프레임 간격(초)");
		const bool crf = std::strcmp(obs_data_get_string(settings, "rate_control"), "CRF") == 0;
		const int quality = int(obs_data_get_int(settings, "quality")), bitrate = int(obs_data_get_int(settings, "bitrate"));
		if (crf)
			setNumber(kVTCompressionPropertyKey_Quality, quality / 100.0, "품질");
		else
			setInt(kVTCompressionPropertyKey_AverageBitRate, bitrate * 1000, "비트레이트");
		if (__builtin_available(macOS 15.0, *)) // OBS와 같이 품질 기준일 때만
			setInt(kVTCompressionPropertyKey_SpatialAdaptiveQPLevel, crf ? kVTQPModulationLevel_Default : kVTQPModulationLevel_Disable, "AQ");
		// 앱은 늘 Rec. 709로 그린다 (ObsCore::resetVideo)
		set(kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2, "색 영역");
		set(kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2, "감마");
		set(kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2, "색 행렬");
		if (!check(VTCompressionSessionPrepareToEncodeFrames(session), "준비", LOG_ERROR))
			return false;
		if (crf)
			blog(LOG_INFO, "[fast hevc] %ux%u %.2f fps, 품질 %d", width, height, fps, quality);
		else
			blog(LOG_INFO, "[fast hevc] %ux%u %.2f fps, %d kbps", width, height, fps, bitrate);
		return true;
	}

	bool put(const encoder_frame *frame)
	{
		CVPixelBufferPoolRef pool = VTCompressionSessionGetPixelBufferPool(session);
		Cf<CVPixelBufferRef> pixels;
		if (!pool || !check(CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &pixels.ref), "화면 버퍼", LOG_ERROR))
			return false;
		if (!check(CVPixelBufferLockBaseAddress(pixels.ref, 0), "화면 버퍼 잠금", LOG_ERROR))
			return false;
		for (size_t plane = 0; plane < 2; ++plane) {
			auto *to = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(pixels.ref, plane));
			const uint8_t *from = frame->data[plane];
			const size_t toLine = CVPixelBufferGetBytesPerRowOfPlane(pixels.ref, plane), fromLine = frame->linesize[plane];
			const size_t bytes = std::min<size_t>(width, std::min(toLine, fromLine)), rows = CVPixelBufferGetHeightOfPlane(pixels.ref, plane);
			for (size_t y = 0; y < rows; ++y)
				std::memcpy(to + y * toLine, from + y * fromLine, bytes);
		}
		CVPixelBufferUnlockBaseAddress(pixels.ref, 0);
		CVBufferSetAttachment(pixels.ref, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
		CVBufferSetAttachment(pixels.ref, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
		CVBufferSetAttachment(pixels.ref, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
		return check(VTCompressionSessionEncodeFrame(session, pixels.ref, CMTimeMake(frame->pts, int32_t(fpsNum)), CMTimeMake(fpsDen, int32_t(fpsNum)), nullptr,
							     nullptr, nullptr),
			     "인코딩", LOG_ERROR);
	}

	// 길이가 앞에 붙은 NAL들을 Annex B로 바꿔 packet에 담는다
	bool read(CMSampleBufferRef buffer, bool &key)
	{
		key = true;
		if (CFArrayRef list = CMSampleBufferGetSampleAttachmentsArray(buffer, false); list && CFArrayGetCount(list) > 0) {
			auto info = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(list, 0));
			key = CFDictionaryGetValue(info, kCMSampleAttachmentKey_DependsOnOthers) == kCFBooleanFalse;
		}
		static constexpr uint8_t kStart[4] = {0, 0, 0, 1};
		packet.clear();
		CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(buffer);
		size_t sets = 0;
		int lengthBytes = 0;
		if (!check(CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, 0, nullptr, nullptr, &sets, &lengthBytes), "파라미터 세트", LOG_ERROR) ||
		    lengthBytes < 1 || lengthBytes > 4)
			return false;
		for (size_t i = 0; key && i < sets; ++i) {
			const uint8_t *data = nullptr;
			size_t size = 0;
			if (!check(CMVideoFormatDescriptionGetHEVCParameterSetAtIndex(format, i, &data, &size, nullptr, nullptr), "파라미터 세트", LOG_ERROR))
				return false;
			packet.insert(packet.end(), kStart, kStart + 4);
			packet.insert(packet.end(), data, data + size);
		}
		if (key && header.empty())
			header = packet;
		CMBlockBufferRef block = CMSampleBufferGetDataBuffer(buffer);
		const size_t total = block ? CMBlockBufferGetDataLength(block) : 0;
		const size_t at = packet.size();
		// 조각으로 나뉘어 있을 수 있으므로 한 덩어리로 복사한 뒤 옮긴다
		raw.resize(total);
		if (!total || !check(CMBlockBufferCopyDataBytes(block, 0, total, raw.data()), "압축된 자료", LOG_ERROR))
			return false;
		packet.reserve(at + total + 64);
		for (size_t p = 0; p < total;) {
			if (total - p < size_t(lengthBytes))
				return false;
			size_t size = 0;
			for (int i = 0; i < lengthBytes; ++i)
				size = size << 8 | raw[p++];
			if (size > total - p) {
				blog(LOG_ERROR, "[fast hevc] NAL 길이가 잘못됨");
				return false;
			}
			packet.insert(packet.end(), kStart + 1, kStart + 4);
			packet.insert(packet.end(), raw.begin() + ptrdiff_t(p), raw.begin() + ptrdiff_t(p + size));
			p += size;
		}
		return true;
	}

	bool encode(const encoder_frame *frame, encoder_packet *out, bool *received)
	{
		if (!put(frame))
			return false;
		Cf<CMSampleBufferRef> buffer;
		{
			std::lock_guard lock(mutex);
			if (failed)
				return false;
			if (ready.empty())
				return true;
			buffer.ref = ready.front();
			ready.pop_front();
		}
		bool key = false;
		if (!read(buffer.ref, key))
			return false;
		// 넣을 때의 pts 그대로 (시간 단위가 다르면 되돌린다)
		const CMTime pts = CMTimeConvertScale(CMSampleBufferGetPresentationTimeStamp(buffer.ref), int32_t(fpsNum), kCMTimeRoundingMethod_RoundHalfAwayFromZero);
		out->type = OBS_ENCODER_VIDEO;
		out->pts = out->dts = pts.value;
		out->data = packet.data();
		out->size = packet.size();
		out->keyframe = key;
		*received = true;
		return true;
	}

	std::vector<uint8_t> raw;
};

bool hardwareAvailable()
{
	const void *k[] = {kVTVideoEncoderSpecification_RequireHardwareAcceleratedVideoEncoder}, *v[] = {kCFBooleanTrue};
	Cf<CFDictionaryRef> spec(CFDictionaryCreate(nullptr, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
	VTCompressionSessionRef s = nullptr;
	const bool ok = VTCompressionSessionCreate(nullptr, 3840, 2160, kCMVideoCodecType_HEVC, spec.ref, nullptr, nullptr, nullptr, nullptr, &s) == noErr && s;
	if (s) {
		VTCompressionSessionInvalidate(s);
		CFRelease(s);
	}
	return ok;
}

} // namespace

void registerEncoder()
{
	if (!hardwareAvailable()) {
		blog(LOG_INFO, "[fast hevc] 하드웨어 HEVC 인코더가 없음");
		return;
	}
	obs_encoder_info info = {};
	info.id = kId;
	info.type = OBS_ENCODER_VIDEO;
	info.codec = "hevc";
	info.get_name = [](void *) -> const char * { return "GOYO HEVC (Fast)"; };
	info.create = [](obs_data_t *settings, obs_encoder_t *self) -> void * {
		auto *e = new Encoder();
		e->self = self;
		if (e->open(settings))
			return e;
		delete e;
		return nullptr;
	};
	info.destroy = [](void *data) { delete static_cast<Encoder *>(data); };
	info.encode = [](void *data, encoder_frame *frame, encoder_packet *packet, bool *received) {
		return static_cast<Encoder *>(data)->encode(frame, packet, received);
	};
	info.get_defaults = [](obs_data_t *s) {
		obs_data_set_default_string(s, "rate_control", "CRF");
		obs_data_set_default_int(s, "quality", 50);
		obs_data_set_default_int(s, "bitrate", 45000);
		obs_data_set_default_int(s, "keyint_sec", 2);
	};
	info.get_extra_data = [](void *data, uint8_t **extra, size_t *size) {
		auto *e = static_cast<Encoder *>(data);
		*extra = e->header.data();
		*size = e->header.size();
		return true;
	};
	info.get_video_info = [](void *, video_scale_info *v) { v->format = VIDEO_FORMAT_NV12; };
	obs_register_encoder(&info);
}

} // namespace goyo::core::fasthevc
