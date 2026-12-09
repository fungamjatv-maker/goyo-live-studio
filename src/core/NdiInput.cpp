// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/NdiInput.h"

#include "core/NdiOutput.h"

#include <cstddef> // NDI 헤더가 NULL을 쓴다
#include <Processing.NDI.Lib.h>
#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <deque>

namespace goyo::core::ndi {

namespace {

constexpr uint64_t kSecond = 1000000000ULL;
constexpr const char *kReceiverName = "GOYO LIVE STUDIO";

const NDIlib_v6 *library()
{
	std::string error;
	return loadRuntime(error) ? static_cast<const NDIlib_v6 *>(runtime()) : nullptr;
}

std::mutex g_findMutex; // find_get_current_sources는 한 번에 한 스레드만
NDIlib_find_instance_t g_finder = nullptr;

// 보낸 쪽 시각(UTC, 100 ns)을 우리 시계로 옮긴다.
// 도착이 가장 빨랐던 때의 차이를 기준으로 삼아 네트워크의 들쭉날쭉함을 없애고, 두 시계가 벌어지는 만큼만 천천히 따라간다
class ClockMap {
public:
	void reset() { *this = ClockMap(); }

	uint64_t map(int64_t stamp, uint64_t arrival)
	{
		if (stamp == NDIlib_recv_timestamp_undefined || stamp <= 0)
			return arrival + kDelayNs; // 아주 오래된 송신기
		const int64_t sent = stamp * 100, diff = int64_t(arrival) - sent;
		if (!set_ || std::llabs(diff - offset_) > kJumpNs * 5) { // 처음이거나 보낸 쪽 시각이 바뀌었다
			set_ = true;
			offset_ = before_ = now_ = diff;
			started_ = window_ = last_ = arrival;
		}
		if (arrival - window_ > 2 * kSecond) {
			before_ = now_;
			now_ = diff;
			window_ = arrival;
		}
		now_ = std::min(now_, diff);
		const int64_t goal = std::min(before_, now_), gap = goal - offset_;
		if (std::llabs(gap) > kJumpNs || arrival - started_ < kSecond) {
			offset_ = goal;
		} else {
			const int64_t step = int64_t(arrival - last_) / 2000; // 1초에 0.5 ms까지
			offset_ += std::clamp(gap, -step, step);
		}
		last_ = arrival;
		return uint64_t(sent + offset_) + kDelayNs;
	}

	// 접속 직후에는 밀린 것이 몰려와 시각이 맞지 않는다
	bool settled() const { return !set_ || last_ - started_ >= kSecond; }

private:
	static constexpr int64_t kJumpNs = 200000000;
	static constexpr uint64_t kDelayNs = 40000000; // 이만큼 늦게 와도 소리가 모자라지 않는다
	bool set_ = false;
	int64_t offset_ = 0, before_ = 0, now_ = 0;
	uint64_t started_ = 0, window_ = 0, last_ = 0;
};

// 소리를 끊김 없이 이으면서 화면과 같은 시각에 맞춘다. 벌어지면 0.1% 안에서 늘이고 줄인다 (귀에 들리지 않는다)
class AudioClock {
public:
	~AudioClock() { reset(); }
	void reset()
	{
		swr_free(&swr_);
		rate_ = channels_ = 0;
	}

