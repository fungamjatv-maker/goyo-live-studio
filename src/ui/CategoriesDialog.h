// SPDX-License-Identifier: GPL-2.0-or-later
// vMix "Input Categories" 창: 분류 색 6개 각각에 이름을 붙인다.
// 입력 창 왼쪽 위 색 탭을 오른쪽 클릭하면 열린다. 이름을 붙인 탭은 색 위에 이름이 보인다.
#pragma once

#include "core/Input.h"

#include <QDialog>

#include <array>
#include <string>

class QLineEdit;

namespace goyo::ui {

class CategoriesDialog : public QDialog {
	Q_OBJECT

public:
	using Labels = std::array<std::string, core::Input::kColorTagCount>;

	// focus: 처음 입력 칸을 둘 분류 (오른쪽 클릭한 탭)
	CategoriesDialog(const Labels &labels, core::Input::ColorTag focus, QWidget *parent = nullptr);

	Labels labels() const;

private:
	std::array<QLineEdit *, core::Input::kColorTagCount> edits_{};
};

} // namespace goyo::ui
