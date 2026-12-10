// SPDX-License-Identifier: GPL-2.0-or-later
// 외부 출력 (7단계, D-028·D-029): 전체화면 출력 설정 + Blackmagic DeckLink 출력 + NDI 출력.
// - 전체화면 출력 창은 UI(ProjectorWindow)가 만든다. 여기서는 어느 화면에 띄울지 설정만 보관한다.
// - DeckLink: OBS 공식 decklink 플러그인의 "decklink_output" 출력을 쓴다. 영상 공급 방식은
//   OBS의 decklink-output-ui 플러그인과 같다: 메인 렌더가 끝날 때(obs_add_main_rendered_callback)
//   프로그램 화면 텍스처를 장치 모드 크기의 BGRA로 그려 스테이지 표면 3개로 읽어 오고,
//   별도 video_output 큐에 넣는다. 소리는 BusAudio::audio() (MASTER와 같은 믹스, 트랙 1)
// - DeckLink 드라이버(Desktop Video)가 없으면 decklink 모듈이 로드되지 않으므로 available()이 false
// - NDI: 우리 출력 goyo_ndi_output (core/NdiOutput). 프로그램 화면 + MASTER 소리를 네트워크로 보낸다
// 모든 공개 함수는 메인 스레드에서 호출한다.
#pragma once

#include "core/MainThread.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class Input;

class ExternalOutputs {
public:
	// 전체화면 출력에 보여 줄 화면 (vMix Fullscreen)
	enum class Source { Output, Preview, MultiView, MultiView2, Input };
	static const char *sourceKey(Source source)
	{
		static constexpr const char *keys[] = {"output", "preview", "multiview", "multiview2", "input"};
		return keys[int(source)];
	}
	static Source sourceFromKey(const std::string &key)
	{
		for (Source s : {Source::Preview, Source::MultiView, Source::MultiView2, Source::Input})
			if (key == sourceKey(s))
				return s;
		return Source::Output;
	}
	// DeckLink · NDI로 내보낼 화면 (D-085). onInput이 꺼져 있으면 본 출력.
	// 켜졌는데 입력이 없으면 지워진 입력: 본 출력으로 바꾸지 않고 검은 화면을 보낸다
	// clean (D-118): 본 출력에서 오버레이 1~8(자막 · 채팅 등)을 뺀 화면 = 출력 채널 0만
	struct From {
		bool onInput = false;
		core::Input *input = nullptr;
		bool clean = false;
		bool operator==(const From &) const = default;
	};
	// 두 번째 DeckLink 출력 (D-118): 예) 1 = 마스터, 2 = 클린을 서로 다른 SDI 단자로
	struct DeckLinkSlot {
		bool enabled = false;
		From from;
		std::string deviceHash, deviceName;
		int64_t modeId = -1;
		std::string modeName;
		int keyer = 0;
		bool operator==(const DeckLinkSlot &) const = default;
	};
	struct Settings {
		// 전체화면 출력
		Source fullscreenSource = Source::Output;
		core::Input *fullscreenInput = nullptr; // Source::Input (Mix 입력 등)
		bool fullscreenEnabled = true;
		std::string screenName; // QScreen::name(). 비면 주 화면이 아닌 첫 화면
		// DeckLink
		bool deckLinkEnabled = false;
		From deckLinkFrom;
		std::string deviceHash, deviceName;
		int64_t modeId = -1;
		std::string modeName;
		int keyer = 0; // 0 끔, 1 외부, 2 내부 (decklink 플러그인 값)
		DeckLinkSlot deckLink2;
		// NDI
		bool ndiEnabled = false;
		From ndiFrom;
		std::string ndiName = "GOYO LIVE STUDIO"; // 받는 쪽에는 "컴퓨터 이름 (ndiName)"으로 보임
	};

	struct DeckLinkMode {
		int64_t id = 0;
		std::string name;
	};
	struct DeckLinkDevice {
		std::string hash, name;
		std::vector<DeckLinkMode> modes; // 지금 프로젝트 fps와 같은 모드만 (플러그인 규칙)
		std::vector<std::pair<int, std::string>> keyers;
	};

	explicit ExternalOutputs(MainThreadPoster post);
	~ExternalOutputs();
	ExternalOutputs(const ExternalOutputs &) = delete;
	ExternalOutputs &operator=(const ExternalOutputs &) = delete;

	const Settings &settings() const { return settings_; }
	// 내보내는 중이면 화면(From)은 바로 바뀐다. 나머지는 다시 시작할 때
	void setSettings(const Settings &settings);
	void forgetInput(const core::Input *input); // 지워지기 직전. nullptr = 모두

	// DeckLink 플러그인이 로드됐는지 (드라이버 설치 여부)
	static bool deckLinkAvailable();
	static std::vector<DeckLinkDevice> deckLinkDevices();

	// 켜 둔 DeckLink 출력(1, 2)을 모두 시작한다. 하나라도 시작하면 true (실패한 쪽은 error에 쓴다)
	bool startDeckLink(std::string &error);
	void stopDeckLink();
	bool deckLinkActive() const { return deckLinkActive_; } // 1, 2 중 하나라도
	bool deckLinkActive(int slot) const { return slot == 0 ? deckLink_ != nullptr : deckLink2_ != nullptr; }
	const std::string &deckLinkError() const { return deckLinkError_; }

	// NDI 런타임이 있는지 (처음 부를 때 찾아 연다)
	static bool ndiAvailable(std::string *error = nullptr);
	bool startNdi(std::string &error);
	void stopNdi();
	bool ndiActive() const { return ndiActive_; }
	const std::string &ndiError() const { return ndiError_; }

	// 상태가 바뀐 뒤 (메인 스레드)
	std::function<void()> onStateChanged;

private:
	struct DeckLink;
	struct Ndi;
	void notify();

	MainThreadPoster post_;
	std::shared_ptr<bool> alive_;
	Settings settings_;
	DeckLinkSlot slot(int index) const; // 0 = 첫 번째 (Settings의 낱 값), 1 = deckLink2
	bool startDeckLinkSlot(int index, std::string &error);
	std::unique_ptr<DeckLink> deckLink_;
	std::unique_ptr<DeckLink> deckLink2_;
	bool deckLinkActive_ = false;
	std::string deckLinkError_;
	std::unique_ptr<Ndi> ndi_;
	bool ndiActive_ = false;
	std::string ndiError_;
};

} // namespace goyo::core
