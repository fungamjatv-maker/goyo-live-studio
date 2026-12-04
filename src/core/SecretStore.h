// SPDX-License-Identifier: GPL-2.0-or-later
// 비밀값(스트림 키 등) 저장소. 평문 파일에 저장하지 않는다 (CLAUDE.md 절대 규칙).
// macOS: 키체인 (Security.framework, 일반 암호 항목)
// Windows: 자격 증명 관리자 (CredWrite/CredRead, 일반 자격 증명)
// 키 이름은 송출 채널 ID 같은 앱 내부 식별자. 값은 UTF-8 문자열.
#pragma once

#include <string>

namespace goyo::core::secret {

// 저장(있으면 덮어씀). 실패하면 false와 오류 설명
bool store(const std::string &key, const std::string &value, std::string &error);
// 읽기. 없으면 false (error는 비움), 읽기 실패면 false와 오류 설명
bool load(const std::string &key, std::string &value, std::string &error);
// 있는지만 확인 (값을 읽지 않으므로 키체인 접근 허용 창이 뜨지 않는다)
bool exists(const std::string &key);
// 지우기 (없어도 성공)
bool remove(const std::string &key, std::string &error);

} // namespace goyo::core::secret
