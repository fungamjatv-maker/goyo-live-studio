// SPDX-License-Identifier: GPL-2.0-or-later
// BUS A·B를 오디오 출력 장치로 내보내기 (vMix Audio Outputs, D-038).
// libobs 믹스 트랙(obs_add_raw_audio_callback)을 받아 링 버퍼에 쌓고, 장치 쪽(Qt Multimedia QAudioSink 콜백)이 꺼내 간다.
// libobs에는 트랙을 장치로 보내는 API가 없고(모니터링은 소스 단위), core가 Qt UI에 기대지 않도록
// Qt Multimedia는 이 파일의 구현 안에서만 쓴다. 공개 함수는 메인 스레드에서 부른다.
#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class BusOutput {
public:
	struct Device {
		std::string name;
		std::string id; // 빈 문자열 = 끔, "default" = 시스템 기본 출력
	};

	// mix: libobs 오디오 트랙 번호 (1 = BUS A, 2 = BUS B)
	explicit BusOutput(size_t mix);
	~BusOutput();
	BusOutput(const BusOutput &) = delete;
	BusOutput &operator=(const BusOutput &) = delete;

	// 출력 장치 목록 (첫 항목 = 시스템 기본 출력)
	static std::vector<Device> devices();

	// 장치로 내보내기 시작 (id가 비어 있으면 끔). 실패하면 false, error에 까닭
	bool setDevice(const std::string &name, const std::string &id, std::string &error);
	const std::string &deviceId() const { return id_; }
	const std::string &deviceName() const { return name_; }
	// 장치로 보내기 전에 곱하는 배율 (헤드폰 볼륨 다이얼). 장치를 바꿔도 유지된다
	void setGain(float gain);
	float gain() const { return gain_; }
	// 장치 출력이 멈춘 횟수(버퍼가 비어 무음을 낸 콜백 수) — 상태 확인용
	size_t underruns() const;
	// 장치가 지금까지 재생한 시간(ms)과, 마지막으로 읽은 뒤 장치로 보낸 최대 피크(0~1) — 상태 확인·시험용
	long long playedMs() const;
	float takeOutputPeak();

private:
	struct Impl;
	size_t mix_;
	std::string id_;
	std::string name_;
	float gain_ = 1.0f;
	std::unique_ptr<Impl> impl_;
};

} // namespace goyo::core
