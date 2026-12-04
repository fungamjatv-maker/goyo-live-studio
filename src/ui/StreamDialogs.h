// SPDX-License-Identifier: GPL-2.0-or-later
// 송출 창 (vMix "Streaming" 창, D-056)
// - StreamDialog: 목적지 1~5 버튼 · 프로필 · 플랫폼 · URL · 스트림 키 · 품질 · x번 시작/정지 · 모두 시작/정지 · 상태 보기
//   하단 "방송 송출" 톱니로 연다. 모달이 아니며 송출 상태를 바로 보여 준다. 한 번에 하나만.
// - QualityDialog: 송출 품질 (프리셋 · 비트레이트 · 인코딩 크기 · 코덱 · 키프레임 · 프로필 · CBR)
// - StreamStatusDialog: 목적지별 상태 · 송출 시간 · 비트레이트 · 버린 프레임 · 재접속 횟수 (1초마다)
#pragma once

#include "core/Outputs.h"

#include <QDialog>

#include <cstdint>
#include <map>
#include <string>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace goyo::ui {

class StreamDialog : public QDialog {
	Q_OBJECT

public:
	// channelId: 채널 ID면 그 목적지, "new"면 빈 목적지(새로 추가), 빈 문자열이면 1번
	StreamDialog(core::Outputs &outputs, const std::string &channelId, QWidget *parent = nullptr);

	void selectChannel(const std::string &channelId);
	// 송출 상태가 바뀌었을 때 (버튼 색·시작/정지 글자). 입력 중인 칸은 건드리지 않는다
	void refreshStatus();

signals:
	// 프로젝트에 저장되는 내용이 바뀜
	void edited();
	void statusRequested();

protected:
	void reject() override;

private:
	void loadSlot(int slot);   // 고른 목적지를 칸에 채운다
	bool commit(bool quiet);   // 칸에서 고친 내용을 저장 (quiet: 경고 창 없이)
	void platformChanged();
	void reloadProfiles();
	void reloadQuality();
	const core::Outputs::Channel *slotChannel(int slot) const;
	// 이 목적지가 1번 품질을 쓰는지 (1번은 항상)
	bool usesMain() const;
	// 지금 화면에 보이는 목적지의 품질 (1번 품질 또는 따로 정한 품질)
	core::Outputs::StreamSettings viewQuality() const;
	void setViewQuality(const core::Outputs::StreamSettings &q);

	core::Outputs &outputs_;
	int slot_ = 0;
	bool loading_ = false;
	bool dirty_ = false;
	QString lastAutoName_;

	QPushButton *dest_[core::Outputs::kMaxChannels] = {};
	QComboBox *profile_ = nullptr;
	QPushButton *profileAdd_ = nullptr;
	QPushButton *profileRename_ = nullptr;
	QPushButton *profileRemove_ = nullptr;
	QComboBox *platform_ = nullptr;
	QLineEdit *name_ = nullptr;
	QLineEdit *server_ = nullptr;
	QLineEdit *key_ = nullptr;
	QLabel *keyHint_ = nullptr;
	QCheckBox *enabled_ = nullptr;
	QCheckBox *useMain_ = nullptr;       // vMix "Use Stream 1 Quality"
	core::Outputs::StreamSettings slotQuality_; // 이 목적지만의 품질 (저장 전)
	QComboBox *quality_ = nullptr;
	QPushButton *qualityGear_ = nullptr;
	QLabel *encoder_ = nullptr;
	QLabel *slotState_ = nullptr;
	QPushButton *startOne_ = nullptr;
	QPushButton *clear_ = nullptr;
	QPushButton *startAll_ = nullptr;
	QPushButton *stopAll_ = nullptr;
};

class QualityDialog : public QDialog {
	Q_OBJECT

public:
	QualityDialog(const core::Outputs::StreamSettings &initial, const QString &title, QWidget *parent = nullptr);
	core::Outputs::StreamSettings result() const;

private:
	void applyPreset();
	void markCustom();
	void updateProfiles();
	void updateSpeeds();

	core::Outputs::StreamSettings initial_;
	bool loading_ = false;
	QComboBox *fps_ = nullptr;
	QComboBox *speed_ = nullptr;
	QCheckBox *strict_ = nullptr;
	QSpinBox *delay_ = nullptr;
	QComboBox *preset_ = nullptr;
	QSpinBox *video_ = nullptr;
	QComboBox *audio_ = nullptr;
	QComboBox *size_ = nullptr;
	QComboBox *codec_ = nullptr;
	QSpinBox *keyframe_ = nullptr;
	QComboBox *profile_ = nullptr;
	QCheckBox *cbr_ = nullptr;
};

class StreamStatusDialog : public QDialog {
	Q_OBJECT

public:
	StreamStatusDialog(core::Outputs &outputs, QWidget *parent = nullptr);

private:
	void tick();

	core::Outputs &outputs_;
	QTableWidget *table_ = nullptr;
	QLabel *summary_ = nullptr;
	struct Sample {
		uint64_t bytes = 0;
		int64_t ns = 0;
		double kbps = 0.0;
	};
	std::map<std::string, Sample> samples_;
};

} // namespace goyo::ui
