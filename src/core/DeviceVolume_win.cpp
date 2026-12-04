// SPDX-License-Identifier: GPL-2.0-or-later
// Windows: WASAPI 엔드포인트 id → IMMDevice → IAudioEndpointVolume (libobs wasapi-output.c와 같은 장치 찾기)
#include "core/DeviceVolume.h"

#include <windows.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>

#include <algorithm>
#include <vector>

namespace goyo::core {

namespace {

template<typename T> struct ComPtr {
	T *p = nullptr;
	~ComPtr()
	{
		if (p)
			p->Release();
	}
	T **operator&() { return &p; }
	T *operator->() const { return p; }
	explicit operator bool() const { return p != nullptr; }
};

// 이 스레드의 COM 초기화 (UI 스레드는 Qt가 이미 초기화했을 수 있다: S_FALSE / RPC_E_CHANGED_MODE도 사용 가능)
struct ComScope {
	HRESULT hr;
	ComScope() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
	~ComScope()
	{
		if (SUCCEEDED(hr))
			CoUninitialize();
	}
};

bool endpointVolume(const std::string &id, ComPtr<IAudioEndpointVolume> &out)
{
	if (id.empty())
		return false;
	ComPtr<IMMDeviceEnumerator> enumerator;
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
				    reinterpret_cast<void **>(&enumerator))))
		return false;
	ComPtr<IMMDevice> device;
	HRESULT hr;
	if (id == "default") {
		hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
	} else {
		const int n = MultiByteToWideChar(CP_UTF8, 0, id.c_str(), -1, nullptr, 0);
		std::vector<wchar_t> wide(size_t(std::max(n, 1)));
		MultiByteToWideChar(CP_UTF8, 0, id.c_str(), -1, wide.data(), n);
		hr = enumerator->GetDevice(wide.data(), &device);
	}
	if (FAILED(hr) || !device)
		return false;
	return SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
					  reinterpret_cast<void **>(&out)));
}

} // namespace

bool getDeviceVolume(const std::string &id, float &volume)
{
	ComScope com;
	ComPtr<IAudioEndpointVolume> ev;
	if (!endpointVolume(id, ev))
		return false;
	float v = 0.0f;
	if (FAILED(ev->GetMasterVolumeLevelScalar(&v)))
		return false;
	volume = std::clamp(v, 0.0f, 1.0f);
	return true;
}

bool setDeviceVolume(const std::string &id, float volume)
{
	ComScope com;
	ComPtr<IAudioEndpointVolume> ev;
	if (!endpointVolume(id, ev))
		return false;
	return SUCCEEDED(ev->SetMasterVolumeLevelScalar(std::clamp(volume, 0.0f, 1.0f), nullptr));
}

} // namespace goyo::core
