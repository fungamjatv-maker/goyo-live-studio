// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 입력(Input) 하나 = OBS 장면(scene) 하나.
// 장면 안에 내용 소스(카메라, 미디어, 타이틀 등) 하나를 캔버스에 맞춰 넣는다.
// 장면과 내용 소스는 모두 비공개(private) 소스라 OBS 소스 목록·이름 중복 규칙과 무관하다.
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include "core/MediaScan.h"
#include "core/InputAudio.h"
#include "core/MainThread.h"
#include "core/Picture.h"

#include <obs.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

namespace slideshow {
class Show;
}
namespace live {
class AudioFeed;
}

class Input;
class Overlays;
class Switcher;

// vMix Layers / Multi View: 이 입력 위에 겹쳐 보여 줄 다른 입력 (D-064)
struct Layer {
	Input *input = nullptr;
	bool on = true;
	Placement place;
	Border border;
	bool operator==(const Layer &) const = default;
};

// vMix Input Settings > General (D-064)
struct InputOptions {
	// 타일을 눌렀을 때 · GO 단추: "preview" · "transition" · "cut" · "quickplay" · "none"
	std::string clickAction = "preview";
	std::string goAction = "quickplay";
	// 화면 비율: "" = 원본 · "16:9" · "4:3" · "1:1" · "stretch"
	std::string aspect;
	bool autoPlay = true;     // 출력에 올라갈 때 재생
	bool autoRestart = false; // 출력에 올라갈 때 처음부터
	bool autoPause = true;    // 출력에서 내려온 뒤 일시정지
	int delayFrames = 0; // 화면 늦추기 (Advanced)
	static constexpr int kMaxDelayFrames = 30; // 엔진 한도 500 ms
	bool operator==(const InputOptions &) const = default;
};

class Input {
public:
	// 입력 종류 (프로젝트 파일에 문자열로 저장됨: kindKey)
	// Template = 자막 템플릿 (8단계, core/TitleTemplate). Title = 글자 하나만 있는 간단한 텍스트
	// PowerPoint · Photos: 슬라이드쇼 (D-061). 설정 "folder" = 그림 폴더, PowerPoint는 "presentation" = 발표 파일
	enum class Kind { Camera, Screen, Media, Image, Title, Srt, Color, Audio, SyncTest, Template, Browser, PowerPoint, Photos,
			  Virtual, List, Mix, Ndi };
	// Virtual: 다른 입력 · Output · Preview를 그대로 보여 주는 입력 (설정 "mode" = "" · "output" · "preview")
	// List: 영상 · 소리 파일 여러 개를 차례로 (vMix List, D-066). 설정 "goyo_list" = 파일 목록, "goyo_index" = 지금 파일, "goyo_loop"
	// Mix: 프리뷰 · 출력 · 전환이 따로 있는 작은 스위처 (vMix Mix, D-083). 소리는 없다
	// vMix식 입력 분류 색 (입력 창 왼쪽 위 색 탭). None = 분류 없음 (회색 "전체" 탭에서만 보임)
	// 7번부터는 사용자가 켜고 색을 정하는 분류 (vMix Custom Categories 16개). 색·이름은 Studio::categories()
	enum class ColorTag { None, Red, Green, Orange, Purple, Aqua, Blue, Custom1 };
	static constexpr int kBuiltInTags = 7;
	static constexpr int kColorTagCount = kBuiltInTags + 16;
	// 프로젝트 파일에 저장하는 문자열 ("", "red", ..., "custom1", ...)
	static std::string colorTagKey(ColorTag tag);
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
	// 개별 녹화(ISO) 대상인지 (D-048). 영상이 없는 오디오 입력은 대상이 아님
	bool hasVideo() const { return kind_ != Kind::Audio; }
	bool isIso() const { return iso_ && hasVideo(); }
	void setIso(bool iso) { iso_ = iso; }
	// 개별 녹화 파일을 둘 폴더 (비어 있으면 MultiCorder 공통 폴더, D-080)
	const std::string &isoFolder() const { return isoFolder_; }
	void setIsoFolder(const std::string &folder) { isoFolder_ = folder; }
	// 입력 창에서 좁은 칸으로 접음 (vMix Collapsing Inputs, D-067)
	bool isCollapsed() const { return collapsed_; }
	void setCollapsed(bool on) { collapsed_ = on; }
	// 새 입력의 기본값: 카메라·화면·SRT 같은 실시간 입력은 켜짐 (나중에 다시 볼 수 없는 영상)
	static bool defaultIso(Kind kind) { return kind == Kind::Camera || kind == Kind::Screen || kind == Kind::Srt || kind == Kind::Ndi; }