	void output(obs_source_t *source, const NDIlib_audio_frame_v3_t &a, uint64_t ts)
	{
		if (!a.p_data || a.no_samples <= 0 || a.sample_rate <= 0 || a.no_channels <= 0 ||
		    a.FourCC != NDIlib_FourCC_audio_type_FLTP)
			return;
		const int channels = std::min(a.no_channels, 2); // 채널이 많으면 앞의 두 개 (NDI에는 채널 배치 정보가 없다)
		if ((!swr_ || a.sample_rate != rate_ || channels != channels_) && !open(a.sample_rate, channels))
			return;
		const double delay = double(swr_get_delay(swr_, kSecond));
		double error = double(int64_t(ts)) - (double(base_) + double(pos_) * double(kSecond) / rate_ + delay);
		if (!started_ || std::abs(error) > 60e6 || std::abs(error_) > 15e6) { // 처음이거나 소리가 끊겼다 다시 왔다
			if (started_)
				blog(LOG_INFO, "[ndi] '%s' 소리 시각 다시 맞춤 (%+.0f ms)", obs_source_get_name(source), error / 1e6);
			started_ = true;
			base_ = ts - uint64_t(delay);
			pos_ = 0;
			error = error_ = 0.0;
		}
		error_ += (error - error_) * std::min(1.0, double(a.no_samples) / rate_); // 약 1초 평균
		const double speed = std::clamp(error_ / 10e9, -0.001, 0.001);		  // 10초에 걸쳐 맞춘다
		swr_set_compensation(swr_, int(speed * rate_ * 10), rate_ * 10);

		const uint8_t *in[2] = {};
		for (int i = 0; i < channels; ++i)
			in[i] = a.p_data + size_t(i) * size_t(a.channel_stride_in_bytes);
		const int room = a.no_samples + a.no_samples / 100 + 256;
		uint8_t *out[2] = {};
		for (int i = 0; i < channels; ++i) {
			buffer_[i].resize(size_t(room));
			out[i] = reinterpret_cast<uint8_t *>(buffer_[i].data());
		}
		const int got = swr_convert(swr_, out, room, in, a.no_samples);
		if (got <= 0)
			return;
		obs_source_audio o = {};
		for (int i = 0; i < channels; ++i)
			o.data[i] = out[i];
		o.frames = uint32_t(got);
		o.speakers = channels == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
		o.format = AUDIO_FORMAT_FLOAT_PLANAR;
		o.samples_per_sec = uint32_t(rate_);
		o.timestamp = base_ + uint64_t(double(pos_) * double(kSecond) / rate_);
		pos_ += uint64_t(got);
		o.timestamp += kLateNs;
		// 늦게 와서 이미 소리가 모자랐으면, 그대로 이어 붙이면 libobs 안에서 밀린 채 굳는다.
		// libobs가 새로 자리를 잡도록 조금 비웠다가 잇는다 (70 ms 넘게 떨어져야 새로 잡는다)
		if (o.timestamp < os_gettime_ns() && !starved_) {
			starved_ = true;
			blog(LOG_INFO, "[ndi] '%s' 소리가 늦게 도착해 다시 맞춤", obs_source_get_name(source));
		}
		if (starved_ && (o.timestamp < end_ + 80000000 || o.timestamp < os_gettime_ns()))
			return;
		starved_ = false;
		end_ = o.timestamp + uint64_t(got) * kSecond / uint64_t(rate_);
		obs_source_output_audio(source, &o);
	}

private:
	bool open(int rate, int channels)
	{
		reset();
		AVChannelLayout layout;
		av_channel_layout_default(&layout, channels);
		if (swr_alloc_set_opts2(&swr_, &layout, AV_SAMPLE_FMT_FLTP, rate, &layout, AV_SAMPLE_FMT_FLTP, rate, 0, nullptr) < 0)
			return false;
		av_opt_set_int(swr_, "flags", SWR_FLAG_RESAMPLE, 0); // 속도가 같아도 늘이고 줄일 수 있게
		if (swr_init(swr_) < 0) {
			swr_free(&swr_);
			return false;
		}
		rate_ = rate;
		channels_ = channels;
		started_ = false;
		return true;
	}

	static constexpr uint64_t kLateNs = 10000000; // 화면이 다음 방송 프레임까지 기다리는 만큼 (잰 값 D-098)
	uint64_t end_ = 0; // 마지막으로 넘긴 소리의 끝
	bool starved_ = false;
	SwrContext *swr_ = nullptr;
	int rate_ = 0, channels_ = 0;
	bool started_ = false;
	uint64_t base_ = 0, pos_ = 0;
	double error_ = 0.0;
	std::vector<float> buffer_[2];
};

// ---- 입력 하나 ----
struct Receiver {
	struct Config {
		std::string name;
		bool low = false, audioOnly = false;
		bool operator==(const Config &) const = default;
	};

