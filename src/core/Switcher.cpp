// SPDX-License-Identifier: GPL-2.0-or-later
// 전환 처리 방식은 OBS Studio 프론트엔드(frontend/widgets/OBSBasic_Transitions.cpp)를 참고:
// - 출력 채널 0에 전환 소스를 연결하고, 전환 종류를 바꿀 때는 obs_transition_swap_begin/end 사용
// - T-bar는 OBS_TRANSITION_MODE_MANUAL + obs_transition_set_manual_time
// - FTB는 대상 소스 없이(nullptr) 페이드 전환
#include "core/Switcher.h"
#include "core/Input.h"
#include "core/TitleDesign.h"

#include <util/platform.h>

#include <algorithm>

namespace goyo::core {

namespace {

constexpr const char *kVideoStopSignal = "transition_video_stop";

} // namespace

Switcher::Switcher(MainThreadPoster post, obs_source_t *mixView)
	: post_(std::move(post)),
	  view_(mixView),
	  alive_(std::make_shared<int>(0))
{
	main_ = transitions::create(view_ ? "goyo-mix" : "goyo-main");
	listen(main_, true);
	current_ = main_;
	setRoot(current_);
}

void Switcher::setRoot(obs_source_t *transition)
{
	if (view_)
		picture::setViewTarget(view_, transition);
	else
		obs_set_output_source(0, transition);
}

bool Switcher::wouldLoop(const Input *input) const
{
	return view_ && input && picture::contains(input->source(), view_);
}

void Switcher::tick()
{
	if (view_ && transitioning_ && os_gettime_ns() > deadlineNs_)
		onTransitionVideoStopped();
}

Switcher::~Switcher()
{
	listen(main_, false);
	for (auto &s : stingerSources_)
		listen(s, false);
	alive_.reset();
	setRoot(nullptr);
	if (current_)
		obs_transition_clear(current_);
	transitions::setEffect(main_, Effect::Fade); // Merge가 잡고 있던 소스를 놓는다
	current_ = nullptr;
}

void Switcher::listen(obs_source_t *transition, bool on)
{
	if (!transition)
		return;
	signal_handler_t *sh = obs_source_get_signal_handler(transition);
	if (on)
		signal_handler_connect(sh, kVideoStopSignal, &Switcher::videoStopSignal, this);
	else
		signal_handler_disconnect(sh, kVideoStopSignal, &Switcher::videoStopSignal, this);
}

bool Switcher::isEffectAvailable(Effect effect) const
{
	return !transitions::isStinger(effect) || stingerSources_[size_t(transitions::stingerIndex(effect))].Get();
}

void Switcher::setSlot(int i, const Slot &slot)
{
	slots_[size_t(i)] = slot;
	notify();
}

void Switcher::setStinger(int i, const Stinger &stinger)
{
	if (stingers_[size_t(i)] == stinger)
		return;
	stingers_[size_t(i)] = stinger;
	OBSSourceAutoRelease &src = stingerSources_[size_t(i)];
	if (src && src == current_) {
		if (isTransitioning())
			restore(program_, preview_);
		activate(main_);
	}
	listen(src, false);
	src = nullptr;
	if (stinger.file.empty())
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "path", stinger.file.c_str());
	obs_data_set_int(s, "tp_type", 0); // 밀리초
	obs_data_set_int(s, "transition_point", stinger.cutPointMs);
	obs_data_set_bool(s, "preload", !view_); // Mix마다 영상을 통째로 올려 두지 않는다
	src = obs_source_create_private("obs_stinger_transition", ("goyo-stinger-" + std::to_string(i + 1)).c_str(), s);
	if (!src)
		blog(LOG_WARNING, "[switcher] Stinger %d을 만들지 못함: %s", i + 1, stinger.file.c_str());
	listen(src, true);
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

namespace {

// Merge에 넣을 화면 조각: 입력 본 화면 + 켜진 레이어
void collect(const Input *in, bool isB, std::vector<transitions::MergeElement> &out)
{
	std::vector<std::pair<obs_source_t *, std::pair<Placement, Border>>> parts;
	parts.push_back({in->pictureSource(), {in->position(), Border()}});
	// 레이어는 그 입력의 완성된 화면. 위치 · 레이어를 쓰지 않는 입력이면 본 화면과 같은 조각으로 본다
	const auto whole = [](const Input *x) {
		bool plain = x->position().isDefault();
		for (int i = 0; plain && i < picture::kLayerCount; ++i)
			plain = !x->layer(i).input || !x->layer(i).on;
		return plain && x->pictureSource() ? x->pictureSource() : x->source();
	};
	for (int i = 0; i < picture::kLayerCount; ++i) {
		const Layer &l = in->layer(i);
		if (l.input && l.on)
			parts.push_back({whole(l.input), {l.place, l.border}});
	}
	for (auto &[source, look] : parts) {
		if (!source)
			continue;
		if (isB) {
			auto it = std::find_if(out.begin(), out.end(), [s = source](const auto &m) { return m.source == s && !m.inB; });
			if (it != out.end()) {
				transitions::MergeElement m = *it;
				out.erase(it);
				m.inB = true;
				m.b = look.first;
				m.borderB = look.second;
				out.push_back(m); // 새 화면의 순서를 따른다
				continue;
			}
		}
		transitions::MergeElement m;
		m.source = source;
		(isB ? m.inB : m.inA) = true;
		(isB ? m.b : m.a) = look.first;
		(isB ? m.borderB : m.borderA) = look.second;
		out.push_back(m);
	}
}

} // namespace

obs_source_t *Switcher::prepare(Effect effect, Input *to)
{
	if (transitions::isStinger(effect))
		return stingerSources_[size_t(transitions::stingerIndex(effect))];
	transitions::setEffect(main_, effect);
	if (effect == Effect::Merge && program_ && to && !black_) {
		std::vector<transitions::MergeElement> elements;
		collect(program_, false, elements);
		collect(to, true, elements);
		transitions::setMerge(main_, std::move(elements));
	}
	return main_;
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
	setRoot(transition);
	obs_transition_swap_end(transition, current_);
	current_ = transition;
	return true;
}

bool Switcher::startTransition(obs_source_t *transition, obs_source_t *target, int ms)
{
	if (!activate(transition))
		return false;
	ms = std::max(1, ms < 0 ? durationMs_ : ms);
	deadlineNs_ = os_gettime_ns() + uint64_t(transition == main_ ? ms + 300 : 60000) * 1000000; // Stinger는 영상 길이만큼
	return obs_transition_start(transition, OBS_TRANSITION_MODE_AUTO, uint32_t(ms), target);
}

// 출력에 올라가는 자막은 나타나는 움직임부터 (D-077). 이미 보이고 있으면 그대로
void Switcher::enter(Input *input, bool animate)
{
	if (!view_ && input != program_ && !(isOnOverlay && isOnOverlay(input)))
		titles::enter(input->content(), animate);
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
	if (view_ && input == pending_) { // Mix: 들어오던 입력이 지워지면 전환을 취소한다
		transitions::setEffect(main_, Effect::Fade);
		restore(program_ == input ? nullptr : program_, preview_ == input ? nullptr : preview_);
		return;
	}
	if (input == program_ || input == pending_)
		transitions::setEffect(main_, Effect::Fade);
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
	if (isTransitioning() || !preview_ || !current_ || wouldLoop(preview_))
		return;

	// 애니메이션 없이 즉시 교체 (OBS의 force 전환과 동일)
	blog(LOG_INFO, "[switcher] CUT → '%s'", preview_->name().c_str());
	enter(preview_);
	obs_transition_set(current_, preview_->source());
	pending_ = preview_;
	finishSwitch();
}

void Switcher::autoTransition(Effect effect, int ms)
{
	if (effect == Effect::Cut) {
		cut();
		return;
	}
	if (!isEffectAvailable(effect) || isTransitioning() || !preview_ || wouldLoop(preview_))
		return;

	if (!startTransition(prepare(effect, preview_), preview_->source(), ms)) {
		blog(LOG_WARNING, "[switcher] 전환 시작 실패");
		return;
	}
	enter(preview_);
	blog(LOG_INFO, "[switcher] %s 전환 → '%s' (%d ms)", transitions::label(effect), preview_->name().c_str(),
	     ms < 0 ? durationMs_ : ms);

	lastEffect_ = effect;
	pending_ = preview_;
	transitioning_ = true;
	notify();
}

void Switcher::setManualPosition(float t)
{
	t = std::clamp(t, 0.0f, 1.0f);

	if (!manualActive_) {
		if (transitioning_ || !preview_ || t <= 0.0f)
			return;

		// vMix처럼 첫 전환 단추의 효과를 쓴다
		// Stinger는 손으로 움직일 수 없다
		const Effect first = slots_[0].effect;
		obs_source_t *tr = prepare(transitions::isStinger(first) ? Effect::Fade : first, preview_);
		if (!tr || !activate(tr))
			return;

		obs_transition_set_manual_torque(tr, 8.0f, 0.05f);
		if (!obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, (uint32_t)durationMs_, preview_->source()))
			return;

		enter(preview_, false);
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
		if (!startTransition(prepare(Effect::Fade, nullptr), nullptr, ftbMs_)) {
			blog(LOG_WARNING, "[switcher] FTB 시작 실패");
			return;
		}
		blog(LOG_INFO, "[switcher] FTB: 검은 화면으로");
		black_ = true;
	} else {
		obs_source_t *target = program_ ? program_->source() : nullptr;
		if (!startTransition(prepare(Effect::Fade, nullptr), target, ftbMs_)) {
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
	transitions::setEffect(main_, Effect::Fade); // Merge가 잡고 있던 소스를 놓는다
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
	// Mix의 소리는 아무도 섞지 않아 libobs가 전환의 소리 쪽을 끝내지 못한다. 여기서 함께 끝낸다
	if (view_)
		obs_transition_set(current_, pending_ ? pending_->source() : nullptr);
	finishSwitch();
}

void Switcher::quickPlay(Input *input)
{
	if (!input || input == preview_)
		autoTransition(quick_.effect, quick_.ms);
	else
		sendToProgram(input, quick_.effect, quick_.ms);
}

void Switcher::sendToProgram(Input *input, Effect effect, int ms)
{
	if (!input || input == program_ || isTransitioning() || !current_ || wouldLoop(input))
		return;
	if (input == preview_) {
		autoTransition(effect, ms);
		return;
	}
	if (effect == Effect::Cut) {
		blog(LOG_INFO, "[switcher] 입력 CUT → '%s'", input->name().c_str());
		enter(input);
		obs_transition_set(current_, input->source());
		pending_ = input;
		keepPreview_ = true;
		finishSwitch();
		return;
	}
	if (!isEffectAvailable(effect) || !startTransition(prepare(effect, input), input->source(), ms)) {
		blog(LOG_WARNING, "[switcher] 전환 시작 실패");
		return;
	}
	enter(input);
	blog(LOG_INFO, "[switcher] 입력 → '%s' (%s, %d ms)", input->name().c_str(), transitions::label(effect),
	     ms < 0 ? durationMs_ : ms);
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
