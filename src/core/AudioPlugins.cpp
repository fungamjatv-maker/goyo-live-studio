// SPDX-License-Identifier: GPL-2.0-or-later
#include "core/AudioPlugins.h"

#include <obs.hpp>

#include <QByteArray>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goyo::core {

namespace plugins {

// Vst3Plugin.cpp
std::vector<PluginDriver> vst3Drivers();
std::vector<PluginInfo> vst3Effects(const std::string &driverId, std::string &error);
std::shared_ptr<AudioPlugin> createVst3(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error);
#ifdef __APPLE__
// AudioUnitPlugin_mac.mm
std::vector<PluginDriver> audioUnitDrivers();
std::vector<PluginInfo> audioUnitEffects(const std::string &driverId);
std::shared_ptr<AudioPlugin> createAudioUnit(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error);
#endif

std::vector<PluginDriver> drivers()
{
	std::vector<PluginDriver> list = vst3Drivers();
#ifdef __APPLE__
	for (PluginDriver &d : audioUnitDrivers())
		list.push_back(std::move(d));
#endif
	return list;
}

std::vector<PluginInfo> effects(const std::string &driverId, std::string &error)
{
#ifdef __APPLE__
	if (driverId.rfind("au:", 0) == 0)
		return audioUnitEffects(driverId);
#endif
	return vst3Effects(driverId, error);
}

std::shared_ptr<AudioPlugin> create(const PluginInfo &info, const std::vector<uint8_t> &state, std::string &error)
{
	std::shared_ptr<AudioPlugin> p;
	if (info.id.rfind("vst3:", 0) == 0)
		p = createVst3(info, state, error);
#ifdef __APPLE__
	else if (info.id.rfind("au:", 0) == 0)
		p = createAudioUnit(info, state, error);
#endif
	else
		error = "This plugin type is not supported on this computer.";
	if (p)
		blog(LOG_INFO, "[plugin] 열기: %s (지연 %.1f ms)", info.name.c_str(), p->latencyMs());
	else
		blog(LOG_WARNING, "[plugin] 열지 못함: %s: %s", info.name.c_str(), error.c_str());
	return p;
}

} // namespace plugins

PluginChain::ItemPtr PluginChain::add(const PluginInfo &info, std::string &error)
{
	auto item = std::make_shared<Item>();
	item->info = info;
	item->plugin = plugins::create(info, {}, error);
	if (!item->plugin)
		return {};
	items_.push_back(item);
	publish();
	return item;
}

void PluginChain::remove(int index)
{
	if (index < 0 || index >= int(items_.size()))
		return;
	const ItemPtr item = items_[size_t(index)];
	items_.erase(items_.begin() + index);
	publish();
	if (item->onGone)
		item->onGone();
}

void PluginChain::move(int from, int to)
{
	const int n = int(items_.size());
	if (from < 0 || from >= n || to < 0 || to >= n || from == to)
		return;
	const ItemPtr item = items_[size_t(from)];
	items_.erase(items_.begin() + from);
	items_.insert(items_.begin() + to, item);
	publish();
}

void PluginChain::clear()
{
	while (!items_.empty())
		remove(int(items_.size()) - 1);
}

void PluginChain::publish()
{
	std::vector<ItemPtr> next;
	for (const ItemPtr &i : items_)
		if (i->plugin)
			next.push_back(i);
	std::lock_guard lock(mutex_);
	active_.swap(next);
	// 빠진 항목은 잠금이 풀린 뒤 이 스레드에서 정리된다 (next가 먼저 만들어져 나중에 사라짐)
}

void PluginChain::save(obs_data_t *data) const
{
	if (items_.empty())
		return;
	OBSDataArrayAutoRelease list = obs_data_array_create();
	for (const ItemPtr &i : items_) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "id", i->info.id.c_str());
		obs_data_set_string(d, "name", i->info.name.c_str());
		obs_data_set_bool(d, "on", i->on);
		const std::vector<uint8_t> state = i->plugin ? i->plugin->state() : i->savedState;
		const QByteArray text = QByteArray::fromRawData(reinterpret_cast<const char *>(state.data()), qsizetype(state.size())).toBase64();
		obs_data_set_string(d, "state", text.constData());
		obs_data_array_push_back(list, d);
	}
	obs_data_set_array(data, "plugins", list);
}

void PluginChain::load(obs_data_t *data)
{
	clear();
	OBSDataArrayAutoRelease list = obs_data_get_array(data, "plugins");
	const size_t n = list ? obs_data_array_count(list) : 0;
	for (size_t k = 0; k < n; ++k) {
		OBSDataAutoRelease d = obs_data_array_item(list, k);
		auto item = std::make_shared<Item>();
		item->info = {obs_data_get_string(d, "id"), obs_data_get_string(d, "name")};
		item->on = obs_data_get_bool(d, "on");
		const QByteArray state = QByteArray::fromBase64(obs_data_get_string(d, "state"));
		item->savedState.assign(state.begin(), state.end());
		item->plugin = plugins::create(item->info, item->savedState, item->error);
		items_.push_back(item);
	}
	publish();
}

void PluginChain::process(float **ch, int count, uint32_t n)
{
	std::lock_guard lock(mutex_);
	for (const ItemPtr &item : active_) {
		if (!item->on.load(std::memory_order_relaxed))
			continue;
		for (uint32_t at = 0; at < n; at += AudioPlugin::kMaxFrames) {
			const uint32_t part = std::min(AudioPlugin::kMaxFrames, n - at);
			float *l = ch[0] + at;
			float mono[AudioPlugin::kMaxFrames];
			float *r = count == 2 ? ch[1] + at : mono;
			if (count == 1)
				std::memcpy(mono, l, part * sizeof(float));
			item->plugin->process(l, r, part);
			// 잘못된 값(NaN·무한대)을 내는 플러그인이 뒤의 처리와 송출을 망치지 않게
			for (uint32_t i = 0; i < part; ++i) {
				if (!std::isfinite(l[i]))
					l[i] = 0.0f;
				if (!std::isfinite(r[i]))
					r[i] = 0.0f;
			}
		}
	}
}

} // namespace goyo::core
