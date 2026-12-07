// SPDX-License-Identifier: GPL-2.0-or-later
// 슬라이드쇼 설정 창 (vMix "SlideShow Settings", D-061). PowerPoint · 사진 입력의 톱니 단추로 연다.
// 윗줄: 자동 넘김 간격 · 효과 · 효과 시간 · 화면 비율 · 검은 여백 · 반복
// 둘째 줄: 처음 · 이전 · 장 수 · 다음 · 자동 넘김 켜기/끄기
// 아래: 슬라이드 그림 (지금 장은 초록 테두리, 누르면 그 장으로)
// 창을 연 채로 방송할 수 있게 모달이 아니다. 바꾸는 즉시 적용된다.
#pragma once

#include <QDialog>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <obs.hpp>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSpinBox;

namespace goyo::core {
class Input;
}

namespace goyo::ui {

class SlideshowDialog : public QDialog {
	Q_OBJECT

public:
	explicit SlideshowDialog(core::Input *input, QWidget *parent = nullptr);
	~SlideshowDialog() override;

	core::Input *input() const { return input_; }

signals:
	void edited();

private:
	void apply(const std::function<void(obs_data_t *)> &change);
	void tick();
	void rebuildGrid();

	core::Input *input_;
	std::vector<std::string> files_;
	std::shared_ptr<std::atomic<bool>> cancel_; // 썸네일 읽기 작업 멈추기

	QDoubleSpinBox *interval_ = nullptr;
	QComboBox *effect_ = nullptr;
	QSpinBox *duration_ = nullptr;
	QComboBox *aspect_ = nullptr; // PowerPoint만
	QCheckBox *borders_ = nullptr;
	QCheckBox *loop_ = nullptr;
	QLabel *count_ = nullptr;
	QPushButton *auto_ = nullptr;
	QListWidget *grid_ = nullptr;
};

} // namespace goyo::ui