	obs_source_t *source = nullptr;
	std::thread thread;
	std::atomic<bool> stop{false};
	std::atomic<int> tally{0}; // 1 = 방송 중, 2 = 준비 중
	std::mutex mutex;
	Config want;

	// 아래는 받는 스레드 전용
	const NDIlib_v6 *lib = nullptr;
	NDIlib_recv_instance_t recv = nullptr;
	ClockMap clock;
	AudioClock sound;
	struct Waiting {
		NDIlib_video_frame_v2_t frame;
		uint64_t ts;
	};
	std::deque<Waiting> waiting; // 보일 때를 기다리는 화면
	uint64_t checked = 0;
	int64_t shift = 0;  // 화면을 넘기는 때를 옮긴 양 (반 프레임 안)
	uint64_t even = 0;  // 고르게 다듬은 마지막 화면 시각
	Config now;
	bool connected = false;
	int sentTally = 0;
	int width = 0, height = 0;

	void setWant(obs_data_t *s)
	{
		std::lock_guard lock(mutex);
		want = {obs_data_get_string(s, kSourceName), obs_data_get_bool(s, kLowBandwidth), obs_data_get_bool(s, kAudioOnly)};
	}

	// 보낸 쪽과 방송의 프레임 속도가 같으면, 넘기는 때가 방송 프레임이 시작하는 때와 겹치지 않게 한다.
	// 겹치면 조금만 흔들려도 한 프레임은 건너뛰고 한 프레임은 두 번 보인다
	uint64_t showAt(const NDIlib_video_frame_v2_t &v, uint64_t ts)
	{
		if (v.frame_rate_N > 0 && v.frame_rate_D > 0) { // 보낸 시각의 흔들림을 고르게
			const uint64_t step = kSecond * uint64_t(v.frame_rate_D) / uint64_t(v.frame_rate_N);
			const int64_t gap = int64_t(ts) - int64_t(even + step);
			even = std::llabs(gap) > int64_t(step) * 3 / 2 ? ts : uint64_t(int64_t(even + step) + gap / 16);
			ts = even;
		}
		obs_video_info ovi = {};
		const uint64_t tick = obs_get_video_frame_time();
		if (!tick || !obs_get_video_info(&ovi) || !ovi.fps_num || v.frame_rate_N <= 0 || v.frame_rate_D <= 0 ||
		    uint64_t(v.frame_rate_N) * ovi.fps_den != uint64_t(ovi.fps_num) * uint64_t(v.frame_rate_D)) {
			shift = 0;
			return ts;
		}
		const int64_t frame = int64_t(kSecond * ovi.fps_den / ovi.fps_num), margin = frame / 6;
		// 경계 바로 뒤면 조금 더 뒤로, 바로 앞이면 조금 더 앞으로 비켜 같은 방송 프레임에 보이게 둔다.
		// 두 시계가 계속 벌어져 반 프레임을 넘으면 그때 한 번만 한 프레임을 건너뛰거나 되풀이한다
		const int64_t phase = ((int64_t(ts + uint64_t(shift) - tick) % frame) + frame) % frame;
		if (phase < margin)
			shift += frame / 4;
		else if (phase > frame - margin)
			shift -= frame / 4;
		if (shift > frame / 2)
			shift -= frame;
		else if (shift < -frame / 2)
			shift += frame;
		return ts + uint64_t(shift);
	}

	void restart()
	{
		for (Waiting &w : waiting)
			lib->recv_free_video_v2(recv, &w.frame);
		waiting.clear();
		clock.reset();
		sound.reset();
		shift = even = 0;
	}

	void close()
	{
		restart();
		if (recv)
			lib->recv_destroy(recv);
		recv = nullptr;
		connected = false;
		sentTally = width = height = 0;
	}

