// SPDX-License-Identifier: GPL-2.0-or-later
// vMix "MultiView Layout" (D-079): MultiView 1 · 2 고르기, 배치 그림 단추, Customise Layout 창
#pragma once

#include "core/MultiView.h"

#include <QDialog>
#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QPushButton;

namespace goyo::core {
class Studio;
}

namespace goyo::ui {

// 외부 출력 설정 창 안의 한 부분. apply()를 불러야 적용된다
class MultiViewEdit : public QWidget {
	Q_OBJECT
public:
	explicit MultiViewEdit(core::Studio &studio, QWidget *parent = nullptr);
	void apply();

private:
	void refresh();

	core::Studio &studio_;
	std::array<core::multiview::Settings, core::multiview::kCount> settings_;
	int current_ = 0;
	std::array<QPushButton *, core::multiview::kCount> views_{};
	std::array<QPushButton *, core::multiview::kLayoutCount> layouts_{};
};

// Customise Layout
class MultiViewDialog : public QDialog {
	Q_OBJECT
public:
	MultiViewDialog(core::Studio &studio, const core::multiview::Settings &settings, QWidget *parent = nullptr);
	core::multiview::Settings settings() const;

private:
	struct Row {
		QWidget *number;
		QComboBox *type;
		QComboBox *input;
	};
	void load(const core::multiview::Settings &settings);
	void fillInputs(Row &row, int number);
	void showRows();
	void fillMixes(int number);

	core::Studio &studio_;
	core::multiview::Settings base_;
	QComboBox *title_;
	QComboBox *headings_;
	QComboBox *meters_;
	QComboBox *mix_;
	QCheckBox *inputsOnly_;
	QCheckBox *click_;
	std::array<Row, core::multiview::kMaxSlots> rows_{};
};

} // namespace goyo::ui
