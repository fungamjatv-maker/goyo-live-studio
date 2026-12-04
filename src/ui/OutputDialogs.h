// SPDX-License-Identifier: GPL-2.0-or-later
// 송출·녹화 설정 대화상자 (D-025)
// - ChannelDialog: 송출 채널 하나 (플랫폼, 이름, 서버 주소, 스트림 키). 키는 키체인/자격 증명 관리자에만 저장
// - StreamSettingsDialog: 모든 채널이 함께 쓰는 인코더 비트레이트
// - RecordSettingsDialog: 녹화 폴더, 형식(MP4/MKV), 품질
// - IsoDialog: 개별 녹화(ISO) 할 입력 고르기, 지난 개별 녹화 파일 (D-048)
// - ExternalOutputDialog: 외부 출력 (전체화면 화면 선택, DeckLink 장치·모드·키어, NDI 이름) (7단계, D-028·D-029)
#pragma once

#include <QDialog>

#include <string>
#include <vector>

#include "core/ExternalOutputs.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace goyo::core {
class Outputs;
class ExternalOutputs;
class Studio;
}

namespace goyo::ui {

// 한국어 버튼(실행 / 취소) 확인 창. 기본 선택은 취소. 실행을 누르면 true
bool askConfirm(QWidget *parent, const QString &title, const QString &text, const QString &yesText);

class ChannelDialog : public QDialog {
	Q_OBJECT

public:
	// channelId가 비어 있으면 새 채널
	ChannelDialog(core::Outputs &outputs, const std::string &channelId, QWidget *parent = nullptr);

	// 저장된(또는 새로 만든) 채널 ID
	const std::string &channelId() const { return id_; }

	void accept() override;

private:
	void presetChanged();

	core::Outputs &outputs_;
	std::string id_;
	QComboBox *preset_ = nullptr;
	QLineEdit *name_ = nullptr;
	QLineEdit *server_ = nullptr;
	QLineEdit *key_ = nullptr;
	QLabel *keyHint_ = nullptr;
	QCheckBox *enabled_ = nullptr;
	QString lastPresetName_;
};

class StreamSettingsDialog : public QDialog {
	Q_OBJECT

public:
	StreamSettingsDialog(core::Outputs &outputs, QWidget *parent = nullptr);
	void accept() override;

private:
	core::Outputs &outputs_;
	QSpinBox *video_ = nullptr;
	QComboBox *audio_ = nullptr;
};

class RecordSettingsDialog : public QDialog {
	Q_OBJECT

public:
	RecordSettingsDialog(core::Outputs &outputs, QWidget *parent = nullptr);
	void accept() override;

private:
	core::Outputs &outputs_;
	QLineEdit *folder_ = nullptr;
	QComboBox *format_ = nullptr;
	QComboBox *quality_ = nullptr;
};

class ExternalOutputDialog : public QDialog {
	Q_OBJECT

public:
	ExternalOutputDialog(core::ExternalOutputs &external, QWidget *parent = nullptr);
	void accept() override;

private:
	void fillModes();

	core::ExternalOutputs &external_;
	std::vector<core::ExternalOutputs::DeckLinkDevice> devices_;
	QCheckBox *fullscreen_ = nullptr;
	QComboBox *screen_ = nullptr;
	QCheckBox *deckLink_ = nullptr;
	QComboBox *device_ = nullptr;
	QComboBox *mode_ = nullptr;
	QComboBox *keyer_ = nullptr;
	QCheckBox *ndi_ = nullptr;
	QLineEdit *ndiName_ = nullptr;
};

// ---- 개별 녹화(ISO) 설정 (D-048) ----
class IsoDialog : public QDialog {
	Q_OBJECT

public:
	IsoDialog(core::Studio &studio, QWidget *parent = nullptr);
	void accept() override;

signals:
	void recordSettingsRequested();

private:
	core::Studio &studio_;
	std::vector<std::pair<int, QCheckBox *>> boxes_; // 입력 번호, 체크 상자
};

} // namespace goyo::ui