	void open()
	{
		if (now.name.empty() || !(lib = library()))
			return;
		NDIlib_recv_create_v3_t c;
		c.source_to_connect_to.p_ndi_name = now.name.c_str();
		c.color_format = NDIlib_recv_color_format_UYVY_BGRA; // 투명한 화면은 BGRA로 온다
		c.bandwidth = now.audioOnly ? NDIlib_recv_bandwidth_audio_only
			      : now.low	    ? NDIlib_recv_bandwidth_lowest
					    : NDIlib_recv_bandwidth_highest;
		c.allow_video_fields = false; // 인터레이스는 NDI가 풀어 준다
		c.p_ndi_recv_name = kReceiverName;
		recv = lib->recv_create_v3(&c);
		if (!recv) {
			blog(LOG_WARNING, "[ndi] 받기를 시작하지 못함: '%s'", now.name.c_str());
			return;
		}
		blog(LOG_INFO, "[ndi] 받기 시작: '%s'%s", now.name.c_str(), now.audioOnly ? " (소리만)" : now.low ? " (작은 화면)" : "");
	}

	void video(const NDIlib_video_frame_v2_t &v, uint64_t ts)
	{
		if (v.p_data) {
			obs_source_frame f = {};
			f.data[0] = v.p_data;
			f.width = uint32_t(v.xres);
			f.height = uint32_t(v.yres);
			f.timestamp = ts;
			bool known = true;
			switch (v.FourCC) {
			case NDIlib_FourCC_video_type_UYVY:
				f.format = VIDEO_FORMAT_UYVY;
				f.linesize[0] = uint32_t(v.line_stride_in_bytes ? v.line_stride_in_bytes : v.xres * 2);
				// NDI는 SD · HD · 4K 모두 Rec.709 제한 범위로 푼다 (SDK로 확인, D-098)
				video_format_get_parameters_for_format(VIDEO_CS_709, VIDEO_RANGE_PARTIAL, f.format,
								       f.color_matrix, f.color_range_min, f.color_range_max);
				break;
			case NDIlib_FourCC_video_type_BGRA:
			case NDIlib_FourCC_video_type_BGRX:
				f.format = v.FourCC == NDIlib_FourCC_video_type_BGRA ? VIDEO_FORMAT_BGRA : VIDEO_FORMAT_BGRX;
				f.linesize[0] = uint32_t(v.line_stride_in_bytes ? v.line_stride_in_bytes : v.xres * 4);
				f.full_range = true;
				break;
			default:
				known = false;
			}
			if (known)
				obs_source_output_video(source, &f);
			if (v.xres != width || v.yres != height) {
				width = v.xres, height = v.yres;
				blog(LOG_INFO, "[ndi] '%s' %dx%d %.2f fps%s%s", now.name.c_str(), width, height,
				     v.frame_rate_D ? double(v.frame_rate_N) / v.frame_rate_D : 0.0,
				     f.format == VIDEO_FORMAT_BGRA ? " 투명" : "", known ? "" : " (모르는 형식)");
			}
		}
	}

	void status()
	{
		const bool on = lib->recv_get_no_connections(recv) > 0;
		if (on != connected) {
			connected = on;
			blog(on ? LOG_INFO : LOG_WARNING, "[ndi] '%s' %s", now.name.c_str(), on ? "연결됨" : "연결 끊김 (다시 나타나기를 기다림)");
			if (!on)
				restart();
		}
		if (const int t = tally.load(); t != sentTally) {
			sentTally = t;
			const NDIlib_tally_t send((t & 1) != 0, (t & 2) != 0);
			lib->recv_set_tally(recv, &send);
		}
	}

