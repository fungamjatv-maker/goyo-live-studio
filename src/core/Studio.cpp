// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Studio.h"

#include <util/platform.h>

#include <algorithm>

namespace goyo::core {

Studio::Studio(MainThreadPoster post) : switcher_(std::make_unique<Switcher>(std::move(post))) {}

Studio::~Studio()
{
	// 출력 채널에서 전환을 먼저 떼고, 그다음 입력을 해제한다
	switcher_.reset();
	inputs_.clear();
}

Input *Studio::addInput(std::unique_ptr<Input> input)
{
	if (!input)
		return nullptr;
	inputs_.push_back(std::move(input));
	return inputs_.back().get();
}

Input *Studio::inputByNumber(int number) const
{
	auto it = std::find_if(inputs_.begin(), inputs_.end(),
			       [number](const std::unique_ptr<Input> &in) { return in->number() == number; });
	return it == inputs_.end() ? nullptr : it->get();
}

int Studio::nextInputNumber() const
{
	int n = 1;
	while (inputByNumber(n))
		++n;
	return n;
}

void Studio::createTestInputs(const std::string &mediaPath)
{
	// 색상 형식은 0xAABBGGRR
	Input *first = addInput(Input::createColor(nextInputNumber(), "컬러 · 테스트", 0xFF8A3C6E));

	Input *second = nullptr;
	if (!mediaPath.empty() && os_file_exists(mediaPath.c_str()))
		second = addInput(Input::createMedia(nextInputNumber(), "미디어 · 테스트 패턴", mediaPath, true));
	if (!second)
		second = addInput(Input::createColor(nextInputNumber(), "컬러 · 주황", 0xFF1C7CF0));

	// 시작 상태: 1번이 프로그램, 2번이 프리뷰
	if (first) {
		switcher_->setPreview(first);
		switcher_->cut();
	}
	if (second)
		switcher_->setPreview(second);
}

} // namespace goyo::core
