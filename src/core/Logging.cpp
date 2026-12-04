// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Logging.h"

#include <obs.h>
#include <util/base.h>
#include <util/bmem.h>
#include <util/platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace goyo::core::logging {

namespace {

constexpr const char *kAppConfigDir = "GOYO Live Studio";
constexpr size_t kMaxLogs = 10;      // OBS 프론트엔드 MaxLogs 기본값
constexpr size_t kRecentLines = 200; // 크래시 로그에 붙일 최근 로그 줄 수
constexpr size_t kLineSize = 512;

std::mutex g_mutex;
FILE *g_file = nullptr;
std::string g_logPath;

// 최근 로그 고리 버퍼 (크래시 처리기에서 잠금 없이 읽는다: 최선 노력)
std::array<std::array<char, kLineSize>, kRecentLines> g_recent{};
std::atomic<size_t> g_recentNext{0};

// 크래시 처리기에서 쓸 경로는 미리 만들어 둔다 (시그널 처리기 안에서는 메모리 할당을 피함)
char g_crashDir[1024] = {};

std::string stamp(const char *format)
{
	char buf[64];
	const std::time_t now = std::time(nullptr);
	std::tm tm{};
#ifdef _WIN32
	localtime_s(&tm, &now);
#else
	localtime_r(&now, &tm);
#endif
	std::strftime(buf, sizeof(buf), format, &tm);
	return buf;
}

std::string clockPrefix()
{
	const uint64_t ms = (os_gettime_ns() / 1000000) % 1000;
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%s.%03llu", stamp("%H:%M:%S").c_str(), (unsigned long long)ms);
	return buf;
}

const char *levelTag(int level)
{
	switch (level) {
	case LOG_ERROR:
		return "error";
	case LOG_WARNING:
		return "warning";
	case LOG_DEBUG:
		return "debug";
	default:
		return "info";
	}
}

void emit(int level, const char *message)
{
#ifdef NDEBUG
	if (level == LOG_DEBUG)
		return;
#endif
	const std::string prefix = clockPrefix();
	std::lock_guard lock(g_mutex);
	std::fprintf(stderr, "[libobs %s] %s\n", levelTag(level), message);
	std::fflush(stderr);
	if (g_file) {
		std::fprintf(g_file, "%s: %s%s\n", prefix.c_str(), level == LOG_ERROR ? "[오류] " : level == LOG_WARNING ? "[경고] " : "",
			     message);
		std::fflush(g_file);
	}
	const size_t slot = g_recentNext.fetch_add(1) % kRecentLines;
	std::snprintf(g_recent[slot].data(), kLineSize, "%s: %s", prefix.c_str(), message);
}

void logHandler(int level, const char *format, va_list args, void *)
{
	char message[8192];
	vsnprintf(message, sizeof(message), format, args);
	emit(level, message);
}

// 오래된 파일부터 지워 maxFiles개 미만으로 (OBS delete_oldest_file과 같은 규칙)
void pruneOldest(const std::string &dir, size_t keep)
{
	namespace fs = std::filesystem;
	std::error_code ec;
	std::vector<fs::path> files;
	for (const auto &entry : fs::directory_iterator(fs::path(reinterpret_cast<const char8_t *>(dir.c_str())), ec))
		if (entry.is_regular_file(ec))
			files.push_back(entry.path());
	if (files.size() < keep)
		return;
	std::sort(files.begin(), files.end(), [](const fs::path &a, const fs::path &b) {
		std::error_code e;
		return fs::last_write_time(a, e) < fs::last_write_time(b, e);
	});
	for (size_t i = 0; i + keep <= files.size(); ++i)
		fs::remove(files[i], ec);
}

std::string crashFilePath()
{
	return std::string(g_crashDir) + "/Crash " + stamp("%Y-%m-%d %H-%M-%S") + ".txt";
}

// libobs 치명 오류(bcrash) 또는 Windows 예외(obs_init_win32_crash_handler가 콜 스택을 만들어 넘김)
void crashHandler(const char *format, va_list args, void *)
{
	static char text[65536];
	vsnprintf(text, sizeof(text), format, args);
	pruneOldest(g_crashDir, kMaxLogs);
	const std::string path = crashFilePath();
	if (FILE *f = os_fopen(path.c_str(), "wb")) {
		std::fprintf(f, "GOYO LIVE STUDIO 크래시 로그\n로그 파일: %s\n\n%s\n\n---- 최근 로그 ----\n", g_logPath.c_str(), text);
		const size_t next = g_recentNext.load();
		for (size_t i = 0; i < kRecentLines; ++i) {
			const auto &line = g_recent[(next + i) % kRecentLines];
			if (line[0])
				std::fprintf(f, "%s\n", line.data());
		}
		std::fclose(f);
	}
	emit(LOG_ERROR, text);
	std::fprintf(stderr, "[goyo] 크래시 로그: %s\n", path.c_str());
	std::abort();
}

#ifndef _WIN32
// ---- POSIX 시그널 처리기: 비동기 시그널 안전 함수(open/write/backtrace_symbols_fd)만 쓴다 ----
char g_crashPath[1200] = {};
alignas(16) char g_altStack[64 * 1024];

void writeStr(int fd, const char *s)
{
	(void)!::write(fd, s, std::strlen(s));
}

void signalHandler(int sig, siginfo_t *info, void *)
{
	// 크래시가 나면 프로세스가 끝나므로 한 번 실행에 파일 하나: 이름(시작 시각)은 start()에서 미리 정해 둔다
	const int fd = ::open(g_crashPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		writeStr(fd, "GOYO LIVE STUDIO 크래시 로그 (시그널)\n시그널: ");
		writeStr(fd, sig == SIGSEGV   ? "SIGSEGV (잘못된 메모리 접근)"
			     : sig == SIGBUS  ? "SIGBUS"
			     : sig == SIGILL  ? "SIGILL"
			     : sig == SIGFPE  ? "SIGFPE"
			     : sig == SIGABRT ? "SIGABRT (abort)"
					      : "?");
		char addr[64];
		std::snprintf(addr, sizeof(addr), "\n주소: %p\n로그 파일: ", info ? info->si_addr : nullptr);
		writeStr(fd, addr);
		writeStr(fd, g_logPath.c_str());
		writeStr(fd, "\n\n---- 콜 스택 ----\n");
		void *frames[128];
		const int n = backtrace(frames, 128);
		backtrace_symbols_fd(frames, n, fd);
		writeStr(fd, "\n---- 최근 로그 ----\n");
		const size_t next = g_recentNext.load();
		for (size_t i = 0; i < kRecentLines; ++i) {
			const auto &line = g_recent[(next + i) % kRecentLines];
			if (line[0]) {
				writeStr(fd, line.data());
				writeStr(fd, "\n");
			}
		}
		::close(fd);
	}
	if (g_file)
		writeStr(fileno(g_file), "\n[크래시] 크래시 로그를 crashes 폴더에 남겼습니다\n");
	// 기본 처리로 되돌려 운영체제 크래시 보고서도 남게 한다
	std::signal(sig, SIG_DFL);
	std::raise(sig);
}

void installSignalHandlers()
{
	stack_t ss = {};
	ss.ss_sp = g_altStack;
	ss.ss_size = sizeof(g_altStack);
	sigaltstack(&ss, nullptr);
	struct sigaction sa = {};
	sa.sa_sigaction = signalHandler;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
	sigemptyset(&sa.sa_mask);
	for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT})
		sigaction(sig, &sa, nullptr);
}
#endif

