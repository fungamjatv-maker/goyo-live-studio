// SPDX-License-Identifier: GPL-2.0-or-later
// 송출 창 (vMix 29 "Streaming Settings" 창과 같은 배치, D-056·D-058)
// - StreamDialog: 프로필(추가·삭제) · 목적지 1~4 번호 · 목적지(없음/플랫폼) · URL · 스트림 키 · 고급 ·
//   1번 품질 같이 쓰기 · 품질 + 톱니 · 아래 줄(모두 시작 · N번 시작 · 상태 보기 · 저장 후 닫기)
//   하단 "방송 송출" 톱니로 연다. 모달이 아니며 송출 상태를 바로 보여 준다. 한 번에 하나만.
// - QualityDialog: vMix "Streaming Quality" (영상 비트레이트 · 인코딩 크기 · 오디오 비트레이트 / 영상 / 오디오 /
//   모든 목적지 공통 설정)
// - StreamAuthDialog: vMix "Advanced" (RTMP 인증 사용자 이름 · 비밀번호)
// - StreamStatusDialog: vMix "Streaming Status" 글자 창 (목적지별 상태 · 송출 시간 · 비트레이트 · 버린 프레임 · 재접속,
//   그 아래 송출 기록) + 로그 파일 보기 · 닫기
#pragma once

#include "core/Outputs.h"

#include <QDialog>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QPlainTextEdit;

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
	void updateFieldRows();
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

	QFormLayout *form_ = nullptr;
	QPushButton *dest_[core::Outputs::kMaxChannels] = {};
	QComboBox *profile_ = nullptr;
	QPushButton *profileAdd_ = nullptr;
	QPushButton *profileRemove_ = nullptr;
	QComboBox *platform_ = nullptr;      // vMix "Destination" (첫 항목 = 없음)
	QLineEdit *server_ = nullptr;
	QLineEdit *key_ = nullptr;
	QString savedKey_; // 지금 번호의 저장된 키 (보여 주기만, 평문 파일에는 안 씀)
	QPushButton *advanced_ = nullptr;    // vMix "Advanced" (RTMP 인증)
	QString username_;                   // 고급: 사용자 이름 (저장 전)
	QString password_;                   // 고급: 새 비밀번호 (저장 전, 비어 있으면 그대로)
	bool clearPassword_ = false;
	QWidget *fieldRows_[3] = {};          // URL · 키 · 고급 줄 (목적지가 없음이면 숨김)
	QCheckBox *useMain_ = nullptr;       // vMix "Use Stream 1 Quality"
	QComboBox *canvas_ = nullptr;        // 보낼 화면: 가로 프로그램 / 세로 화면 (D-113)
	core::Outputs::StreamSettings slotQuality_; // 이 목적지만의 품질 (저장 전)
	QComboBox *quality_ = nullptr;
	QPushButton *qualityGear_ = nullptr;
	QLabel *encoder_ = nullptr;
	QPushButton *startOne_ = nullptr;
	QPushButton *startAll_ = nullptr;
};

class QualityDialog : public QDialog {
	Q_OBJECT

public:
	// shared: 모든 목적지 공통 설정(키프레임·지연·CBR)을 고칠 수 있는지 (vMix처럼 1번 품질에서만)
	// inputs: 영상 소스로 고를 수 있는 입력 (번호, 이름)
	QualityDialog(const core::Outputs::StreamSettings &initial, const QString &title, bool shared,
		      const std::vector<std::pair<int, std::string>> &inputs, QWidget *parent = nullptr);
	core::Outputs::StreamSettings result() const;

private:
	void updateProfiles();
	void updateSpeeds();

	core::Outputs::StreamSettings initial_;
	QComboBox *video_ = nullptr;   // 영상 비트레이트 (목록 + 직접 입력)
	QSpinBox *width_ = nullptr;
	QSpinBox *height_ = nullptr;
	QComboBox *audio_ = nullptr;
	QComboBox *codec_ = nullptr;
	QComboBox *profile_ = nullptr;
	QComboBox *speed_ = nullptr;
	QComboBox *aspect_ = nullptr;
	QComboBox *source_ = nullptr;
	QComboBox *track_ = nullptr;
	QComboBox *keyframe_ = nullptr;
	QComboBox *delay_ = nullptr;
	QCheckBox *cbr_ = nullptr;
	QCheckBox *strict_ = nullptr;
	QCheckBox *auto_ = nullptr; // 자동 비트레이트
};

class StreamAuthDialog : public QDialog {
	Q_OBJECT

public:
	StreamAuthDialog(const QString &username, bool hasPassword, QWidget *parent = nullptr);
	QString username() const;
	QString password() const;  // 비어 있으면 바꾸지 않음
	bool clearPassword() const; // 사용자 이름을 지우면 비밀번호도 지운다

private:
	QLineEdit *user_ = nullptr;
	QLineEdit *pass_ = nullptr;
};

class StreamStatusDialog : public QDialog {
	Q_OBJECT

public:
	StreamStatusDialog(core::Outputs &outputs, QWidget *parent = nullptr);

private:
	void tick();

	core::Outputs &outputs_;
	QPlainTextEdit *text_ = nullptr; // vMix Streaming Status: 글자 창
	struct Sample {
		uint64_t bytes = 0;
		int64_t ns = 0;
		double kbps = 0.0;
	};
	std::map<std::string, Sample> samples_;
};

} // namespace goyo::ui
