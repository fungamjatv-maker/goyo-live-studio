// SPDX-License-Identifier: GPL-2.0-or-later
// 오디오 출력의 믹스 하나를 압축하지 않은 WAV(16비트)로 저장 (vMix "WAV File Record", D-080).
// 오디오 스레드는 쌓기만 하고 파일은 우리 스레드가 쓴다. 1초마다 길이를 고쳐 쓰므로 갑자기 꺼져도 재생된다.
#pragma once

#include <obs.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace goyo::core {

class WavWriter {
public:
	// 시작하지 못하면 nullptr, error에 까닭
	static std::unique_ptr<WavWriter> start(audio_t *audio, size_t mix, const std::string &path, std::string &error);
	~WavWriter();
	WavWriter(const WavWriter &) = delete;
	WavWriter &operator=(const WavWriter &) = delete;

	// 지금부터 새 파일에 (New File Every)
	void split(const std::string &path);
	bool failed() const { return failed_; }

private:
	WavWriter() = default;
	static void captured(void *param, size_t mix, struct audio_data *data);
	void run();
	bool open(const std::string &path);
	void header();
	void close();

	audio_t *audio_ = nullptr;
	size_t mix_ = 0;
	uint32_t rate_ = 48000;
	std::atomic<bool> failed_{false};

	std::mutex mutex_;
	std::condition_variable wake_;
	std::vector<int16_t> pending_;
	size_t splitAt_ = 0;   // pending_에서 새 파일이 시작되는 자리 (nextPath_가 있을 때)
	std::string nextPath_;
	bool stop_ = false;

	// 아래는 쓰는 스레드 전용 (시작 전에는 메인)
	FILE *file_ = nullptr;
	std::string path_;
	int part_ = 1;
	uint64_t bytes_ = 0;
	std::thread thread_;
};

} // namespace goyo::core
