// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 입력(Input) 하나. 2단계에서는 OBS 소스 하나를 감싼다.
// (3단계에서 "입력 하나 = OBS 장면 하나" 구조로 확장)
#pragma once

#include <obs.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace goyo::core {

class Input {
public:
	enum class Kind { Color, Media, Camera, Other };

	// 단색 입력. color는 0xAABBGGRR (libobs 색상 형식)
	static std::unique_ptr<Input> createColor(int number, const std::string &name, uint32_t color);
	// 미디어 파일 입력
	static std::unique_ptr<Input> createMedia(int number, const std::string &name, const std::string &path,
						  bool loop);

	~Input();
	Input(const Input &) = delete;
	Input &operator=(const Input &) = delete;

	int number() const { return number_; }
	const std::string &name() const { return name_; }
	Kind kind() const { return kind_; }
	// 빌린 포인터 (참조 카운트를 올리지 않음). Input이 살아 있는 동안만 유효
	obs_source_t *source() const { return source_.Get(); }

	bool isMedia() const { return kind_ == Kind::Media; }
	void setPaused(bool paused);
	bool isPaused() const;
	int64_t mediaTimeMs() const;
	int64_t mediaDurationMs() const;

	// 0.0 ~ 1.0 (선형 배율)
	float volume() const;
	void setVolume(float mul);
	bool isMuted() const;
	void setMuted(bool muted);
	// 오디오가 있는 입력인지 (색상 소스 등은 false)
	bool hasAudio() const;

private:
	Input(int number, std::string name, Kind kind, obs_source_t *source);

	int number_;
	std::string name_;
	Kind kind_;
	OBSSourceAutoRelease source_; // 생성 시 받은 참조 1개를 소유
};

} // namespace goyo::core
