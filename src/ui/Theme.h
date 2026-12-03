// SPDX-License-Identifier: GPL-2.0-or-later
// 다크 테마 색상과 전역 스타일시트 (docs/design.png 기준)
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace goyo::ui::theme {

inline const QColor kWindowBg{0x12, 0x13, 0x1a};
inline const QColor kPanelBg{0x1b, 0x1d, 0x26};
inline const QColor kText{0xe8, 0xea, 0xf0};
inline const QColor kTextDim{0x9a, 0x9f, 0xae};
inline const QColor kAccent{0x8b, 0x5c, 0xf6};  // 보라 포인트
inline const QColor kPreview{0xf0, 0x7d, 0x0a}; // PREVIEW 주황
inline const QColor kProgram{0x2e, 0xa0, 0x3c}; // PROGRAM 초록

QString styleSheet();

// :/icons/<name>.svg 를 지정 색으로 칠한 아이콘 (svg 안의 currentColor를 바꿈)
QIcon icon(const QString &name, const QColor &color = kText);

} // namespace goyo::ui::theme
