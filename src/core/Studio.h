// SPDX-License-Identifier: GPL-2.0-or-later
// 작업 중인 제작(프로젝트) 상태: 입력 목록 + 스위처.
// libobs가 시작된 뒤 만들고, obs_shutdown 전에 파괴해야 한다.
#pragma once

#include "core/Input.h"
#include "core/MainThread.h"
#include "core/Switcher.h"

#include <memory>
#include <string>
#include <vector>

namespace goyo::core {

class Studio {
public:
	static constexpr int kMaxQuickInputs = 8; // 전환 패널 번호 버튼 수

	explicit Studio(MainThreadPoster post);
	~Studio();

	Studio(const Studio &) = delete;
	Studio &operator=(const Studio &) = delete;

	Input *addInput(std::unique_ptr<Input> input);
	Input *inputByNumber(int number) const;
	const std::vector<std::unique_ptr<Input>> &inputs() const { return inputs_; }
	int nextInputNumber() const;

	Switcher &switcher() { return *switcher_; }

	// 개발용 테스트 입력 2개 (단색, 미디어 파일). mediaPath가 없으면 두 번째도 단색
	void createTestInputs(const std::string &mediaPath);

private:
	// 선언 순서 주의: switcher_가 inputs_보다 먼저 파괴되어야 한다
	std::vector<std::unique_ptr<Input>> inputs_;
	std::unique_ptr<Switcher> switcher_;
};

} // namespace goyo::core
