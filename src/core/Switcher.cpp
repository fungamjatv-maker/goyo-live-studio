// SPDX-License-Identifier: GPL-2.0-or-later
// 전환 처리 방식은 OBS Studio 프론트엔드(frontend/widgets/OBSBasic_Transitions.cpp)를 참고:
// - 출력 채널 0에 전환 소스를 연결하고, 전환 종류를 바꿀 때는 obs_transition_swap_begin/end 사용
// - T-bar는 OBS_TRANSITION_MODE_MANUAL + obs_transition_set_manual_time
// - FTB는 대상 소스 없이(nullptr) 페이드 전환
#include "core/Switcher.h"
#include "core/Input.h"

#include <algorithm>

namespace goyo::core {

namespace {

constexpr const char *kVideoStopSignal = "transition_video_stop";

obs_source_t *createTransition(const char *id, const char *name)
{
	return obs_source_create_private(id, name, nullptr);
}

const char *lumaImageFor(Switcher::WipeStyle style)
{
	switch (style) {
	case Switcher::WipeStyle::TopToBottom:
		return "linear-v.png";
	case Switcher::WipeStyle::Diagonal:
		return "linear-topleft.png";
	case Switcher::WipeStyle::Iris:
		return "iris.png";
	case Switcher::WipeStyle::LeftToRight:
	default:
		return "linear-h.png";
	}
}

} // namespace

Switcher::Switcher(MainThreadPoster post) : post_(std::move(post)), alive_(std::make_shared<int>(0))
{
	cut_ = createTransition("cut_transition", "goyo-cut");
	fade_ = createTransition("fade_transition", "goyo-fade");
	fadeBlack_ = createTransition("fade_to_color_transition", "goyo-fade-black");
	wipe_ = createTransition("wipe_transition", "goyo-wipe");
	setWipeStyle(wipeStyle_);

	for (obs_source_t *tr : {cut_.Get(), fade_.Get(), fadeBlack_.Get(), wipe_.Get()}) {
		if (tr)
			signal_handler_connect(obs_source_get_signal_handler(tr), kVideoStopSignal,
					       &Switcher::videoStopSignal, this);
	}

	current_ = fade_;
	obs_set_output_source(0, current_);
}

Switcher::~Switcher()
{
	for (obs_source_t *tr : {cut_.Get(), fade_.Get(), fadeBlack_.Get(), wipe_.Get()}) {
		if (tr)
			signal_handler_disconnect(obs_source_get_signal_handler(tr), kVideoStopSignal,
						  &Switcher::videoStopSignal, this);
	}
	alive_.reset();
	obs_set_output_source(0, nullptr);
	current_ = nullptr;
}

// 전환 종료 시그널은 그래픽 스레드에서 오므로 메인 스레드로 넘긴다
void Switcher::videoStopSignal(void *param, calldata_t *)
{
	auto *self = static_cast<Switcher *>(param);
	std::weak_ptr<int> alive = self->alive_;
	self->post_([alive, self]() {
		if (alive.lock())
			self->onTransitionVideoStopped();
	});
}

obs_source_t *Switcher::transitionFor(Effect effect) const
{
	switch (effect) {
	case Effect::Cut:
		return cut_;
	case Effect::Fade:
		return fadeStyle_ == FadeStyle::ThroughBlack ? fadeBlack_.Get() : fade_.Get();
	case Effect::Wipe:
		return wipe_;
	case Effect::Merge:
	default:
		return nullptr;
	}
}

bool Switcher::activate(obs_source_t *transition)
{
	if (!transition)
		return false;
	if (transition == current_)
		return true;
	if (current_ && obs_transition_is_active(current_))
		return false;

	// OBSBasic::SetTransition 과 같은 방식: 현재 화면을 새 전환으로 넘긴다
	obs_transition_swap_begin(transition, current_);
	obs_set_output_source(0, transition);
	obs_transition_swap_end(transition, current_);
	current_ = transition;
	return true;
}

bool Switcher::startTransition(obs_source_t *transition, obs_source_t *target)
{
	if (!activate(transition))
		return false;
	return obs_transition_start(transition, OBS_TRANSITION_MODE_AUTO, (uint32_t)durationMs_, target);
}

void Switcher::setPreview(Input *input)
{
	if (preview_ == input)
		return;
	preview_ = input;
	notify();
}

void Switcher::forgetInput(Input *input)
{
	if (!input)
		return;
	if (preview_ == input)
		preview_ = nullptr;
	if (pending_ == input)
		pending_ = nullptr;
	if (beforeBlack_ == input)
		beforeBlack_ = nullptr;
	if (program_ == input) {
		program_ = nullptr;
		if (current_)
			obs_transition_set(current_, nullptr);
	}
	notify();
}

void Switcher::restore(Input *program, Input *preview)
{
	transitioning_ = false;
	manualActive_ = false;
	manualPos_ = 0.0f;
	black_ = false;
	goingBlack_ = false;
	keepPreview_ = false;
	pending_ = nullptr;
	beforeBlack_ = nullptr;
	program_ = program;
	preview_ = preview;
	if (current_)
		obs_transition_set(current_, program_ ? program_->source() : nullptr);
	notify();
}

void Switcher::cut()
{
	if (isTransitioning() || !preview_ || !current_)
		return;

	// 애니메이션 없이 즉시 교체 (OBS의 force 전환과 동일)
	blog(LOG_INFO, "[switcher] CUT → '%s'", preview_->name().c_str());
	obs_transition_set(current_, preview_->source());
	pending_ = preview_;
	finishSwitch();
}

void Switcher::autoTransition(Effect effect)
{
	if (effect == Effect::Cut) {
		cut();
		return;
	}
	if (!isEffectAvailable(effect) || isTransitioning() || !preview_)
		return;

	if (!startTransition(transitionFor(effect), preview_->source())) {
		blog(LOG_WARNING, "[switcher] 전환 시작 실패");
		return;
	}
	blog(LOG_INFO, "[switcher] %s 전환 → '%s' (%d ms)", obs_source_get_id(current_), preview_->name().c_str(),
	     durationMs_);

	lastEffect_ = effect;
	pending_ = preview_;
	transitioning_ = true;
	notify();
}

void Switcher::setWipeStyle(WipeStyle style)
{
	wipeStyle_ = style;
	if (!wipe_)
		return;
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "luma_image", lumaImageFor(style));
	obs_source_update(wipe_, settings);
}