std::string configSub(const char *sub)
{
	std::string name = std::string(kAppConfigDir) + (sub && *sub ? std::string("/") + sub : std::string());
	char *path = os_get_config_path_ptr(name.c_str());
	std::string result = path ? path : "";
	bfree(path);
	return result;
}

} // namespace

std::string configDir()
{
	return configSub("");
}
std::string logDir()
{
	return configSub("logs");
}
std::string crashDir()
{
	return configSub("crashes");
}
std::string currentLogPath()
{
	return g_logPath;
}

void start()
{
	const std::string logs = logDir();
	const std::string crashes = crashDir();
	os_mkdirs(logs.c_str());
	os_mkdirs(crashes.c_str());
	std::snprintf(g_crashDir, sizeof(g_crashDir), "%s", crashes.c_str());

	pruneOldest(logs, kMaxLogs);
	g_logPath = logs + "/" + stamp("%Y-%m-%d %H-%M-%S") + ".txt";
	g_file = os_fopen(g_logPath.c_str(), "ab");

#ifdef _WIN32
	// libobs가 처리되지 않은 예외의 콜 스택을 만들어 crashHandler로 넘긴다 (OBS 프론트엔드와 같음)
	obs_init_win32_crash_handler();
#else
	std::snprintf(g_crashPath, sizeof(g_crashPath), "%s/Crash %s-signal.txt", crashes.c_str(),
		      stamp("%Y-%m-%d %H-%M-%S").c_str());
	installSignalHandlers();
#endif
	base_set_log_handler(logHandler, nullptr);
	base_set_crash_handler(crashHandler, nullptr);
	blog(LOG_INFO, "로그 파일: %s", g_logPath.c_str());
}

void stop()
{
	base_set_log_handler(nullptr, nullptr);
	std::lock_guard lock(g_mutex);
	if (g_file) {
		std::fclose(g_file);
		g_file = nullptr;
	}
}

void write(int level, const char *message)
{
	emit(level, message);
}

} // namespace goyo::core::logging
