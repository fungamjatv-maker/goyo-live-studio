// SPDX-License-Identifier: GPL-2.0-or-later
// 작업 중인 제작(프로젝트) 상태: 입력 목록 + 스위처 + 오버레이 채널.
// libobs가 시작된 뒤 만들고, obs_shutdown 전에 파괴해야 한다.
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include "core/AudioMixer.h"
#include "core/Countdown.h"
#include "core/ExternalOutputs.h"
#include "core/Input.h"
#include "core/Macros.h"
#include "core/MainThread.h"
#include "core/MultiView.h"
#include "core/Outputs.h"
#include "core/Overlays.h"
#include "core/Playlist.h"
#include "core/Switcher.h"
#include "core/Triggers.h"
#include "core/VerticalCanvas.h"

#include <util/platform.h>

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class Studio {
public:
	static constexpr int kMaxQuickInputs = 8; // 전환 패널 번호 버튼 수
	static constexpr const char *kProjectExtension = "goyo";

	explicit Studio(MainThreadPoster post);
	~Studio();

	Studio(const Studio &) = delete;
	Studio &operator=(const Studio &) = delete;

	// 새 입력을 목록 끝(다음 번호)에 만든다. settings가 nullptr이면 종류별 기본 설정
	Input *createInput(Input::Kind kind, const std::string &name, obs_data_t *settings = nullptr);
	Input *addInput(std::unique_ptr<Input> input);
	// 스위처·오버레이에서 뗀 뒤 해제한다. UI는 onInputsChanged 전에 이 입력을 쓰는 화면을 정리해야 하므로
	// onInputRemoving이 먼저 호출된다
	void removeInput(Input *input);
	void renameInput(Input *input, const std::string &name);
	// 입력 순서 변경 (vMix처럼 번호 = 위치이므로 번호도 다시 매겨진다). index는 0부터
	void moveInput(Input *input, int index);
	void setFavorite(Input *input, bool favorite);
	// 개별 녹화(ISO) 대상 켜기·끄기, 고른 입력 모두 개별 녹화 시작 (D-048). 멈추기는 outputs().stopIso()
	void setIso(Input *input, bool iso);
	bool startIsoRecording(std::string &error);
	// vMix식 분류 색 지정 (입력 창 색 탭)
	void setColorTag(Input *input, Input::ColorTag tag);
	// vMix "Input Categories": 분류 색마다 사용자가 붙이는 이름 (빈 문자열 = 이름 없음, 색만 표시)
	// 사용자 분류(7번부터)는 켠 것만 쓰고 색도 정한다. [0]은 전체 탭의 이름
	struct Category {
		std::string label;
		uint32_t colour = 0x000000; // 0xRRGGBB, 사용자 분류만
		bool on = false;            // 사용자 분류만
		bool operator==(const Category &) const = default;
	};
	using Categories = std::array<Category, Input::kColorTagCount>;
	const Categories &categories() const { return categories_; }
	// 끈 사용자 분류의 입력은 분류 없음으로 바뀐다
	void setCategories(const Categories &categories);
	bool categoryUsed(Input::ColorTag tag) const
	{
		return int(tag) < Input::kBuiltInTags || categories_[size_t(tag)].on;
	}

	// 새로 만드는 입력의 기본값 (앱 설정, vMix Settings > Audio). 프로젝트를 열 때는 쓰지 않는다
	struct InputDefaults {
		uint32_t buses = Input::BusMaster;
		bool autoMix = true; // 끄면 화면에 없어도 소리가 나는 입력으로 시작
		bool soloPfl = false;
		int delayMs = 0;
	};
	void setInputDefaults(const InputDefaults &d) { defaults_ = d; }
	// ---- 화면 처리 (vMix Input Settings, D-064) ----
	void setInputLook(Input *input, const Look &look);
	void setInputKey(Input *input, Input *key);
	void setInputPosition(Input *input, const Placement &p);
	bool setInputLayer(Input *input, int i, const Layer &layer);
	void setInputOptions(Input *input, const InputOptions &options);
	// 내용 소스의 설정 몇 가지만 바꾼다 (나머지는 그대로)
	void changeSettings(Input *input, obs_data_t *change);
	// 타일 누르기 · GO 단추의 동작 ("preview" · "transition" · "cut" · "quickplay" · "none")
	void runInputAction(Input *input, const std::string &action);
	// vMix Basic: 입력을 누르면 프리뷰를 거치지 않고 출력으로
	void setDirectMode(bool on) { direct_ = on; }
	void setInputTriggers(Input *input, std::vector<Triggers::Trigger> triggers);
	// vMix Copy From: 고른 설정만 복사
	void copyInputSettings(const Input *from, Input *to, bool triggers, bool layers, bool colour, bool effects);
	// vMix Create Virtual Input: 같은 화면을 쓰는 새 입력 (설정도 복사)
	Input *createVirtual(Input *of);
	// ---- Mix 입력 (vMix Mix, D-083) ----
	int mixCount() const;
	// vMix 번호: 본 출력이 1, 첫 Mix 입력이 2. Mix가 아니면 0
	int mixNumber(const Input *mix) const;
	// 1 = 본 출력(mix는 nullptr). 없는 번호면 nullptr
	Switcher *mixByNumber(int number, Input **mix = nullptr) const;
	void setMixTransition(Input *mix, const Switcher::Slot &slot);
	void setMixOutputOnly(Input *mix, bool on);
	// 오버레이 채널 설정은 본 출력과 같은 것을 쓴다
	Overlays *mixOverlays(Input *mix);
	// Mix의 프리뷰 · 출력 · 전환이 바뀐 뒤
	std::function<void()> onMixChanged;
	// 화면 처리·트리거가 바뀐 뒤 (저장 안 됨 표시용)
	std::function<void()> onInputEdited;
	// 메인 스레드 타이머 (50 ms): 매크로·트리거·자동 재생
	void tick();
	Triggers &triggers() { return *triggers_; }
	// 자막의 카운트다운 (D-077)
	Countdown &countdown() { return countdown_; }
	// 자막 글자 묶음 (vMix Title Presets, D-078). index는 0부터, 없는 번호면 false. step은 끝에서 처음으로 돈다
	bool selectTitlePreset(Input *input, int index);
	bool stepTitlePreset(Input *input, int by);
	// vMix Stinger 1~8: 영상 입력의 파일과 화면이 바뀌는 때 (Overlay Settings, D-065)
	Input *stingerInput(int i) const { return stingerInputs_[size_t(i)]; }
	void setStinger(int i, Input *input, int cutPointMs);
	void syncStingers();
	// ---- 오디오 (vMix식 믹서, D-024) ----
	void setInputVolume(Input *input, float mul);
	void setInputMuted(Input *input, bool muted);
	void setInputBalance(Input *input, float balance);
	// 오디오 설정 창 (채널·채널 믹서·게인·자동 게인·지연·버스 믹서·헤드폰·믹서에 보이기·PFL, D-055)
	void setInputAudioOptions(Input *input, const AudioOptions &options);
	// 좌우 따로일 때 믹서 스트립의 L·R 페이더 (= 채널 믹서 볼륨)
	void setInputChannelGain(Input *input, int ch, float mul);
	void setInputAfv(Input *input, bool afv);
	void setInputBus(Input *input, uint32_t bus, bool on);
	void setInputSolo(Input *input, bool solo);
	void setMasterVolume(float mul);
	void setMasterMuted(bool muted);
	// BUS A ~ D 볼륨 (bus 1 = A …). 프로젝트에 저장
	void setBusVolume(int bus, float mul);
	void setBusToMaster(int bus, bool on); // 버스를 MASTER와 헤드폰에도 섞기
	// 버스 오디오 설정 창 (bus 0 = MASTER, 1 = A, 2 = B, D-072). 프로젝트에 저장
	void setBusOptions(int bus, const AudioOptions &options);
	// 입력·버스의 플러그인 목록이나 값을 바꾼 뒤 (D-073)
	void pluginsChanged();
	// 오디오 싱크 보정 (ms, 양수 = 소리를 늦춤). 프로젝트에 저장
	void setAudioSyncOffsetMs(int ms);
	void setAudioSyncAuto();  // 프레임 속도에 맞춰 저절로 (기본)
	void frameRateChanged();  // 마스터 프레임 속도를 바꾼 뒤: 자동이면 싱크 보정을 다시 정한다
	AudioMixer &audio() { return *audio_; }

	// 방송 · 녹화 · 외부 출력 중에는 컴퓨터와 화면이 잠들지 않게 한다 (D-084). tick()이 출력 상태를 보고 켜고 끈다
	// shown: 전체 화면 · MultiView 같은 외부 모니터 창이 떠 있는지 (UI가 알려 준다)
	// 출력 크기 · 프레임 속도를 바꿀 수 없는 때: 녹화 · 송출 · MultiCorder · DeckLink · NDI (D-086)
	bool videoInUse() const;
	void setScreensShown(bool shown) { screensShown_ = shown; }
	bool isKeepingAwake() const { return awake_; }

	// 모든 입력 삭제 (새 프로젝트)
	void clear();

	Input *inputByNumber(int number) const;
	const std::vector<std::unique_ptr<Input>> &inputs() const { return inputs_; }
	int nextInputNumber() const;

	Switcher &switcher() { return *switcher_; }
	Overlays &overlays() { return *overlays_; }
	// 녹화·송출 (D-025). 송출 채널과 녹화·송출 설정은 프로젝트 파일에 저장 (스트림 키는 키체인)
	Outputs &outputs() { return *outputs_; }
	// 외부 출력 (7단계, D-028): 전체화면 출력·DeckLink. 설정은 프로젝트 파일에 저장
	ExternalOutputs &external() { return *external_; }
	// 세로 화면 (9:16, D-113). 꾸밈은 프로젝트 파일에 저장
	VerticalCanvas &vertical() { return *vertical_; }
	// vMix MultiView · MultiView2 (D-079). i = 0 또는 1. 프로젝트 파일에 저장
	const multiview::Settings &multiView(int i) const { return multiViews_[size_t(i)]; }
	void setMultiView(int i, const multiview::Settings &settings) { multiViews_[size_t(i)] = settings; }
	// 플레이리스트 (9단계, D-031). 항목은 프로젝트 파일에 저장
	Playlist &playlist() { return *playlist_; }
	// 매크로 (10단계, D-032). 프로젝트 파일에 저장
	Macros &macros() { return *macros_; }

	// 프로젝트 파일(JSON) 저장/열기. 실패하면 false와 오류 설명
	bool saveProject(const std::string &path, std::string &error) const;
	bool loadProject(const std::string &path, std::string &error);
	// 송출 목적지 · 품질 · 프로필은 vMix처럼 앱 전체 설정 (설정 폴더 streaming.json, 스트림 키는 키체인). D-110
	// 프리셋을 새로 만들거나 다른 프로젝트를 열어도 남는다. 바뀌었을 때만 쓴다 (화면 타이머가 1초마다 부른다)
	void loadStreamConfig();
	void saveStreamConfig();

	// 입력이 해제되기 직전 (UI가 이 입력을 쓰는 화면·미터를 떼야 함)
	std::function<void(Input *)> onInputRemoving;
	// 입력 목록이나 입력 이름·분류·분류 이름이 바뀐 뒤
	std::function<void()> onInputsChanged;
	// 볼륨·음소거·AFV·버스·솔로·마스터가 바뀐 뒤 (믹서·타일·모니터 화면 갱신용)
	std::function<void()> onAudioChanged;

private:
	void notifyInputs();
	void notifyAudio();
	void notifyEdited();
	void unlinkInputs();
	void prepareMix(Input *input);
	void updateAwake();
	void renumber();

	// 선언 순서 주의: overlays_, switcher_, audio_가 inputs_보다 먼저 파괴되어야 한다
	std::vector<std::unique_ptr<Input>> inputs_;
	MainThreadPoster post_;
	os_inhibit_t *inhibit_ = nullptr; // 소유
	bool awake_ = false;
	bool screensShown_ = false;
	std::array<Input *, transitions::kStingerCount> stingerInputs_{};
	bool direct_ = false;
	Countdown countdown_;
	std::array<multiview::Settings, multiview::kCount> multiViews_;
	Categories categories_;
	InputDefaults defaults_;
	std::unique_ptr<Switcher> switcher_;
	std::unique_ptr<Overlays> overlays_;
	std::unique_ptr<Playlist> playlist_; // 스위처를 쓰므로 스위처보다 먼저 파괴
	std::unique_ptr<AudioMixer> audio_; // 입력보다 먼저 파괴 (장면 항목·모니터링 정리)
	std::unique_ptr<VerticalCanvas> vertical_; // 출력보다 늦게, 입력보다 먼저 파괴 (세로 송출 뷰가 이 소스를 씀)
	std::unique_ptr<Outputs> outputs_;  // 가장 먼저 파괴 (출력이 멈춘 뒤 장면을 정리)
	bool streamConfigLoaded_ = false;   // streaming.json에 목적지가 있었음 → 프로젝트의 송출 설정은 쓰지 않는다
	std::string streamConfigSaved_;     // 마지막으로 쓴 내용 (같으면 다시 쓰지 않음)
	std::unique_ptr<ExternalOutputs> external_; // outputs_와 함께 먼저 파괴
	std::unique_ptr<Triggers> triggers_;
	std::unique_ptr<Macros> macros_; // 위의 모든 것을 쓰므로 가장 먼저 파괴
};

} // namespace goyo::core