void Switcher::setManualPosition(float t)
{
	t = std::clamp(t, 0.0f, 1.0f);

	if (!manualActive_) {
		if (transitioning_ || !preview_ || t <= 0.0f)
			return;

		// T-bar에는 CUT이 의미가 없으므로 마지막으로 쓴 효과(기본 FADE)를 쓴다
		obs_source_t *tr = transitionFor(lastEffect_ == Effect::Cut ? Effect::Fade : lastEffect_);
		if (!tr || !activate(tr))
			return;

		obs_transition_set_manual_torque(tr, 8.0f, 0.05f);
		if (!obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, (uint32_t)durationMs_, preview_->source()))
			return;

		manualActive_ = true;
		pending_ = preview_;
		notify();
	}

	manualPos_ = t;
	obs_transition_set_manual_time(current_, std::clamp(t, 0.01f, 0.99f));
}

void Switcher::releaseManual()
{
	if (!manualActive_)
		return;

	// OBSBasic::TBarReleased 와 같은 기준: 끝 10% 안이면 완료, 처음 10% 안이면 취소
	if (manualPos_ >= 0.9f) {
		obs_transition_set_manual_time(current_, 1.0f); // 완료되면 transition_video_stop 이 온다
	} else if (manualPos_ <= 0.1f) {
		obs_transition_set_manual_time(current_, 0.0f);
		obs_transition_set(current_, black_ ? nullptr : (program_ ? program_->source() : nullptr));
		manualActive_ = false;
		pending_ = nullptr;
		notify();
	}
	// 중간 위치에서 놓으면 그 상태를 유지 (vMix와 동일)
}

void Switcher::toggleFadeToBlack()
{
	if (isTransitioning())
		return;

	if (!black_) {
		beforeBlack_ = program_;
		if (!startTransition(fade_, nullptr)) {
			blog(LOG_WARNING, "[switcher] FTB 시작 실패");
			return;
		}
		blog(LOG_INFO, "[switcher] FTB: 검은 화면으로");
		black_ = true;
	} else {
		obs_source_t *target = program_ ? program_->source() : nullptr;
		if (!startTransition(fade_, target)) {
			blog(LOG_WARNING, "[switcher] FTB 복귀 실패");
			return;
		}
		blog(LOG_INFO, "[switcher] FTB: 프로그램으로 복귀");
		black_ = false;
	}
	goingBlack_ = true;
	transitioning_ = true;
	notify();
}

void Switcher::onTransitionVideoStopped()
{
	blog(LOG_INFO, "[switcher] 전환 영상 종료 (black=%d)", black_ ? 1 : 0);
	if (goingBlack_) {
		goingBlack_ = false;
		transitioning_ = false;
		notify();
		return;
	}
	if (!transitioning_ && !manualActive_)
		return;

	transitioning_ = false;
	manualActive_ = false;
	manualPos_ = 0.0f;
	finishSwitch();
}

void Switcher::sendToProgram(Input *input, Effect effect)
{
	if (!input || input == program_ || isTransitioning() || !current_)
		return;
	if (input == preview_) {
		autoTransition(effect);
		return;
	}
	if (effect == Effect::Cut) {
		blog(LOG_INFO, "[switcher] 입력 CUT → '%s'", input->name().c_str());
		obs_transition_set(current_, input->source());
		pending_ = input;
		keepPreview_ = true;
		finishSwitch();
		return;
	}
	if (!isEffectAvailable(effect) || !startTransition(transitionFor(effect), input->source())) {
		blog(LOG_WARNING, "[switcher] 전환 시작 실패");
		return;
	}
	blog(LOG_INFO, "[switcher] 입력 QUICK PLAY → '%s' (%d ms)", input->name().c_str(), durationMs_);
	lastEffect_ = effect;
	pending_ = input;
	keepPreview_ = true;
	transitioning_ = true;
	notify();
}

void Switcher::finishSwitch()
{
	if (keepPreview_) {
		keepPreview_ = false;
		program_ = pending_;
		pending_ = nullptr;
		black_ = false;
		notify();
		return;
	}
	// vMix 방식: 전환이 끝나면 이전 프로그램 입력이 프리뷰로 온다
	Input *oldProgram = program_;
	program_ = pending_;
	pending_ = nullptr;
	if (oldProgram)
		preview_ = oldProgram;
	black_ = false;
	notify();
}

void Switcher::notify()
{
	if (onChanged)
		onChanged();
}

} // namespace goyo::core
