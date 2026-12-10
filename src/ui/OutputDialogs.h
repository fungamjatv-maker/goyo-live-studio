// SPDX-License-Identifier: GPL-2.0-or-later
// 송출·녹화 설정 대화상자 (D-025)
// (송출 목적지·품질 창은 ui/StreamDialogs, D-056)
// - RecordSettingsDialog: 녹화 폴더, 형식(MP4/MKV), 품질
// - IsoDialog: 개별 녹화(ISO) 할 입력 고르기, 지난 개별 녹화 파일 (D-048)
// - ExternalOutputDialog: 외부 출력 (전체화면 화면 선택, DeckLink 장치·모드·키어, NDI 이름) (7단계, D-028·D-029)
#pragma once

#include <QDialog>
#include <QSet>
#include <array>

#include <functional>
#include <string>
#include <vector>

#include "core/ExternalOutputs.h"
#include "core/Outputs.h"

class QButtonGroup;
class QCheckBox;
class QPushButton;
class QTableWidget;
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

class MultiViewEdit;

// 한국어 버튼(실행 / 취소) 확인 창. 기본 선택은 취소. 실행을 누르면 true
bool askConfirm(QWidget *parent, const QString &title, const QString &text, const QString &yesText);

class RecordSettingsDialog : public QDialog {
	Q_OBJECT

public:
	RecordSettingsDialog(core::Outputs &outputs, QWidget *parent = nullptr);
	void accept() override;

private:
	core::Outputs &outputs_;
	QLineEdit *folder_ = nullptr;
	QCheckBox *wav_ = nullptr;
	QButtonGroup *format_ = nullptr;
	QLineEdit *name_ = nullptr;
	QComboBox *feed_ = nullptr; // 마스터 · 클린 · 둘 다 (D-118)
	QComboBox *codec_ = nullptr;
	QComboBox *quality_ = nullptr;
	QSpinBox *bitrate_ = nullptr;
	QCheckBox *hardware_ = nullptr;
	QComboBox *audio_ = nullptr;
	QComboBox *audioBitrate_ = nullptr;
	QSpinBox *split_ = nullptr;
};

class ExternalOutputDialog : public QDialog {
	Q_OBJECT

public:
	ExternalOutputDialog(core::Studio &studio, QWidget *parent = nullptr);
	void accept() override;

private:
	void fillModes(int slot);

	core::ExternalOutputs &external_;
	std::vector<core::ExternalOutputs::DeckLinkDevice> devices_;
	QCheckBox *fullscreen_ = nullptr;
	QComboBox *source_ = nullptr;
	QComboBox *ndiSource_ = nullptr;
	MultiViewEdit *multiView_ = nullptr;
	QComboBox *screen_ = nullptr;
	// DeckLink 1, 2 (D-118)
	struct DeckLinkUi {
		QCheckBox *enabled = nullptr;
		QComboBox *source = nullptr;
		QComboBox *device = nullptr;
		QComboBox *mode = nullptr;
		QComboBox *keyer = nullptr;
	};
	std::array<DeckLinkUi, 2> dl_;
	QCheckBox *ndi_ = nullptr;
	QLineEdit *ndiName_ = nullptr;
};

// ---- 개별 녹화(ISO) 설정 (D-048) ----
class IsoDialog : public QDialog {
	Q_OBJECT

public:
	IsoDialog(core::Studio &studio, QWidget *parent = nullptr);
	// vMix처럼 확인·취소가 없다: 닫으면 고른 입력이 그대로 적용된다. 바뀐 것이 있으면 Accepted
	void reject() override;

	// numbers: 입력 번호 (0 = Output). 비어 있으면 모두
	void setFolder(const QSet<int> &numbers, const std::string &folder);

signals:
	void recordSettingsRequested();

private:
	void refresh();
	void applySelection();
	void editSettings(const std::function<void(core::Outputs::IsoSettings &)> &change);
	void changeFolder();
	std::string ownFolder(int number) const;

	core::Studio &studio_;
	QPushButton *start_ = nullptr;
	QWidget *options_ = nullptr;
	QButtonGroup *format_ = nullptr;
	QComboBox *audio_ = nullptr;
	QSpinBox *split_ = nullptr;
	QPushButton *wav_ = nullptr;
	QPushButton *setup_ = nullptr;
	QPushButton *folder_ = nullptr;
	QTableWidget *table_ = nullptr;
	bool changed_ = false;
	bool loading_ = false;
};

} // namespace goyo::ui
