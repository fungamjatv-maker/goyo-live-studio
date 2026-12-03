// SPDX-License-Identifier: GPL-2.0-or-later
// libobs 스레드(렌더/오디오/시그널)에서 받은 이벤트를 UI(메인) 스레드로 넘기기 위한 함수 형식.
// core는 Qt를 모르므로, ui 계층이 Qt QueuedConnection 기반 구현을 주입한다.
#pragma once

#include <functional>

namespace goyo::core {

using MainThreadPoster = std::function<void(std::function<void()>)>;

} // namespace goyo::core
