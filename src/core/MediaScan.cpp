// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/MediaScan.h"

#include <util/base.h>
#include <util/platform.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <sys/stat.h>

#include <map>
#include <mutex>
#include <thread>

namespace goyo::core::scan {

namespace {

constexpr int kFrames = 12; // 이만큼 풀어 보고 정한다
constexpr uint64_t kLimitNs = 10000000000ULL;

int tooLong(void *param)
{
	return os_gettime_ns() - *static_cast<uint64_t *>(param) > kLimitNs;
}

} // namespace

Type detect(const std::string &file)
{
	struct Media {
		AVFormatContext *format = nullptr;
		AVCodecContext *codec = nullptr;
		AVPacket *packet = av_packet_alloc();
		AVFrame *frame = av_frame_alloc();
		~Media()
		{
			av_frame_free(&frame);
			av_packet_free(&packet);
			avcodec_free_context(&codec);
			avformat_close_input(&format);
		}
	} m;
	uint64_t began = os_gettime_ns();
	m.format = avformat_alloc_context();
	if (!m.format || !m.packet || !m.frame)
		return Type::Unknown;
	m.format->interrupt_callback = {tooLong, &began};
	if (avformat_open_input(&m.format, file.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(m.format, nullptr) < 0)
		return Type::Unknown;
	const AVCodec *decoder = nullptr;
	const int index = av_find_best_stream(m.format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
	if (index < 0)
		return Type::Unknown;
	const AVStream *stream = m.format->streams[index];
	if (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) // 노래 파일의 앨범 그림
		return Type::Unknown;

	int progressive = 0, top = 0, bottom = 0;
	m.codec = decoder ? avcodec_alloc_context3(decoder) : nullptr;
	if (m.codec && avcodec_parameters_to_context(m.codec, stream->codecpar) >= 0 && avcodec_open2(m.codec, decoder, nullptr) >= 0) {
		const auto take = [&]() {
			while (progressive + top + bottom < kFrames && avcodec_receive_frame(m.codec, m.frame) >= 0) {
				if (!(m.frame->flags & AV_FRAME_FLAG_INTERLACED))
					++progressive;
				else if (m.frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST)
					++top;
				else
					++bottom;
				av_frame_unref(m.frame);
			}
			return progressive + top + bottom >= kFrames;
		};
		bool enough = false;
		while (!enough && !tooLong(&began) && av_read_frame(m.format, m.packet) >= 0) {
			if (m.packet->stream_index == index && avcodec_send_packet(m.codec, m.packet) >= 0)
				enough = take();
			av_packet_unref(m.packet);
		}
		if (!enough && avcodec_send_packet(m.codec, nullptr) >= 0) // 아주 짧은 영상
			take();
	}
	if (top + bottom > progressive)
		return top >= bottom ? Type::TopFirst : Type::BottomFirst;
	// 프레임에는 없고 파일 머리에만 적힌 경우 (코덱이 표시를 남기지 않는 파일)
	switch (stream->codecpar->field_order) {
	case AV_FIELD_TT:
	case AV_FIELD_BT: // 나중 글자가 보여 주는 차례
		return Type::TopFirst;
	case AV_FIELD_BB:
	case AV_FIELD_TB:
		return Type::BottomFirst;
	default:
		return progressive || stream->codecpar->field_order == AV_FIELD_PROGRESSIVE ? Type::Progressive : Type::Unknown;
	}
}

std::shared_ptr<std::atomic<Type>> start(const std::string &file)
{
	static std::mutex mutex;
	static std::map<std::string, std::shared_ptr<std::atomic<Type>>> known;

	struct stat st = {};
	if (file.empty() || os_stat(file.c_str(), &st) != 0 || (st.st_mode & S_IFMT) != S_IFREG) // 주소, %04d 그림 묶음
		return std::make_shared<std::atomic<Type>>(Type::Unknown);
	const std::string key = file + "|" + std::to_string(st.st_size) + "|" + std::to_string(st.st_mtime);
	std::lock_guard lock(mutex);
	auto &result = known[key];
	if (!result) {
		result = std::make_shared<std::atomic<Type>>(Type::Pending);
		std::thread([result, file]() { *result = detect(file); }).detach();
	}
	return result;
}

} // namespace goyo::core::scan
