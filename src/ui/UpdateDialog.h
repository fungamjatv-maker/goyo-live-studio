// SPDX-License-Identifier: GPL-2.0-or-later
// 업데이트 창 (설정 › 업데이트…, D-046).
// 현재 버전·엔진 버전, 업데이트 주소(웹 주소 또는 컴퓨터의 파일), 자동 확인,
// [업데이트 확인] → 새 버전·엔진·바뀐 내용 → [내려받아 설치] (진행 막대) → 앱이 다시 시작하며 바뀜.
// [이 버전 건너뛰기], [이전 버전으로 되돌리기]. 실제 설치·종료는 MainWindow가 한다 (출력 확인·저장 확인).
#pragma once

#include <QDialog>

#include <functional>

class QCheckBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTextBrowser;

namespace goyo::core {
class Updater;
} // namespace goyo::core

namespace goyo::ui {

class UpdateDialog : public QDialog {
	Q_OBJECT

public:
	UpdateDialog(core::Updater &updater, QWidget *parent = nullptr);
	~UpdateDialog() override;

	// 창을 열자마자 확인 (자동 확인에서 새 버전을 찾았을 때 등)
	void checkNow();
	// 시험용: 새 버전을 찾으면 바로 내려받아 설치
	void setAutoInstall(bool on) { autoInstall_ = on; }

signals:
	// 내려받기·검사가 끝나 설치할 준비가 됨 (MainWindow가 출력·저장 확인 뒤 도우미 실행·종료)
	void installRequested();
	void rollbackRequested();

private:
	void applyFeed();
	void onChecked(bool ok, bool available, const QString &error);
	void startDownload();
	void onDownloaded(bool ok, const QString &error);
	void setBusy(bool busy, const QString &status);
	void updateRollback();

	core::Updater &updater_;
	std::function<void(bool, bool, const QString &)> prevChecked_; // 창을 열기 전 콜백 (닫을 때 되돌림)
	QLineEdit *feed_ = nullptr;
	QCheckBox *auto_ = nullptr;
	QLabel *status_ = nullptr;
	QTextBrowser *notes_ = nullptr;
	QProgressBar *progress_ = nullptr;
	QPushButton *check_ = nullptr;
	QPushButton *install_ = nullptr;
	QPushButton *skip_ = nullptr;
	QPushButton *rollback_ = nullptr;
	QPushButton *cancel_ = nullptr;
	bool autoInstall_ = false;
};

} // namespace goyo::ui