	// 장면 소스: 프리뷰·프로그램·오버레이·썸네일이 그리는 대상 (빌린 포인터)
	obs_source_t *source() const { return obs_scene_get_source(scene_); }
	// 개별 녹화가 그리는 대상: 실시간 입력은 화면을 멈춰도(Live Pause) 계속 움직이는 장면, 나머지는 source()와 같다
	obs_source_t *isoSource() const { return isLive() ? rawSource() : source(); }
	// 색 · 효과까지 하고 위치 · 레이어는 빼고 (Merge 전환)
	obs_source_t *pictureSource() const { return pictureScene_ ? obs_scene_get_source(pictureScene_) : nullptr; }
	// 색 · 키 · 위치를 바꾸기 전의 화면 (색 고르기 · 자동 맞춤 · 가상 입력)
	obs_source_t *rawSource() const { return rawScene_ ? obs_scene_get_source(rawScene_) : source(); }
	// 내용 소스: 설정·오디오·미디어 제어 대상 (빌린 포인터)
	obs_source_t *content() const { return content_.Get(); }

	// 내용 소스 설정 (호출자가 해제)
	obs_data_t *settings() const;
	void updateSettings(obs_data_t *settings);
	void applyDeinterlace(); // 설정 · 방송 화면의 프레임 속도가 바뀌면
	// 영상 파일(Media · List)의 p · i (D-088). 설정 "goyo_scan": "" = 자동 · "i" · "p"
	static constexpr const char *kScan = "goyo_scan";
	bool hasScan() const { return kind_ == Kind::Media || kind_ == Kind::List; }
	std::string scan() const;
	void setScan(const std::string &value); // 재생을 멈추지 않고 바꾼다
	scan::Type detectedScan() const { return detected_ ? detected_->load() : scan::Type::Unknown; }
	void tickScan(); // 알아내기가 끝났으면 적용 (메인 타이머)
	// 설정을 통째로 되돌린다 (속성 창 취소)
	void resetSettings(obs_data_t *settings);
	// 내용 소스의 속성 목록 (호출자가 obs_properties_destroy). 속성 창이 사용
	obs_properties_t *properties() const;

	// ---- 화면 처리 (vMix Input Settings, D-064). UI는 Studio의 set… 함수를 쓴다 ----
	const Look &look() const { return look_; }
	void setLook(const Look &look);
	// Key/Fill: 이 입력의 밝기를 알파로 (nullptr = 끔)
	Input *keyInput() const { return keyInput_; }
	void setKeyInput(Input *input);
	const Placement &position() const { return position_; }
	void setPosition(const Placement &p);
	const Layer &layer(int i) const { return layers_[size_t(i)]; }
	// 서로 물리는 입력이면 false (그 레이어는 비운다)
	bool setLayer(int i, const Layer &layer);
	const InputOptions &options() const { return options_; }
	void setOptions(const InputOptions &options);
	// 가상 입력의 원본 (Kind::Virtual)
	Input *virtualOf() const { return virtualOf_; }
	bool setVirtualOf(Input *input);
	// ---- Mix 입력 (D-083). Mix가 아니면 nullptr ----
	static constexpr int kMaxMixes = 15;
	Switcher *mixer() const { return mixer_.get(); }
	void createMixer(const MainThreadPoster &post);
	// 이 Mix에만 얹는 오버레이. 처음 쓸 때 만든다 (create가 false면 없을 때 nullptr)
	Overlays *mixOverlays(bool create = true);
	// vMix Show Output Only: 타일에 출력만 보이고 조작 단추를 감춘다
	bool isOutputOnly() const { return outputOnly_; }
	void setOutputOnly(bool on) { outputOnly_ = on; }
	// 타일 · MultiView에 보이는 화면. Mix는 프리뷰와 출력을 나란히, 나머지는 source()
	obs_source_t *monitorSource() const;
	void updateMonitor(); // Mix의 프리뷰가 바뀐 뒤
	// 다른 입력이 지워질 때: 레이어 · 키 · 원본에서 뗀다. 바뀌었으면 true
	bool forgetInput(const Input *other);

