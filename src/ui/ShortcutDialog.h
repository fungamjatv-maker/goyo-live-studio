// SPDX-License-Identifier: GPL-2.0-or-later
// vMix "Add Shortcut" 창 (D-074): 키 하나 → 기능 하나. 기능이 여러 개인 것은 매크로 창에서 고친다
#pragma once

#include "core/Macros.h"

#include <QDialog>

class QComboBox;
class QKeySequenceEdit;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

// 단계 하나의 값을 글자로 (Fade, Overlay 1, 1000 ms, 80%)
QString stepValueText(const core::Macros::Step &step);

// 동작이 향하는 Mix (vMix: 1 = 본 출력, 2부터 Mix 입력, D-083)
QString mixText(const core::Macros::Step &step);
void fillMixes(QComboBox *combo, const core::Studio &studio, const core::Macros::Step &step);
void readMix(const QComboBox *combo, bool used, core::Macros::Step &step);

class ShortcutDialog : public QDialog {
	Q_OBJECT
public:
	ShortcutDialog(core::Studio &studio, const core::Macros::Macro &macro, bool adding, QWidget *parent = nullptr);
	core::Macros::Macro macro() const;

private:
	void showFields();

	core::Macros::Macro macro_;
	QKeySequenceEdit *key_;
	QComboBox *function_, *input_, *choice_, *mix_;
	QSpinBox *number_;
	QLabel *inputLabel_, *valueLabel_, *mixLabel_;
	QLineEdit *title_;
	core::Macros::Value shown_ = core::Macros::Value::None;
};

} // namespace goyo::ui
