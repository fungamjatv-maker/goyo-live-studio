// SPDX-License-Identifier: GPL-2.0-or-later
// 영상 파일이 프로그레시브인지 인터레이스인지 알아낸다 (D-088). 앞의 몇 장을 풀어 보고 프레임마다 적힌 표시를 센다.
// 파일을 읽는 동안 화면이 멈추지 않게 따로 읽고, 결과는 부르는 쪽이 가져간다
#pragma once

#include <atomic>
#include <memory>
#include <string>

namespace goyo::core::scan {

enum class Type { Pending, Unknown, Progressive, TopFirst, BottomFirst };

inline bool isInterlaced(Type t)
{
	return t == Type::TopFirst || t == Type::BottomFirst;
}

// 바로 읽는다 (오래 걸리면 10초에서 그만두고 Unknown)
Type detect(const std::string &file);

// 다른 스레드에서 읽는다. 끝나면 값이 Pending이 아니게 된다. 같은 파일(크기 · 고친 때가 같음)은 다시 읽지 않는다
std::shared_ptr<std::atomic<Type>> start(const std::string &file);

} // namespace goyo::core::scan
