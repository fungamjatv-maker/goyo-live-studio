// SPDX-License-Identifier: GPL-2.0-or-later
// 화면 처리·전환 효과 자동 시험 (--picture-test <폴더>): 픽셀을 재고, 전환 효과마다 중간 화면을 그림으로 남긴다
#pragma once

#include <QString>

namespace goyo::core {
class Studio;
}

namespace goyo::ui {
// 이벤트 루프 안에서 부른다. 끝나면 실패 개수로 종료한다
void runPictureTest(core::Studio &studio, const QString &folder);
} // namespace goyo::ui
