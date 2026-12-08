// SPDX-License-Identifier: GPL-2.0-or-later
// 다크 테마 색상과 전역 스타일시트 (vMix 화면 배치·색 기준, D-033)
#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

namespace goyo::ui::theme {

inline const QColor kWindowBg{0x1e, 0x23, 0x28};
inline const QColor kPanelBg{0x29, 0x30, 0x38};
inline const QColor kText{0xe2, 0xe2, 0xe2};
inline const QColor kTextDim{0x8c, 0x8c, 0x8c};
inline const QColor kAccent{0x3d, 0x8b, 0xfd};  // 파랑 포인트 (선택·진행)
inline const QColor kPreview{0xff, 0x8c, 0x00}; // PREVIEW 주황
inline const QColor kProgram{0x00, 0x64, 0x00}; // OUTPUT 초록

QString styleSheet();

// 앱 시작 때 한 번: 정렬 규칙을 맞춘 기본 스타일 + 전역 스타일시트
void install();

// :/icons/<name>.svg 를 지정 색으로 칠한 아이콘 (svg 안의 currentColor를 바꿈)
QIcon icon(const QString &name, const QColor &color = kText);

} // namespace goyo::ui::theme