	// ---- 카메라 설정 (vMix Camera, D-062) ----
	// 엔진 설정과 함께 저장하는 우리 설정 이름
	static constexpr const char *kCameraEngine = "goyo_engine";         // "" = 컴퓨터 카메라, "decklink" = Blackmagic DeckLink
	static constexpr const char *kCameraInterlaced = "goyo_interlaced"; // 인터레이스 신호 (줄무늬 제거)
	// 오디오 장치: "builtin" = 내장 오디오, "none" 또는 없음 = 소리 없음, 그 밖에는 오디오 장치 ID
	static constexpr const char *kCameraAudio = "goyo_audio";

	// 실시간 입력 (카메라·화면·시험 신호). 일시정지하면 화면만 멈추고 신호와 소리는 계속 들어온다 (vMix Live Pause)
	bool isLive() const { return kind_ == Kind::Camera || kind_ == Kind::Screen || kind_ == Kind::Ndi || kind_ == Kind::SyncTest; }
	bool canPause() const { return isMedia() || isLive(); }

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
	// 미디어가 끝까지 재생되어 멈춘 상태인지 (반복 재생이면 끝나지 않음)
	bool isMediaEnded() const;

	// ---- 목록 (List 입력, D-066) ----
	bool isList() const { return kind_ == Kind::List; }
	std::vector<std::string> listFiles() const;
	int listIndex() const;
	// 목록을 바꾼다. 지금 파일이 남아 있으면 계속 재생한다
	void setListFiles(const std::vector<std::string> &files);
	void playListItem(int index);
	// 다음 · 이전 파일 (List) 또는 슬라이드. 반복이 꺼져 있으면 끝에서 false
	bool stepItem(int delta);
	bool hasItems() const { return isSlideshow() || isList(); }

	// ---- 슬라이드 (PowerPoint · Photos 입력, D-061) ----
	bool isSlideshow() const { return kind_ == Kind::PowerPoint || kind_ == Kind::Photos; }
	void nextSlide();
	void previousSlide();
	void goToSlide(int index);
	// 지금 슬라이드 (0부터), 전체 장 수. 슬라이드쇼가 아니면 0
	int slideIndex() const;
	int slideCount() const;
	std::vector<std::string> slideFiles() const;
	// 자동 넘김 (간격은 설정 "interval_ms"). 반복이 꺼져 있으면 마지막 장에서 저절로 꺼진다
	bool isSlideAuto() const;
	void setSlideAuto(bool on);
	// 폴더를 다시 읽는다 (vMix "Refresh Photos")
	void refreshSlides();

	// ---- 오디오 (UI는 Studio의 setInput… 함수를 쓴다. 믹서·화면 갱신 알림이 함께 간다) ----
	// 오디오 버스 = libobs 오디오 트랙(믹서) 번호: MASTER = 트랙 1, BUS A ~ D = 트랙 2 ~ 5. 비트 자리 = 버스 번호
	enum Bus : uint32_t { BusMaster = 1u << 0, BusA = 1u << 1, BusB = 1u << 2, BusC = 1u << 3, BusD = 1u << 4 };
	static constexpr uint32_t kAllBuses = (1u << AudioOptions::kBuses) - 1;

