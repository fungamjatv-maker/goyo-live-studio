// SPDX-License-Identifier: GPL-2.0-or-later
// vMix식 오디오 믹서 (설계: DECISIONS.md D-024).
//
// libobs는 출력 채널(프로그램 0, 오버레이 1~8)에 매달린 소스 트리만 믹스한다.
// - AFV 켜진 입력: 프로그램·오버레이에 올라가 있을 때만 그 경로로 소리가 난다 (전환 효과와 함께 페이드)
// - AFV 꺼진 입력: "오디오 버스 장면"(출력 채널 kChannel)에 내용 소스를 항목으로 넣어 항상 믹스한다.
//   이 장면에는 영상을 그리지 않는 필터를 달아 화면에는 아무것도 나오지 않는다.
//   같은 입력이 프로그램에도 있으면 libobs가 중복을 알아채고 한 번만 믹스한다 (obs-audio.c push_audio_tree2).
// - 버스(MASTER/BUS A ~ D) = libobs 오디오 트랙 1 ~ 5. libobs의 트랙은 6개뿐이라 vMix의 E ~ G는 없다 (D-081)
//   MASTER: 입력 내용 소스 자체를 트랙 1에 (obs_source_set_audio_mixers)
//   BUS A ~ D: 입력마다 "버스 보내기" 소스(우리 코드, goyo_bus_send)를 두고, 입력의 소리를 오디오 콜백으로 받아
//   그대로 내보낸다. 보내기 소스는 트랙 2 ~ 5에만 섞이고 볼륨 = 입력 페이더 × 버스 믹서 (D-037).
// - 버스 페이더·음소거·설정(EQ·컴프레서 등)은 섞인 뒤 BusAudio에서 건다 (D-072). 마스터는 BUS A ~ D에 걸리지 않는다 (vMix와 같음).
//   버스의 M 단추를 켜면 그 버스의 결과가 MASTER와 헤드폰에도 섞인다
// - 헤드폰 = 우리 헤드폰 믹스 (트랙 6, D-040). 입력마다 헤드폰 보내기 소스를 두어
//   솔로가 없으면 MASTER로 나가는 입력 전체(마스터 페이더·음소거 따름), 솔로가 있으면 솔로 입력만 (AFL: 페이더 뒤, 음소거여도 들림).
//   트랙 6을 BusOutput으로 헤드폰 장치에 재생하고, 헤드폰 볼륨은 그 출력에만 곱한다 (libobs 모니터링은 쓰지 않음)
// 모든 공개 함수는 메인 스레드에서 호출한다. 버스 미터 값은 오디오 스레드가 원자 변수에만 쓴다.
#pragma once

#include "core/BusAudio.h"
#include "core/BusOutput.h"

#include <obs.hpp>

#include <array>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace goyo::core {

class Input;

class AudioMixer {
public:
	// 오디오 버스 장면을 올리는 libobs 출력 채널 (0 = 프로그램, 1~8 = 오버레이)
	static constexpr uint32_t kChannel = 9;
	static constexpr int kBusCount = AudioOptions::kBuses; // MASTER, BUS A ~ D (= 트랙 1~5)
	static const char *busLabel(int bus); // "Master", "Bus A" …
	static char busLetter(int bus) { return "MABCD"[bus]; }
	static constexpr size_t kHeadphoneMix = BusAudio::kHeadphones; // 헤드폰 믹스 = 트랙 6 (녹화·송출에는 쓰지 않음)
	static constexpr int kSendCount = kBusCount; // 입력마다 보내기: BUS A ~ D, 헤드폰 (보내기 i = 트랙 i + 2)
	static constexpr float kSilenceDb = -100.0f;

	AudioMixer();
	~AudioMixer();
	AudioMixer(const AudioMixer &) = delete;
	AudioMixer &operator=(const AudioMixer &) = delete;

	// 입력 등록/해제. 해제는 입력이 지워지기 전에 호출해야 한다
	void addInput(Input *input);
	void forgetInput(Input *input);
	// 입력의 AFV·버스·볼륨·모니터링 상태를 libobs에 반영
	void apply(Input *input);
	// 솔로·헤드폰 상태가 바뀐 뒤 모든 입력의 모니터링을 다시 정한다
	void updateMonitoring();

	// 오디오 싱크 보정 (D-027): 모든 입력의 소리를 이만큼 늦춘다.
	// 우리 코드의 오디오 지연 필터(goyo_audio_delay_filter)가 샘플을 버퍼에 잡아 두었다가 내보낸다
	// (obs_source_set_sync_offset은 타임스탬프만 옮겨 libobs 시간 맞춤에 흡수되는 경우가 있어 쓰지 않음).
	// 영상이 렌더 경로에서 늦게 나오는 만큼을 맞추는 값으로, 마스터 프레임 속도마다 다르다. 기본은 자동 (D-093)
	// 자동일 때 카메라처럼 프레임을 쌓지 않고 바로 보여 주는 입력(live)은 한 프레임 적게 늦춘다 (D-095)
	static int autoSyncOffsetMs(bool live = false); // 지금 프레임 속도에 맞는 값
	int syncOffsetMs() const { return syncOffsetMs_; }
	int syncOffsetMs(const Input *input) const; // 이 입력에 쓰는 값 (입력의 지연은 빼고)
	bool isSyncAuto() const { return syncAuto_; }
	void setSyncOffsetMs(int ms); // 0 ~ 1000, 직접 정함
	void setSyncAuto();           // 프레임 속도가 바뀐 뒤에도 부른다
	// BUS A ~ D 볼륨 (bus 1 = A …, 선형 배율). 0(MASTER)은 masterVolume
	float busVolume(int bus) const;
	void setBusVolume(int bus, float mul);
	// 버스를 MASTER와 헤드폰에도 섞기 (vMix 버스 아래 M 단추)
	bool busToMaster(int bus) const { return bus > 0 && bus < kBusCount && toMaster_[size_t(bus)]; }
	void setBusToMaster(int bus, bool on);
	float masterVolume() const { return master_; }
	void setMasterVolume(float mul);
	// 마스터 소리 끄기 (vMix MASTER 스피커 버튼). 헤드폰도 같이 조용해진다 (BUS A ~ D는 그대로)
	bool isMasterMuted() const { return masterMuted_; }
	void setMasterMuted(bool muted);

