// SPDX-License-Identifier: GPL-2.0-or-later
// vMix Input Settings 창 (D-064): General · Colour Adjust · Colour Key · Colour Correction · Effects · Position ·
// Layers · Triggers · Advanced. 바꾸면 바로 적용된다. 아래 화면에서 끌어 위치를 옮기고 Shift를 누르고 끌면 크기를 바꾼다
#pragma once

#include "core/Input.h"
#include "core/Triggers.h"

#include <QDialog>

#include <functional>
#include <optional>
#include <vector>

class QComboBox;
class QGridLayout;
class QLabel;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

class DisplayWidget;
class TabPages;
class ValueRow;

class InputSettingsDialog : public QDialog {
	Q_OBJECT
public:
	InputSettingsDialog(core::Studio &studio, core::Input *input, QWidget *parent = nullptr);
	~InputSettingsDialog() override;
	core::Input *input() const { return input_; }
	void showTab(int index);
	// 다른 입력이 지워지거나 이름이 바뀐 뒤
	void refresh();

signals:
	void changeRequested(core::Input *input); // Change: 종류별 설정 창
	void audioRequested(core::Input *input);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void buildGeneral(QWidget *page);
	void buildAdjust(QWidget *page);
	void buildKey(QWidget *page);
	void buildCorrection(QWidget *page);
	void buildEffects(QWidget *page);
	void buildPosition(QWidget *page);
	void buildLayers(QWidget *page);
	void buildTriggers(QWidget *page);
	void buildAdvanced(QWidget *page);

	using Change = std::function<void(core::Look &)>;
	void editLook(const Change &change);
	void editOptions(const std::function<void(core::InputOptions &)> &change);
	// 막대 한 줄을 Look 값에 잇는다
	ValueRow *lookRow(QGridLayout *g, int row, const QString &name, const QColor &colour, double min, double max, double def,
			  int decimals, const std::function<float &(core::Look &)> &field);
	void fillInputs(QComboBox *combo, const core::Input *current, const QString &none) const;
	void copyFrom();
	void editTrigger(int row); // -1 = 새로 만들기

	// 위치를 바꾸는 대상: -1 = Main, 0~9 = 레이어
	int target_ = -1;
	core::Placement placement() const;
	void setPlacement(const core::Placement &p);
	void setTarget(int target);
	void updateOutline();
	int hitLayer(double x, double y) const;
	void refreshEffects();
	void refreshTemplates();

	core::Studio &studio_;
	core::Input *input_;
	TabPages *tabs_;
	DisplayWidget *display_;
	QPushButton *pick_ = nullptr; // 스포이트
	QListWidget *effects_ = nullptr;
	QWidget *effectBox_ = nullptr;
	QListWidget *templates_ = nullptr;
	QTableWidget *triggers_ = nullptr;
	QComboBox *targetBox_ = nullptr;
	std::vector<std::function<void()>> reload_; // 값 → 화면
	bool loading_ = false;
	struct Drag {
		QPointF from;
		core::Placement start;
	};
	std::optional<Drag> drag_;
	static std::optional<std::pair<core::Placement, core::Border>> clipboard_;
	int layersTab_ = 0, positionTab_ = 0, keyTab_ = 0;
};

} // namespace goyo::ui
