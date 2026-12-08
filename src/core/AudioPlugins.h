// SPDX-License-Identifier: GPL-2.0-or-later
// 오디오 플러그인 (vMix Audio Settings "Plugins" 탭, D-073).
// VST3(모든 운영체제)와 macOS Audio Unit 효과를 입력·버스의 소리에 차례로 건다.
// 공개 함수는 메인 스레드에서, process만 오디오 스레드에서 부른다.
#pragma once

#include <obs.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace goyo::core {

struct PluginInfo {
	std::string id;   // "vst3:<클래스 ID>|<번들 경로>" 또는 "au:<type>:<subtype>:<manufacturer>"
	std::string name; // 목록에 보이는 이름
};

// 드라이버 = 플러그인 묶음 (VST3 번들 하나, 또는 Audio Unit 제조사 하나)
struct PluginDriver {
	std::string id;
	std::string name;
};

// 플러그인 하나의 실행 중인 모습
class AudioPlugin {
public:
	static constexpr uint32_t kMaxFrames = 1024;

	virtual ~AudioPlugin() = default;
	// 오디오 스레드. 스테레오 제자리 처리, n ≤ kMaxFrames
	virtual void process(float *left, float *right, uint32_t n) = 0;
	virtual std::vector<uint8_t> state() = 0;
	virtual double latencyMs() const = 0;

	// 편집 화면을 parent(NSView* / HWND) 안에 연다. width·height는 처음 크기,
	// onResize는 플러그인이 크기를 바꿀 때 불린다
	virtual bool openEditor(void *parent, int &width, int &height, bool &resizable,
				std::function<void(int, int)> onResize) = 0;
	virtual void resizeEditor(int width, int height) = 0;
	virtual void closeEditor() = 0;
	// 편집 화면이 열려 있는 동안 주기적으로 (미터·값 표시 갱신)
	virtual void poll() {}
};

namespace plugins {

// 설치된 드라이버 (플러그인 코드를 불러오지 않고 이름만 찾는다)
std::vector<PluginDriver> drivers();
// 드라이버 안의 효과 목록. VST3는 이때 번들을 불러온다
std::vector<PluginInfo> effects(const std::string &driverId, std::string &error);
std::shared_ptr<AudioPlugin> create(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error);

} // namespace plugins

// 입력 하나 또는 버스 하나의 플러그인 목록 (위에서 아래 순서로 처리)
class PluginChain {
public:
	struct Item {
		PluginInfo info;
		std::atomic<bool> on{true};
		std::shared_ptr<AudioPlugin> plugin; // 이 컴퓨터에 없으면 빈 값 (설정은 savedState로 지킨다)
		std::string error;
		std::vector<uint8_t> savedState;
		std::function<void()> onGone; // 목록에서 빠질 때 (편집 창 닫기)
	};
	using ItemPtr = std::shared_ptr<Item>;

	~PluginChain() { clear(); }

	const std::vector<ItemPtr> &items() const { return items_; }
	// 실패하면 빈 값, error에 까닭
	ItemPtr add(const PluginInfo &info, std::string &error);
	void remove(int index);
	void move(int from, int to);
	void clear();

	// 프로젝트 파일
	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

	// 오디오 스레드. count = 채널 수 (1 또는 2)
	void process(float **ch, int count, uint32_t n);

private:
	void publish();

	std::vector<ItemPtr> items_; // 메인 스레드
	std::mutex mutex_;
	std::vector<ItemPtr> active_; // 오디오 스레드가 보는 목록 (잠금으로 보호)
};

} // namespace goyo::core
