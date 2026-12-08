// SPDX-License-Identifier: GPL-2.0-or-later
// vMix "Input Categories" 창: 기본 분류 7개(전체 포함)의 이름, 사용자 분류 16개의 켜기 · 색 · 이름.
// 입력 창 왼쪽 위 색 탭을 오른쪽 클릭하면 열린다. 이름을 붙인 탭은 색 위에 이름이 보인다.
#pragma once

#include "core/Studio.h"

#include <QDialog>

#include <array>

class QCheckBox;
class QLineEdit;

namespace goyo::ui {

class ColourButton;

class CategoriesDialog : public QDialog {
	Q_OBJECT

public:
	// focus: 처음 입력 칸을 둘 분류 (오른쪽 클릭한 탭)
	CategoriesDialog(const core::Studio::Categories &categories, int focus, QWidget *parent = nullptr);

	core::Studio::Categories categories() const;

private:
	std::array<QLineEdit *, core::Input::kColorTagCount> edits_{};
	std::array<QCheckBox *, core::Input::kColorTagCount> checks_{};   // 사용자 분류만
	std::array<ColourButton *, core::Input::kColorTagCount> colours_{}; // 사용자 분류만
};

} // namespace goyo::ui
