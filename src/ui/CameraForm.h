// SPDX-License-Identifier: GPL-2.0-or-later
// 카메라 설정 칸 묶음 (vMix Input Select > Camera, D-062). 입력 선택 창과 카메라 설정 창이 함께 쓴다.
// 순서는 vMix와 같다: 카메라 · 입력 · 해상도 · 프레임 수 · 인터레이스 · 영상 형식 · 오디오 장치 · 오디오 입력 · 오디오 형식
#pragma once

#include "core/Devices.h"

#include <obs.hpp>

#include <QDialog>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLineEdit;

namespace goyo::core {
class Input;
class Studio;
} // namespace goyo::core

namespace goyo::ui {

class CameraForm : public QWidget {
	Q_OBJECT

public:
	// current: 지금 설정 (새 입력이면 nullptr). 있으면 같은 엔진의 장치만 보여 준다 (엔진 소스를 바꿀 수 없음)
	explicit CameraForm(obs_data_t *current, QWidget *parent = nullptr);

	// 고른 값을 설정에 쓴다. 고를 수 없는 상태면 이유를 돌려준다
	QString collect(obs_data_t *settings) const;
	QString cameraName() const;

private:
	void fillDevice();
	void fillRates();
	void fillPixels();
	const core::devices::DeckLinkInput *deckLink() const;

	OBSData current_;
	std::vector<core::devices::CameraFormat> formats_;  // 고른 카메라의 형식
	std::vector<core::devices::DeckLinkInput> deckLinks_;
	QComboBox *camera_ = nullptr;
	QComboBox *input_ = nullptr;
	QComboBox *size_ = nullptr;
	QComboBox *rate_ = nullptr;
	QCheckBox *interlaced_ = nullptr;
	QComboBox *pixel_ = nullptr;
	QComboBox *audio_ = nullptr;
	QComboBox *audioInput_ = nullptr;
	QComboBox *audioFormat_ = nullptr;
};

// 카메라 입력의 설정 창 (vMix Input Settings > General > Change)
class CameraDialog : public QDialog {
	Q_OBJECT

public:
	CameraDialog(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);

protected:
	void accept() override;

private:
	core::Studio &studio_;
	core::Input *input_;
	QLineEdit *name_ = nullptr;
	CameraForm *form_ = nullptr;
};

} // namespace goyo::ui
