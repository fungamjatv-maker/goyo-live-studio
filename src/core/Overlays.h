// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 오버레이 채널 1~8. 각 채널은 libobs 출력 채널 1~8에 연결된 전환(goyo_transition)이다.
// 채널마다 Overlay Settings(효과 · 시간 · 화면 속 화면 · 테두리 · 투명도)가 있다 (D-065)
// libobs는 출력 채널을 번호 순서로 겹쳐 그리므로 오버레이는 프로그램(채널 0) 위에 얹혀
// 프로그램 화면과 송출·녹화에 함께 나간다. 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include <obs.hpp>

#include "core/Transitions.h"

#include <array>
#include <cstdint>
#include <functional>

namespace goyo::core {

class Input;

class Overlays {
public:
	static constexpr int kCount = 8; // vMix 29와 같이 오버레이 8채널
	static constexpr int kFirstChannel = 1; // libobs 출력 채널 번호

	struct Settings {
		bool pip = false; // Picture In Picture: place · border를 쓴다
		TransitionEffect effect = TransitionEffect::Fade;
		int effectMs = 500;
		int durationMs = 0; // 이 시간 뒤 저절로 내린다 (0 = 끔)
		int alpha = 255;
		Placement place;
		Border border;
		Settings() { place.zoom = 0.5f; }
		bool operator==(const Settings &) const = default;
		obs_data_t *save() const; // 호출자가 해제
		static Settings load(obs_data_t *data);
	};

	// mixScene: Mix 입력의 오버레이 (D-083). 출력 채널 대신 이 장면 위에 소리 없이 얹는다
	explicit Overlays(obs_scene_t *mixScene = nullptr);
	~Overlays();

	Overlays(const Overlays &) = delete;
	Overlays &operator=(const Overlays &) = delete;

	// channel: 0 ~ kCount-1. 같은 입력이 이미 떠 있으면 내리고, 아니면 그 입력으로 바꿔 올린다
	void toggle(int channel, Input *input);
	void show(int channel, Input *input, bool animate = true);
	void hide(int channel, bool animate = true);
	Input *input(int channel) const;
	// 이 입력이 떠 있는 채널 번호, 없으면 -1
	int channelOf(const Input *input) const;
	// 입력이 삭제되기 전에 호출
	void forgetInput(Input *input);

	const Settings &settings(int channel) const { return settings_[size_t(channel)]; }
	void setSettings(int channel, const Settings &settings);
	// 시험용: 모든 채널의 효과 시간
	void setDurationMs(int ms);
	// 메인 스레드 타이머: 정한 시간이 지난 오버레이를 내린다
	void tick();

	std::function<void()> onChanged;
	// 이 입력이 오버레이 말고 출력에도 보이는지 (Studio). 보이면 자막의 움직임을 다시 시작하지 않는다
	std::function<bool(const Input *)> isOnOutput;

private:
	void notify();
	// 채널 설정에 맞게 입력을 감싼 장면 (감쌀 필요가 없으면 입력 장면 그대로)
	OBSSource wrap(int channel, Input *input);
	void applyStyle(int channel);
	// 자막이 사라지는 움직임 (D-077): 움직임이 끝날 때까지 채널에 남겨 둔다
	void finishLeaving(int channel);
	bool shownElsewhere(int channel, const Input *input) const;

	std::array<OBSSourceAutoRelease, kCount> transitions_;
	obs_scene_t *mixScene_ = nullptr; // 빌린 포인터
	struct MixView {
		OBSSourceAutoRelease view;
		obs_sceneitem_t *item = nullptr; // mixScene_이 소유
	};
	std::array<MixView, kCount> mixViews_;
	std::array<Input *, kCount> inputs_{};
	std::array<Settings, kCount> settings_;
	std::array<uint64_t, kCount> startedNs_{};
	struct Leaving {
		Input *input = nullptr;
		uint64_t untilNs = 0;
	};
	std::array<Leaving, kCount> leaving_;
	struct Wrapper {
		OBSSource scene, view, look;
		obs_sceneitem_t *item = nullptr; // scene이 소유
	};
	std::array<Wrapper, kCount> wrappers_;
};

} // namespace goyo::core
