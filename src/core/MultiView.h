// SPDX-License-Identifier: GPL-2.0-or-later
// vMix MultiView (D-079): 프리뷰 · 출력 · 여러 입력을 한 화면에 모아 보여 준다. 방송·녹화 화면과는 상관없다.
// - Settings: 배치와 칸마다 보여 줄 입력. 두 벌을 프로젝트에 저장한다 (Studio::multiView)
// - MultiView: 창 하나가 갖는 화면. 메인 스레드가 update()로 내용을 정하고, 렌더 스레드가 draw()로 그린다
#pragma once

#include "core/Input.h"

#include <QRectF>
#include <QString>

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class QImage;

namespace goyo::core {

class AudioMeter;
class Studio;

namespace multiview {

constexpr int kCount = 2;     // MultiView, MultiView2
constexpr int kMaxSlots = 16; // 입력 칸

// Legacy: Eight와 같은 배치, 이름과 미터가 없고 프리뷰·출력은 테두리 색으로 표시
enum class Layout { Eight, Sixteen, Four, Single, Legacy };
constexpr int kLayoutCount = 5;

struct Slot {
	std::string type; // "" = 입력 번호, 아니면 Input::kindKey (그 종류 가운데 몇 번째)
	int number = 1;   // 1부터
	bool operator==(const Slot &) const = default;
};

struct Settings {
	Layout layout = Layout::Eight;
	bool titleTop = true;      // 이름을 그림 위에 (아니면 아래에)
	bool inputTitles = false;  // 프리뷰·출력 칸에 "Preview"·"Output" 대신 입력 이름
	int meterBus = 0;          // 출력 칸의 미터: 0 = Master, 1 = A …
	int mix = 1;               // 큰 프리뷰·출력 칸이 보여 줄 Mix (1 = 본 출력, 2부터 Mix 입력, D-085)
	bool inputsOnly = false;   // 프리뷰·출력 없이 입력만
	bool clickSelect = false;  // 칸을 누르면 그 입력을 프리뷰로
	std::array<Slot, kMaxSlots> places;

	Settings(); // 칸 n = 입력 n
	bool operator==(const Settings &) const = default;
	OBSDataAutoRelease save() const;
	static Settings load(obs_data_t *data);
};

struct Cell {
	enum class Role { Preview, Output, Slot } role = Role::Slot;
	int slot = 0;  // Role::Slot: 0부터
	QRectF rect;   // 화면 전체를 1x1로 본 자리
};

// 칸 자리. Single은 입력 하나만 보여 준다
std::vector<Cell> cells(Layout layout, bool inputsOnly);
// 쓰는 입력 칸 수
int slotCount(const Settings &settings);
Input *inputFor(const Slot &slot, const std::vector<std::unique_ptr<Input>> &inputs);

// 설정 창에서 고르는 종류 (key, 이름). 첫 줄은 입력 번호
const std::vector<std::pair<const char *, const char *>> &slotTypes();

} // namespace multiview

class MultiView {
public:
	MultiView(Studio &studio, int index);
	~MultiView();
	MultiView(const MultiView &) = delete;
	MultiView &operator=(const MultiView &) = delete;

	// ---- 메인 스레드 ----
	struct Levels {
		float left = -100, right = -100; // dBFS
	};
	// 약 30 ms마다. buses: Master · A · B의 최대값, 색은 0xRRGGBB
	using Buses = std::array<Levels, AudioOptions::kBuses>;
	void update(const Buses &buses, uint32_t previewColour, uint32_t outputColour);
	// 입력이 없어지기 직전, 또는 창이 닫힐 때(nullptr = 모두)
	void dropInput(Input *input);
	// 화면 안 자리(0~1)에 있는 입력 칸의 입력. 프리뷰·출력 칸이거나 빈 칸이면 nullptr
	Input *inputAt(double x, double y) const;
	// 시험용: 지금 화면을 그림으로
	QImage grab(uint32_t cx, uint32_t cy);

	// ---- 렌더 스레드 (그래픽 컨텍스트 안) ---- 화면의 x,y,cx,cy 픽셀 자리에 그린다
	void draw(int x, int y, int cx, int cy);

private:
	struct Texture;
	struct Title {
		QString text;
		uint32_t colour = 0;
		int width = 0, height = 0;
		std::shared_ptr<Texture> texture;
	};
	struct Item { // 자리는 화면 전체를 1x1로 본 값
		QRectF title, picture, meter;
		std::shared_ptr<Texture> titleTexture;
		bool output = false; // 본 출력 화면 (source 대신)
		OBSSource source;
		Levels levels;
		uint32_t border = 0; // 0xRRGGBB, 0 = 없음
	};
	struct Channel {
		Input *input = nullptr;
		std::unique_ptr<AudioMeter> meter;
		Levels shown;
		Title title;
	};
	using Frame = std::vector<Item>;

	std::shared_ptr<Texture> titleFor(Title &title, const QString &text, uint32_t colour, int width, int height);

	Studio &studio_;
	int index_;
	std::vector<Channel> channels_; // 칸마다
	std::mutex mutex_;              // frame_, size_
	std::shared_ptr<const Frame> frame_;
	int width_ = 960, height_ = 540; // 마지막으로 그린 크기 (글자를 이 크기로 만든다)
};

} // namespace goyo::core
