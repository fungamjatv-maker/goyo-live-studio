// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Input.h"

namespace goyo::core {

Input::Input(int number, std::string name, Kind kind, obs_source_t *source)
	: number_(number),
	  name_(std::move(name)),
	  kind_(kind),
	  source_(source)
{
	// vMix처럼 모든 입력은 항상 "보이는" 상태로 두어 프리뷰·썸네일에서 바로 재생되게 한다.
	if (source_)
		obs_source_inc_showing(source_);
}

Input::~Input()
{
	if (source_) {
		obs_source_dec_showing(source_);
		// 이름 있는(공개) 소스이므로 목록에서 빠지도록 remove 후 참조 해제 (OBSSourceAutoRelease)
		obs_source_remove(source_);
	}
}

std::unique_ptr<Input> Input::createColor(int number, const std::string &name, uint32_t color)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "color", color);
	obs_data_set_int(settings, "width", 1920);
	obs_data_set_int(settings, "height", 1080);

	obs_source_t *source = obs_source_create("color_source_v3", name.c_str(), settings, nullptr);
	if (!source)
		return nullptr;
	return std::unique_ptr<Input>(new Input(number, name, Kind::Color, source));
}

std::unique_ptr<Input> Input::createMedia(int number, const std::string &name, const std::string &path, bool loop)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", true);
	obs_data_set_string(settings, "local_file", path.c_str());
	obs_data_set_bool(settings, "looping", loop);
	// vMix처럼 프로그램에 올라갈 때 처음부터 다시 재생하지 않는다
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);

	obs_source_t *source = obs_source_create("ffmpeg_source", name.c_str(), settings, nullptr);
	if (!source)
		return nullptr;
	return std::unique_ptr<Input>(new Input(number, name, Kind::Media, source));
}

void Input::setPaused(bool paused)
{
	if (isMedia())
		obs_source_media_play_pause(source_, paused);
}

bool Input::isPaused() const
{
	return isMedia() && obs_source_media_get_state(source_) == OBS_MEDIA_STATE_PAUSED;
}

int64_t Input::mediaTimeMs() const
{
	return isMedia() ? obs_source_media_get_time(source_) : 0;
}

int64_t Input::mediaDurationMs() const
{
	return isMedia() ? obs_source_media_get_duration(source_) : 0;
}

float Input::volume() const
{
	return obs_source_get_volume(source_);
}

void Input::setVolume(float mul)
{
	obs_source_set_volume(source_, mul);
}

bool Input::isMuted() const
{
	return obs_source_muted(source_);
}

void Input::setMuted(bool muted)
{
	obs_source_set_muted(source_, muted);
}

bool Input::hasAudio() const
{
	return (obs_source_get_output_flags(source_) & OBS_SOURCE_AUDIO) != 0;
}

} // namespace goyo::core
