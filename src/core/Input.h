// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 입력(Input) 하나 = OBS 장면(scene) 하나.
// 장면 안에 내용 소스(카메라, 미디어, 타이틀 등) 하나를 캔버스에 맞춰 넣는다.
// 장면과 내용 소스는 모두 비공개(private) 소스라 OBS 소스 목록·이름 중복 규칙과 무관하다.
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include <obs.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace goyo::core {

class Input {
public:
	// 입력 종류 (프로젝트 파일에 문자열로 저장됨: kindKey)
	enum class Kind { Camera, Screen, Media, Image, Title, Srt, Color };
	// vMix식 입력 분류 색 (입력 창 왼쪽 위 색 탭). None = 분류 없음 (회색 "전체" 탭에서만 보임)
	enum class ColorTag { None, Red, Green, Orange, Purple, Aqua, Blue };
	static constexpr int kColorTagCount = 7;
	// 프로젝트 파일에 저장하는 문자열 ("", "red", ...)
	static const char *colorTagKey(ColorTag tag);
	static ColorTag colorTagFromKey(const char *key);

	// 종류별 OBS 소스 ID와 기본 설정
	static const char *sourceIdFor(Kind kind);
	static const char *kindKey(Kind kind);
	static bool kindFromKey(const char *key, Kind &kind);
	// 새 입력을 만들 때 쓰는 기본 설정 (호출자가 해제)
	static obs_data_t *defaultSettings(Kind kind);

	// 입력 생성. settings는 참조만 하고 소유하지 않는다 (nullptr이면 기본 설정)
	static std::unique_ptr<Input> create(int number, const std::string &name, Kind kind, obs_data_t *settings);

	~Input();
	Input(const Input &) = delete;
	Input &operator=(const Input &) = delete;

	// vMix처럼 번호 = 목록 위치 (Studio가 삭제·순서 변경 때 다시 매김)
	int number() const { return number_; }
	void setNumber(int number) { number_ = number; }
	const std::string &name() const { return name_; }
	void setName(const std::string &name);
	Kind kind() const { return kind_; }
	ColorTag colorTag() const { return colorTag_; }
	void setColorTag(ColorTag tag) { colorTag_ = tag; }
	bool isFavorite() const { return favorite_; }
	void setFavorite(bool favorite) { favorite_ = favorite; }

	// 장면 소스: 프리뷰·프로그램·오버레이·썸네일이 그리는 대상 (빌린 포인터)
	obs_source_t *source() const { return obs_scene_get_source(scene_); }
	// 내용 소스: 설정·오디오·미디어 제어 대상 (빌린 포인터)
	obs_source_t *content() const { return content_.Get(); }

	// 내용 소스 설정 (호출자가 해제)
	obs_data_t *settings() const;
	void updateSettings(obs_data_t *settings);
	// 설정을 통째로 되돌린다 (속성 창 취소)
	void resetSettings(obs_data_t *settings);
	// 내용 소스의 속성 목록 (호출자가 obs_properties_destroy). 속성 창이 사용
	obs_properties_t *properties() const;

	bool isMedia() const;
	void setPaused(bool paused);
	bool isPaused() const;
	void restart();
	// 미디어 파일 반복 재생 (로컬 미디어 입력만)
	bool canLoop() const;
	bool isLooping() const;
	void setLooping(bool loop);
	void seekMs(int64_t ms);
	int64_t mediaTimeMs() const;
	int64_t mediaDurationMs() const;

	// 0.0 ~ 1.0 (선형 배율)
	float volume() const;
	void setVolume(float mul);
	bool isMuted() const;
	void setMuted(bool muted);
	// 오디오가 있는 입력인지 (색상·이미지 등은 false)
	bool hasAudio() const;

private:
	Input(int number, std::string name, Kind kind, obs_source_t *content);
	void placeContent();

	int number_;
	std::string name_;
	Kind kind_;
	bool favorite_ = false;
	ColorTag colorTag_ = ColorTag::None;
	OBSSourceAutoRelease content_; // 생성 시 받은 참조 1개를 소유
	obs_scene_t *scene_ = nullptr;  // 소유 (소멸자에서 obs_scene_release)
	obs_sceneitem_t *item_ = nullptr; // 장면이 소유 (빌린 포인터)
};

} // namespace goyo::core
