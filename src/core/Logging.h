// SPDX-License-Identifier: GPL-2.0-or-later
// 일반 로그·크래시 로그 파일 (6단계, D-026). OBS 프론트엔드와 같은 방식:
// - 일반 로그: <설정 폴더>/logs/yyyy-MM-dd HH-mm-ss.txt, 각 줄 앞에 시각. 최근 10개만 남긴다 (OBS MaxLogs 기본값)
// - 크래시 로그: <설정 폴더>/crashes/Crash yyyy-MM-dd HH-mm-ss.txt
//   · libobs 치명 오류(bcrash) → base_set_crash_handler
//   · macOS: SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGABRT 시그널 처리기 (별도 스택, 콜 스택 + 최근 로그 200줄)
//   · Windows: SetUnhandledExceptionFilter (예외 코드·주소 + 미니덤프 .dmp)
// 설정 폴더: macOS ~/Library/Application Support/GOYO Live Studio, Windows %APPDATA%\GOYO Live Studio
#pragma once

#include <string>

namespace goyo::core::logging {

// libobs 시작 전에 호출. 로그 파일을 열고 libobs 로그 처리기·크래시 처리기를 설치한다
void start();
// libobs 종료 뒤 호출 (로그 파일 닫기)
void stop();

// 앱 코드의 로그 (Qt 메시지 등). 어느 스레드에서든 호출 가능
void write(int level, const char *message);

std::string configDir();
std::string logDir();
std::string crashDir();
std::string currentLogPath();

} // namespace goyo::core::logging
