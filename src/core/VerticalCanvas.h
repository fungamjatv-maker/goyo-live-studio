// SPDX-License-Identifier: GPL-2.0-or-later
// 세로 화면 (9:16, D-113). 가로 방송(프로그램)과 따로 꾸민 1080x1920 화면을 만들어
// YouTube 쇼츠 · 틱톡 · 인스타 릴스 같은 세로 목적지로 함께 내보낸다 (Aitum Vertical · Streamlabs Dual Output · YouTube 듀얼 스트림 참고).
// - 꾸밈 4가지: Blur Fill(흐린 배경 위에 가로 화면), Full Crop(가운데 자르기), Split(위 프로그램 + 아래 입력), Card(둥근 카드 + 그림자 + 테두리)
// - 채팅 오버레이 입력을 세로 화면 폭에 맞춰 따로 띄운다 (가로 채팅과 같은 디자인 · 같은 댓글)
// - 소스 "goyo_vertical" 하나가 모두 그린다: 프로그램 = 메인 화면 텍스처(바로 앞 프레임), 렌더 스레드에서
// 모든 공개 함수는 메인(UI) 스레드에서 호출한다
#pragma once

#include <obs.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace goyo::core {

class Input;

struct VerticalLayout {
	std::string style = "blur"; // "blur", "crop", "split", "card"
	float zoom = 1.0f;          // 프로그램 크기 (1 = 폭에 맞춤 / 자르기는 1 = 화면 높이)
	float offsetY = 0.0f;       // 프로그램 위아래 자리 (-1 위 ~ 1 아래)
	float panX = 0.0f;          // 자르기 가로 자리 (-1 왼쪽 ~ 1 오른쪽)
	int splitInput = 0;         // Split 아래에 보일 입력 번호 (0 = 흐린 배경)
	float splitRatio = 0.5f;    // Split 위쪽 비율
	int chatInput = 0;          // 채팅 오버레이 입력 번호 (0 = 끔)
	float chatY = 0.62f;        // 채팅 자리 위 끝 (0 ~ 1)
	float chatH = 0.26f;        // 채팅 높이 (0 ~ 1)
	float chatScale = 1.3f;     // 채팅 글자 크기 배율 (휴대폰에서 잘 보이게 가로보다 크게)
	float bgDim = 0.45f;        // 배경 어둡게 (0 ~ 0.9)
	uint32_t accent = 0xFF2D55; // 테두리 · 나눔선 색 0xRRGGBB
	bool border = true;         // Card 테두리
	float radius = 0.06f;       // Card 모서리 (카드 폭 비율)
	bool operator==(const VerticalLayout &) const = default;
	// 꾸밈을 고르면 자리 값을 그 꾸밈의 기본으로
	static VerticalLayout preset(const std::string &style);
};

class VerticalCanvas {
public:
	static constexpr int kWidth = 1080;
	static constexpr int kHeight = 1920;

	// inputByNumber: 입력 번호로 입력 찾기 (Studio)
	explicit VerticalCanvas(std::function<Input *(int)> inputByNumber);
	~VerticalCanvas();
	VerticalCanvas(const VerticalCanvas &) = delete;
	VerticalCanvas &operator=(const VerticalCanvas &) = delete;

	// 켜면 화면을 늘 그려 둔다 (미리보기 · 채팅이 바로 보이게). 송출은 켜짐과 관계없이 세로 목적지가 쓰면 그린다
	bool enabled() const { return enabled_; }
	void setEnabled(bool on);
	const VerticalLayout &layout() const { return layout_; }
	void setLayout(const VerticalLayout &layout);

	// 세로 화면 소스 (1080x1920). 송출 인코더 뷰와 미리보기가 쓴다
	obs_source_t *source() const { return source_.Get(); }
	// 입력이 바뀌었을 수 있음 (1초마다): 입력 번호 · 채팅 주소가 바뀌었으면 다시 잇는다
	void refresh();
	// 세로 채팅 소스와 그 채팅 입력의 원래 주소 (댓글 받기가 이 소스에도 보내도록). 없으면 nullptr
	obs_source_t *chatSource(std::string &userUrl) const;

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

private:
	void rebuildChat(Input *in);

	std::function<Input *(int)> inputByNumber_;
	OBSSourceAutoRelease source_;
	OBSSource chat_;            // 세로 채팅 (채팅 입력의 브라우저 설정을 복사, 폭 = 세로 화면)
	std::string chatUrl_;       // chat_를 만든 채팅 입력 주소
	std::string chatKey_;       // 주소 · 크기 · CSS (바뀌면 다시 만든다)
	OBSSource splitSrc_;
	bool enabled_ = false;
	bool showing_ = false;
	VerticalLayout layout_;
};

} // namespace goyo::core
