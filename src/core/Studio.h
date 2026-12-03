// SPDX-License-Identifier: GPL-2.0-or-later
// 작업 중인 제작(프로젝트) 상태: 입력 목록 + 스위처 + 오버레이 채널.
// libobs가 시작된 뒤 만들고, obs_shutdown 전에 파괴해야 한다.
// 모든 공개 함수는 UI(메인) 스레드에서 호출해야 한다.
#pragma once

#include "core/Input.h"
#include "core/MainThread.h"
#include "core/Overlays.h"
#include "core/Switcher.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class Studio {
public:
	static constexpr int kMaxQuickInputs = 8; // 전환 패널 번호 버튼 수
	static constexpr const char *kProjectExtension = "goyo";

	explicit Studio(MainThreadPoster post);
	~Studio();

	Studio(const Studio &) = delete;
	Studio &operator=(const Studio &) = delete;

	// 새 입력을 다음 빈 번호로 만든다. settings가 nullptr이면 종류별 기본 설정
	Input *createInput(Input::Kind kind, const std::string &name, obs_data_t *settings = nullptr);
	Input *addInput(std::unique_ptr<Input> input);
	// 스위처·오버레이에서 뗀 뒤 해제한다. UI는 onInputsChanged 전에 이 입력을 쓰는 화면을 정리해야 하므로
	// onInputRemoving이 먼저 호출된다
	void removeInput(Input *input);
	void renameInput(Input *input, const std::string &name);
	void setFavorite(Input *input, bool favorite);
	// 모든 입력 삭제 (새 프로젝트)
	void clear();

	Input *inputByNumber(int number) const;
	const std::vector<std::unique_ptr<Input>> &inputs() const { return inputs_; }
	int nextInputNumber() const;

	Switcher &switcher() { return *switcher_; }
	Overlays &overlays() { return *overlays_; }

	// 프로젝트 파일(JSON) 저장/열기. 실패하면 false와 오류 설명
	bool saveProject(const std::string &path, std::string &error) const;
	bool loadProject(const std::string &path, std::string &error);

	// 개발용 테스트 입력 2개 (단색, 미디어 파일). mediaPath가 없으면 두 번째도 단색
	void createTestInputs(const std::string &mediaPath);

	// 입력이 해제되기 직전 (UI가 이 입력을 쓰는 화면·미터를 떼야 함)
	std::function<void(Input *)> onInputRemoving;
	// 입력 목록이나 입력 이름·즐겨찾기가 바뀐 뒤
	std::function<void()> onInputsChanged;

private:
	void notifyInputs();

	// 선언 순서 주의: overlays_, switcher_가 inputs_보다 먼저 파괴되어야 한다
	std::vector<std::unique_ptr<Input>> inputs_;
	std::unique_ptr<Switcher> switcher_;
	std::unique_ptr<Overlays> overlays_;
};

} // namespace goyo::core