	void run()
	{
		while (!stop.load()) {
			{
				std::unique_lock lock(mutex);
				if (!(want == now)) {
					now = want;
					lock.unlock();
					close();
					obs_source_output_video(source, nullptr); // 앞의 화면을 지운다
					open();
				}
			}
			if (!recv) {
				os_sleep_ms(50);
				continue;
			}
			// 화면은 정한 때에 libobs로 넘긴다 (받은 순간이 들쭉날쭉해도 소리와의 간격이 같다)
			uint64_t t = os_gettime_ns();
			while (!waiting.empty() && waiting.front().ts <= t + 500000) {
				video(waiting.front().frame, waiting.front().ts);
				lib->recv_free_video_v2(recv, &waiting.front().frame);
				waiting.pop_front();
			}
			uint32_t wait = 50;
			if (!waiting.empty())
				wait = uint32_t(std::min<uint64_t>(wait, (waiting.front().ts - t) / 1000000));
			NDIlib_video_frame_v2_t v;
			NDIlib_audio_frame_v3_t a;
			const NDIlib_frame_type_e type = lib->recv_capture_v3(recv, &v, &a, nullptr, wait);
			t = os_gettime_ns();
			if (type == NDIlib_frame_type_video) {
				waiting.push_back({v, showAt(v, clock.map(v.timestamp, t))});
				if (waiting.size() > 8) { // 시각이 이상한 송신기: 쌓지 않는다
					lib->recv_free_video_v2(recv, &waiting.front().frame);
					waiting.pop_front();
				}
			} else if (type == NDIlib_frame_type_audio) {
				const uint64_t ts = clock.map(a.timestamp, t);
				if (clock.settled())
					sound.output(source, a, ts);
				lib->recv_free_audio_v3(recv, &a);
			}
			if (t - checked > kSecond / 10) {
				checked = t;
				status();
			}
		}
		close();
	}
};

obs_properties_t *properties(void *data)
{
	obs_properties_t *p = obs_properties_create();
	obs_property_t *list =
		obs_properties_add_list(p, kSourceName, "Source", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	std::vector<std::string> names = sourceNames();
	if (auto *self = static_cast<Receiver *>(data)) { // 지금 꺼져 있는 것도 목록에 남긴다
		std::lock_guard lock(self->mutex);
		if (!self->want.name.empty() && std::find(names.begin(), names.end(), self->want.name) == names.end())
			names.insert(names.begin(), self->want.name);
	}
	for (const std::string &n : names)
		obs_property_list_add_string(list, n.c_str(), n.c_str());
	obs_properties_add_bool(p, kLowBandwidth, "Low Bandwidth Mode");
	obs_properties_add_bool(p, kAudioOnly, "Audio Only");
	return p;
}

} // namespace

void registerInput()
{
	static bool registered = false;
	if (registered)
		return;
	registered = true;
	obs_source_info info = {};
	info.id = kInputId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = [](void *) -> const char * { return "NDI"; };
	info.create = [](obs_data_t *settings, obs_source_t *source) -> void * {
		auto *self = new Receiver;
		self->source = source;
		self->setWant(settings);
		// 넘기는 때를 우리가 맞추므로 libobs는 쌓지 않고 바로 보여 준다 (쌓으면 시작할 때 밀린 만큼 계속 늦다).
		// 소리 맞춤의 Auto도 카메라와 같은 값이 된다 (D-095)
		obs_source_set_async_unbuffered(source, true);
		sourceNames(); // 나중에 설정 창을 열 때 목록이 있도록 찾기를 시작해 둔다
		self->thread = std::thread([self]() {
			os_set_thread_name("goyo-ndi-input");
			self->run();
		});
		return self;
	};
	info.destroy = [](void *data) {
		auto *self = static_cast<Receiver *>(data);
		self->stop.store(true);
		if (self->thread.joinable())
			self->thread.join();
		delete self;
	};
	info.update = [](void *data, obs_data_t *settings) { static_cast<Receiver *>(data)->setWant(settings); };
	info.get_properties = properties;
	info.icon_type = OBS_ICON_TYPE_CAMERA;
	obs_register_source(&info);
}

void closeFinder()
{
	std::lock_guard lock(g_findMutex);
	if (g_finder)
		if (const NDIlib_v6 *lib = library())
			lib->find_destroy(g_finder);
	g_finder = nullptr;
}

std::vector<std::string> sourceNames()
{
	std::vector<std::string> names;
	const NDIlib_v6 *lib = library();
	if (!lib)
		return names;
	std::lock_guard lock(g_findMutex);
	if (!g_finder) {
		const NDIlib_find_create_t c(true, nullptr, nullptr);
		g_finder = lib->find_create_v2(&c);
	}
	if (!g_finder)
		return names;
	uint32_t count = 0;
	const NDIlib_source_t *list = lib->find_get_current_sources(g_finder, &count);
	for (uint32_t i = 0; i < count; ++i)
		if (list[i].p_ndi_name && *list[i].p_ndi_name)
			names.emplace_back(list[i].p_ndi_name);
	std::sort(names.begin(), names.end());
	return names;
}

void setTally(obs_source_t *source, bool program, bool preview)
{
	if (source && std::strcmp(obs_source_get_id(source), kInputId) == 0)
		static_cast<Receiver *>(obs_obj_get_data(source))->tally.store((program ? 1 : 0) | (preview ? 2 : 0));
}

Browser::Browser()
{
	thread_ = std::thread([this]() {
		os_set_thread_name("goyo-ndi-browse");
		run();
	});
}

Browser::~Browser()
{
	stop_.store(true);
	thread_.join();
}

bool Browser::take(std::map<std::string, Picture> &out, uint64_t &version) const
{
	std::lock_guard lock(mutex_);
	if (version == version_)
		return false;
	version = version_;
	out = sources_;
	return true;
}

// 작은 화면(낮은 대역폭)으로 한 장만 받는다
bool Browser::grab(const std::string &name, Picture &picture) const
{
	const NDIlib_v6 *lib = library();
	if (!lib)
		return false;
	NDIlib_recv_create_v3_t c;
	c.source_to_connect_to.p_ndi_name = name.c_str();
	c.color_format = NDIlib_recv_color_format_BGRX_BGRA;
	c.bandwidth = NDIlib_recv_bandwidth_lowest;
	c.allow_video_fields = false;
	c.p_ndi_recv_name = kReceiverName;
	NDIlib_recv_instance_t recv = lib->recv_create_v3(&c);
	if (!recv)
		return false;
	bool ok = false;
	const uint64_t end = os_gettime_ns() + 2 * kSecond;
	while (!ok && !stop_.load() && os_gettime_ns() < end) {
		NDIlib_video_frame_v2_t v;
		if (lib->recv_capture_v3(recv, &v, nullptr, nullptr, 100) != NDIlib_frame_type_video)
			continue;
		if (v.p_data && v.xres > 0 && v.yres > 0 &&
		    (v.FourCC == NDIlib_FourCC_video_type_BGRX || v.FourCC == NDIlib_FourCC_video_type_BGRA)) {
			const size_t line = size_t(v.xres) * 4;
			picture.width = v.xres;
			picture.height = v.yres;
			picture.bgrx.resize(line * size_t(v.yres));
			const size_t stride = v.line_stride_in_bytes ? size_t(v.line_stride_in_bytes) : line;
			for (int y = 0; y < v.yres; ++y)
				std::memcpy(picture.bgrx.data() + size_t(y) * line, v.p_data + size_t(y) * stride, line);
			ok = true;
		}
		lib->recv_free_video_v2(recv, &v);
	}
	lib->recv_destroy(recv);
	return ok;
}

void Browser::run()
{
	std::map<std::string, uint64_t> tried; // 마지막으로 그림을 받아 본 때
	while (!stop_.load()) {
		const std::vector<std::string> names = sourceNames();
		{
			std::lock_guard lock(mutex_);
			for (const std::string &n : names)
				if (sources_.emplace(n, Picture()).second)
					++version_;
			for (auto it = sources_.begin(); it != sources_.end();) {
				if (std::find(names.begin(), names.end(), it->first) != names.end()) {
					++it;
				} else {
					it = sources_.erase(it);
					++version_;
				}
			}
		}
		for (const std::string &n : names) {
			uint64_t &last = tried[n];
			if (stop_.load() || (last && os_gettime_ns() - last < 5 * kSecond))
				continue;
			Picture p;
			const bool ok = grab(n, p);
			last = os_gettime_ns();
			if (!ok)
				continue;
			p.takenNs = last;
			std::lock_guard lock(mutex_);
			if (auto it = sources_.find(n); it != sources_.end()) {
				it->second = std::move(p);
				++version_;
			}
		}
		for (int i = 0; i < 5 && !stop_.load(); ++i)
			os_sleep_ms(100);
	}
}

} // namespace goyo::core::ndi
