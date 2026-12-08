// SPDX-License-Identifier: GPL-2.0-or-later
// vMix Settings 창 (D-068): 왼쪽 탭 + 흰 페이지, 왼쪽 아래 Import · Export · Default, 아래 OK · Cancel.
// OK를 눌러야 저장된다. Recording · External Output은 각 톱니 창과 같은 화면을 그대로 넣는다
#pragma once

#include "core/Macros.h"

#include <QDialog>

#include <functional>
#include <vector>

class QGridLayout;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class TabPages;

class SettingsDialog : public QDialog {
	Q_OBJECT
public:
	// 사람이 고치는 값은 창이 저장하고, 화면에 반영하는 일은 MainWindow가 한다
	struct Hooks {
		// 헤드폰 · BUS 장치: bus -1 = 헤드폰, 0 = MASTER, 1 = A, 2 = B
		std::function<bool(int bus)> busEnabled; // 장치 없이 켠 버스
		std::function<void(int bus, const QString &name, const QString &id)> setAudioDevice;
		std::function<void()> showUpdate;
		std::function<void()> showShortcuts;
	};
	SettingsDialog(core::Studio &studio, Hooks hooks, QWidget *parent = nullptr);
	void accept() override;
	void showTab(int index);
	// 출력 크기 · 프레임 속도를 바꿈 (다시 시작해야 적용)
	bool needsRestart() const { return restart_; }

signals:
	void replaced(); // Import · Default로 설정이 통째로 바뀜

private:
	QGridLayout *grid(QWidget *page);
	void buildDisplay(QWidget *page);
	void buildOptions(QWidget *page);
	void buildAudio(QWidget *page);
	void buildAudioOutputs(QWidget *page);
	void buildWeb(QWidget *page);
	void buildShortcuts(QWidget *page);
	void buildAlerts(QWidget *page);
	void buildAbout(QWidget *page);
	// 다른 창을 페이지 안에 넣는다 (그 창의 OK · Cancel은 숨김)
	void embed(QWidget *page, QDialog *dialog);

	core::Studio &studio_;
	Hooks hooks_;
	TabPages *tabs_;
	std::vector<QDialog *> embedded_;
	std::vector<std::function<void()>> apply_;
	std::vector<core::Macros::Macro> shortcuts_; // OK를 누를 때까지의 사본
	bool shortcutsChanged_ = false;
	bool restart_ = false;
};

} // namespace goyo::ui
