// SPDX-License-Identifier: GPL-2.0-or-later
// 유튜브 주소를 화면 가득 찬 재생 페이지로 바꿔, 프로그램(PGM)에 올라가면 바로 재생하게 한다 (D-052).
// 유튜브 일반 페이지는 바깥에서 "재생"만 시킬 방법이 없어서(글쇠 k·스페이스는 재생/정지 전환),
// 유튜브 IFrame 플레이어 API를 쓰는 작은 HTML을 설정 폴더에 두고 obs-browser가 그것을 열게 한다.
#pragma once

#include <string>

namespace goyo::core::browser_player {

// 유튜브 영상 주소면 true (id = 영상 ID 11자, start = 시작 초)
bool parseYouTube(const std::string &url, std::string &id, int &start);
// 재생 페이지 주소 (obs-browser의 로컬 파일 주소 http://absolute/… + ?v=ID). 페이지 파일을 없으면 만든다
std::string playerUrl(const std::string &id, int start);

} // namespace goyo::core::browser_player