	// 플러그인 목록 (소리가 없는 입력이면 빈 값)
	PluginChain *plugins() const;
	// 채널 페이더 (선형 배율 0.0 ~ 1.0)
	float volume() const { return fader_; }
	void setVolume(float mul);
	// 좌우 균형 (0.0 = 왼쪽 끝, 0.5 = 가운데, 1.0 = 오른쪽 끝). libobs 스테레오 균형 (사인 법칙)
	float balance() const;
	void setBalance(float balance);
	bool isMuted() const;
	void setMuted(bool muted);
	// AFV(Audio Follow Video): 켜면 프로그램·오버레이에 올라가 있을 때만 소리가 난다
	bool isAfv() const { return afv_; }
	void setAfv(bool afv) { afv_ = afv; }
	// 이 입력 소리를 보낼 버스 (Bus 비트 조합)
	uint32_t buses() const { return buses_; }
	void setBuses(uint32_t buses);
	// 솔로: 헤드폰(모니터)에서 이 입력만 듣기 (프로젝트에 저장하지 않음)
	bool isSolo() const { return solo_; }
	void setSolo(bool solo) { solo_ = solo; }
	// 오디오가 있는 입력인지 (색상·이미지 등은 false)
	bool hasAudio() const;
	// ---- 오디오 설정 창 (vMix 입력 "Audio Settings", D-054·D-055) ----
	// UI는 Studio::setInputAudioOptions로 바꾼다 (믹서·보내기·지연이 함께 갱신됨)
	const AudioOptions &audioOptions() const { return audio_; }
	void setAudioOptions(const AudioOptions &options);
	ChannelMode channelMode() const { return audio_.channel; }
	float channelGain(int ch) const { return audio_.channelGain[ch & 1]; }
	// 미터 (dBFS). 마지막 읽은 뒤의 최대 피크. 다른 곳에서 함께 읽지 않도록 오디오 설정 창·믹서가 각자 하나씩만 쓴다
	//  처리 전(Pre), 처리 후(Post, 페이더 앞), 채널 믹서 L·R (채널 볼륨 뒤)
	void takeInputPeaks(float &leftDb, float &rightDb);
	void takeOutputPeaks(float &leftDb, float &rightDb);
	// reader: 0 = 믹서 스트립, 1 = 오디오 설정 창
	void takeChannelPeaks(int reader, float &leftDb, float &rightDb, bool withFader);
	// 자동 게인이 지금 더하는 dB
	float autoGainDb() const;
	float compressorDb() const; // 컴프레서가 지금 줄이는 양 (0 이하)
	float duckingDb() const;    // 자동 덕킹이 지금 줄이는 양 (0 이하, D-119)
	bool isSpeaking() const;    // 목소리 입력이 지금 말하는 중 (D-119)
	bool isGateOpen() const;
	static constexpr float kSilenceDb = -100.0f;
	// 종류별 기본 AFV (오디오 장치 입력은 꺼짐, 나머지는 켜짐)
	static bool defaultAfv(Kind kind) { return kind != Kind::Audio; }

	// ---- 웹 브라우저 입력 조작 (vMix처럼 프리뷰·프로그램 화면에서 직접 클릭, D-051) ----
	// 좌표는 모두 캔버스 좌표 (VideoMonitor::mapToCanvas 결과). 내부에서 웹페이지 좌표로 바꾼다
	enum class MouseButton { Left, Middle, Right };
	// 눌린 수정 키·마우스 단추 (libobs INTERACT_* 로 바꿔 보낸다)
	struct InteractMods {
		bool shift = false, alt = false, control = false, command = false, keypad = false;
		bool left = false, middle = false, right = false;
	};
	bool isInteractive() const { return kind_ == Kind::Browser; }
	// 캔버스 좌표가 웹페이지 위인지 (pageX/pageY에 웹페이지 좌표)
	bool canvasToPage(double x, double y, int &pageX, int &pageY) const;
	void sendMouseClick(double x, double y, MouseButton button, bool up, int clicks, const InteractMods &mods);
	void sendMouseMove(double x, double y, bool leave, const InteractMods &mods);
	void sendMouseWheel(double x, double y, int dx, int dy, const InteractMods &mods);
	void sendFocus(bool focus);
	void sendKey(const std::string &text, bool up, const InteractMods &mods, uint32_t nativeModifiers,
		     uint32_t nativeScanCode, uint32_t nativeVirtualKey);
	// 유튜브 재생 페이지(D-052)를 쓰는 입력이면, 출력에 올라가 있는지를 페이지에 알린다 (처음 상태 맞추기용, 1초마다)
	void syncPlayerActive();
	// 웹 브라우저 입력에 사용자가 적은 주소 (유튜브 · 채팅 오버레이로 바꾸기 전). 다른 종류는 빈 문자열
	std::string userUrl() const;
	// 웹페이지에 이벤트 보내기 (window의 name 이벤트, detail = json)
	void sendPageEvent(const char *name, const std::string &json);
	// 웹페이지 다시 읽기 (캐시 무시, obs-browser의 "refreshnocache" 단추와 같음)
	void reloadPage();
	// vMix "Keyboard Enabled": 켜면 프로그램 단축키 대신 웹페이지로 글쇠를 보낸다 (저장하지 않음)
	bool isKeyboardEnabled() const { return keyboard_; }
	void setKeyboardEnabled(bool on) { keyboard_ = on; }

private:
	Input(int number, std::string name, Kind kind, obs_source_t *content);
	void placeContent();
	void applyCamera(); // 우리 카메라 설정(인터레이스·오디오 장치)을 적용
	slideshow::Show *show() const; // 슬라이드쇼가 아니면 nullptr
	// 사용자 설정 ↔ 엔진(obs-browser) 설정. 유튜브 주소는 엔진 쪽에서 재생 페이지 주소로 바뀐다 (D-052).
	// 둘 다 새 obs_data를 돌려준다 (호출자가 해제)
	static obs_data_t *toEngine(Kind kind, obs_data_t *user);
	obs_data_t *fromEngine(obs_data_t *engine) const;

