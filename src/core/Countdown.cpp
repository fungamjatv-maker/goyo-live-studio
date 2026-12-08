// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/Countdown.h"

#include "core/Input.h"
#include "core/TitleDesign.h"
#include "core/TitleTemplate.h"

#include <obs.hpp>
#include <util/platform.h>

#include <algorithm>
#include <cstdio>
#include <vector>

namespace goyo::core {

const char *Countdown::formatLabel(Format f)
{
	static const char *labels[kFormatCount] = {"HH:mm:ss", "mm:ss", "mm", "ss"};
	return labels[int(f)];
}

Countdown::Settings Countdown::Settings::load(obs_data_t *title)
{
	Settings s;
	if (obs_data_has_user_value(title, "cd_ms")) {
		s.durationMs = std::clamp(int(obs_data_get_int(title, "cd_ms")), 0, 24 * 3600 * 1000);
		s.stopMs = std::clamp(int(obs_data_get_int(title, "cd_stop_ms")), 0, 24 * 3600 * 1000);
		s.format = Format(std::clamp(int(obs_data_get_int(title, "cd_format")), 0, kFormatCount - 1));
		s.reverse = obs_data_get_bool(title, "cd_reverse");
		s.zeroWhenStopped = obs_data_get_bool(title, "cd_zero");
	}
	const std::string wanted = obs_data_get_string(title, "cd_key");
	const std::vector<titles::Field> fields = titles::fieldsOf(title);
	std::string timeLike;
	for (const titles::Field &f : fields) {
		if (f.key == wanted) {
			s.key = wanted;
			return s;
		}
		const std::string t = obs_data_has_user_value(title, ("f_" + f.key).c_str()) ? titles::fieldText(title, f.key) : f.defaultText;
		if (timeLike.empty() && t.find(':') != std::string::npos && t.find_first_not_of("0123456789:") == std::string::npos)
			timeLike = f.key;
	}
	s.key = !timeLike.empty() ? timeLike : fields.empty() ? std::string() : fields.front().key;
	return s;
}

void Countdown::Settings::save(obs_data_t *title) const
{
	obs_data_set_string(title, "cd_key", key.c_str());
	obs_data_set_int(title, "cd_ms", durationMs);
	obs_data_set_int(title, "cd_stop_ms", stopMs);
	obs_data_set_int(title, "cd_format", int(format));
	obs_data_set_bool(title, "cd_reverse", reverse);
	obs_data_set_bool(title, "cd_zero", zeroWhenStopped);
}

namespace {
std::string format(int64_t seconds, Countdown::Format f)
{
	char out[48];
	const long long s = seconds;
	switch (f) {
	case Countdown::Format::HMS: snprintf(out, sizeof(out), "%02lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60); break;
	case Countdown::Format::MS: snprintf(out, sizeof(out), "%02lld:%02lld", s / 60, s % 60); break;
	case Countdown::Format::M: snprintf(out, sizeof(out), "%02lld", s / 60); break;
	default: snprintf(out, sizeof(out), "%02lld", s); break;
	}
	return out;
}
} // namespace

std::string Countdown::Settings::text(int64_t elapsedMs) const
{
	elapsedMs = std::clamp<int64_t>(elapsedMs, 0, durationMs);
	// 내려 셀 때는 올림: 시작하면 처음 시간이 1초 보이고, 0이 되는 순간 끝난다
	const int64_t seconds = reverse ? (stopMs + elapsedMs) / 1000 : (stopMs + durationMs - elapsedMs + 999) / 1000;
	return core::format(seconds, format);
}

std::string Countdown::Settings::stoppedText() const
{
	return zeroWhenStopped ? core::format(0, format) : text(0);
}

bool Countdown::supports(const Input *input)
{
	if (!input || input->kind() != Input::Kind::Template)
		return false;
	OBSDataAutoRelease s = input->settings();
	return !titles::fieldsOf(s).empty();
}

int64_t Countdown::elapsed(const State &s)
{
	return s.elapsedMs + (s.running ? int64_t((os_gettime_ns() - s.startedNs) / 1000000) : 0);
}

void Countdown::write(Input *input, const std::string &key, const std::string &text)
{
	OBSDataAutoRelease now = input->settings();
	if (key.empty() || titles::fieldText(now, key) == text)
		return;
	OBSDataAutoRelease change = obs_data_create();
	titles::setFieldText(change, key, text);
	input->updateSettings(change);
}

void Countdown::start(Input *input)
{
	if (!supports(input))
		return;
	State &s = states_[input];
	if (s.running)
		return;
	if (s.completed)
		s = State();
	s.running = true;
	s.startedNs = os_gettime_ns();
	OBSDataAutoRelease d = input->settings();
	const Settings st = Settings::load(d);
	// 시간이 숫자가 아닌 글자에 쓰이면 다음부터 어느 글자인지 알 수 없으므로 적어 둔다
	OBSDataAutoRelease change = obs_data_create();
	st.save(change);
	input->updateSettings(change);
	write(input, st.key, st.text(s.elapsedMs));
}

void Countdown::pause(Input *input)
{
	auto it = states_.find(input);
	if (it == states_.end() || !it->second.running) {
		start(input);
		return;
	}
	it->second.elapsedMs = elapsed(it->second);
	it->second.running = false;
}

void Countdown::stop(Input *input)
{
	if (!supports(input))
		return;
	states_.erase(input);
	OBSDataAutoRelease d = input->settings();
	const Settings st = Settings::load(d);
	write(input, st.key, st.stoppedText());
}

void Countdown::settingsChanged(Input *input)
{
	if (!states_.count(input))
		stop(input);
}

bool Countdown::isRunning(const Input *input) const
{
	auto it = states_.find(input);
	return it != states_.end() && it->second.running;
}

int64_t Countdown::currentMs(const Input *input) const
{
	auto it = states_.find(input);
	if (it == states_.end())
		return -1;
	OBSDataAutoRelease d = input->settings();
	const Settings st = Settings::load(d);
	const int64_t ms = std::min<int64_t>(elapsed(it->second), st.durationMs);
	return st.reverse ? st.stopMs + ms : st.stopMs + st.durationMs - ms;
}

void Countdown::setCurrentMs(Input *input, int64_t ms)
{
	auto it = states_.find(input);
	if (it == states_.end())
		return;
	OBSDataAutoRelease d = input->settings();
	const Settings st = Settings::load(d);
	State &s = it->second;
	s.elapsedMs = std::clamp<int64_t>(st.reverse ? ms - st.stopMs : st.stopMs + st.durationMs - ms, 0, st.durationMs);
	s.startedNs = os_gettime_ns();
	s.completed = false;
	write(input, st.key, st.text(s.elapsedMs));
}

void Countdown::forgetInput(const Input *input)
{
	states_.erase(input);
}

void Countdown::tick()
{
	std::vector<Input *> completed;
	for (auto &[key, s] : states_) {
		if (!s.running)
			continue;
		Input *in = const_cast<Input *>(key);
		OBSDataAutoRelease d = in->settings();
		const Settings st = Settings::load(d);
		const int64_t ms = elapsed(s);
		write(in, st.key, st.text(ms));
		if (ms >= st.durationMs) {
			s.running = false;
			s.completed = true;
			completed.push_back(in);
		}
	}
	// 트리거가 입력을 바꿀 수 있으므로 다 돈 뒤에
	for (Input *in : completed)
		if (onCompleted && states_.count(in))
			onCompleted(in);
}

} // namespace goyo::core