	// Fade To Black에 맞춰 MASTER와 헤드폰 소리를 ms에 걸쳐 끄고 켠다 (vMix "Fade To Black includes Audio")
	void setBlack(bool black, int ms);
	// MASTER 장치와 헤드폰 장치가 같으면 헤드폰만 낸다 (vMix와 같음). 장치를 바꾼 뒤 부른다
	void syncMasterOutput();

	// 헤드폰 장치 (BusOutput과 같은 장치 목록). id가 비어 있으면 끔. 실패하면 false, error에 까닭
	using Device = BusOutput::Device;
	static std::vector<Device> monitoringDevices() { return BusOutput::devices(); }
	const std::string &monitoringDeviceId() const { return headphones_->deviceId(); }
	bool setMonitoringDevice(const std::string &name, const std::string &id, std::string &error);
	// 헤드폰 볼륨 (선형 배율 0~1, 헤드폰 출력에만)
	float headphoneVolume() const { return headphones_->gain(); }
	void setHeadphoneVolume(float mul) { headphones_->setGain(mul); }
	BusOutput &headphoneOutput() { return *headphones_; }

	// 버스 출력 장치 (bus 0 = MASTER, 1 = A …). 장치 선택은 앱 설정에 저장 (UI가 맡음)
	BusOutput &busOutput(int bus) { return *busOutputs_[size_t(bus)]; }
	const BusOutput &busOutput(int bus) const { return *busOutputs_[size_t(bus)]; }

	// 버스 오디오 설정 (bus 0 = MASTER, 1 = A …, D-072).
	// 채널 · 채널 믹서 · 게인 · 자동 게인 · 지연 · EQ · 컴프레서 · 노이즈 게이트만 쓴다 (나머지 항목은 입력 전용)
	const AudioOptions &busOptions(int bus) const { return busOptions_[size_t(bus)]; }
	void setBusOptions(int bus, const AudioOptions &options);
	const input_audio::PostState &busState(int bus) const { return buses_.state(bus); }
	PluginChain &busPlugins(int bus) { return buses_.plugins(bus); }

	// 마지막 읽은 뒤의 버스 최대 피크 dBFS를 돌려주고 초기화. reader: 0 = 믹서 스트립, 1 = 설정 창, 2 = MultiView
	void takeBusPeaks(int bus, float &leftDb, float &rightDb, int reader = 0);
	void takeBusPrePeaks(int bus, float &leftDb, float &rightDb);     // 처리 전
	void takeBusChannelPeaks(int bus, float &leftDb, float &rightDb); // 채널 믹서 뒤
	// MASTER 최대 피크 (소리 경고용, 미터와 따로 센다)
	float takeAlertPeak();

private:
	// 입력 하나 → 버스 하나 또는 헤드폰 보내기
	struct BusSend;
	static void sendAudio(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	void addSends(Input *input);
	void applyDelay(Input *input);
	void removeSends(Input *input);
	// 보내기 볼륨·열림(버스 버튼) 다시 맞추기
	void syncSends(Input *input);
	bool anySolo() const;
	// 버스 페이더와 헤드폰 처리 다시 맞추기
	void syncBuses();

	BusAudio buses_; // 장치 출력(BusOutput)보다 나중에 파괴
	std::array<AudioOptions, kBusCount> busOptions_;

	OBSSceneAutoRelease scene_; // 오디오 버스 장면 (소유)
	OBSSourceAutoRelease filter_; // 영상을 그리지 않는 필터 (소유)
	std::map<Input *, obs_sceneitem_t *> items_; // 장면 항목은 장면이 소유
	std::map<Input *, OBSSourceAutoRelease> delays_; // 입력마다 오디오 지연 필터 (소유)
	std::map<Input *, std::array<std::unique_ptr<BusSend>, kSendCount>> sends_; // 입력마다 BUS A ~ D·헤드폰 보내기 (소유)
	std::array<float, kBusCount> busVolume_;
	std::array<bool, kBusCount> toMaster_{};
	std::array<std::unique_ptr<BusOutput>, kBusCount> busOutputs_;
	bool black_ = false;
	std::unique_ptr<BusOutput> headphones_;
	float master_ = 1.0f;
	bool masterMuted_ = false;
	void applySyncOffset(int ms);
	int syncOffsetMs_ = autoSyncOffsetMs();
	bool syncAuto_ = true;
};

} // namespace goyo::core