	int number_;
	std::string name_;
	Kind kind_;
	bool favorite_ = false;
	bool iso_ = false;
	std::string isoFolder_;
	ColorTag colorTag_ = ColorTag::None;
	float fader_ = 1.0f;
	bool afv_ = true;
	uint32_t buses_ = BusMaster;
	bool collapsed_ = false;
	bool solo_ = false;
	bool keyboard_ = false;
	std::shared_ptr<std::atomic<scan::Type>> detected_;
	bool scanPending_ = false;
	void applyVolume();
	AudioOptions audio_;
	OBSSourceAutoRelease preFilter_;  // 내용 소스 맨 앞 (소유)
	OBSSourceAutoRelease postFilter_; // 내용 소스 맨 뒤 쪽 (소유)
	OBSSourceAutoRelease noiseFilter_; // 노이즈 제거 (OBS 공식 필터, 앞 필터 바로 뒤, D-119)
	int noiseMode_ = 0;
	int noiseLevel_ = 0;
	void applyNoise();
	OBSSourceAutoRelease content_; // 생성 시 받은 참조 1개를 소유
	obs_scene_t *scene_ = nullptr;  // 소유 (소멸자에서 obs_scene_release)
	// 화면이 있는 입력: 내용 → rawScene_(화면에 맞춤) → pictureScene_(멈춤·색·효과 필터) → scene_(위치 + 레이어)
	obs_sceneitem_t *item_ = nullptr; // rawScene_ 안의 내용 (장면이 소유)
	obs_scene_t *rawScene_ = nullptr;     // 소유
	obs_scene_t *pictureScene_ = nullptr; // 소유
	obs_sceneitem_t *pictureItem_ = nullptr; // scene_ 안의 pictureView_ (장면이 소유)
	// 장면 사이에 두어, 필요 없을 때 화면 크기 텍스처를 거치지 않게 한다 (D-089)
	OBSSourceAutoRelease rawView_;     // pictureScene_ 안의 rawScene_. 내용이 화면 밖으로 나갈 수 있는 종류에는 없다
	OBSSourceAutoRelease pictureView_; // scene_ 안의 pictureScene_
	void updatePictureCache();
	OBSSourceAutoRelease freeze_;         // 실시간 입력만: pictureScene_에 붙인 멈춤 필터 (소유)
	OBSSourceAutoRelease delayFilter_;    // 화면 늦추기 (쓸 때만, 소유)
	OBSSourceAutoRelease lookFilter_;     // pictureScene_에 붙인 화면 처리 필터 (소유)
	struct LayerView {
		OBSSourceAutoRelease view;
		obs_sceneitem_t *item = nullptr; // scene_이 소유
	};
	std::array<LayerView, picture::kLayerCount> layerViews_;
	std::array<Layer, picture::kLayerCount> layers_;
	Look look_;
	Placement position_;
	InputOptions options_;
	Input *keyInput_ = nullptr;
	Input *virtualOf_ = nullptr;
	std::unique_ptr<Switcher> mixer_;
	std::unique_ptr<Overlays> mixOverlays_;
	bool outputOnly_ = false;
	obs_scene_t *monitorScene_ = nullptr; // Mix: 프리뷰 | 출력 (소유)
	OBSSourceAutoRelease monitorPreview_, monitorOutput_;
	std::unique_ptr<live::AudioFeed> audioFeed_; // 카메라 소리를 다른 장치에서 받을 때
};

} // namespace goyo::core
