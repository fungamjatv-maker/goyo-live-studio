// SPDX-License-Identifier: GPL-2.0-or-later
// Windows GPU 사용률: PDH 카운터 "\GPU Engine(*engtype_3D)\Utilization Percentage"를 모두 더한 값
// (작업 관리자의 GPU 3D 사용률과 같은 원본). Windows 10 1709 이상. 실패하면 -1
#include "core/Performance.h"

#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h> // PDH_MORE_DATA

#include <algorithm>
#include <vector>

namespace goyo::core {

class GpuUsage {
public:
	PDH_HQUERY query = nullptr;
	PDH_HCOUNTER counter = nullptr;
	bool primed = false;
};

GpuUsage *createGpuUsage()
{
	auto *gpu = new GpuUsage;
	if (PdhOpenQueryW(nullptr, 0, &gpu->query) != ERROR_SUCCESS ||
	    PdhAddEnglishCounterW(gpu->query, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &gpu->counter) !=
		    ERROR_SUCCESS) {
		if (gpu->query)
			PdhCloseQuery(gpu->query);
		delete gpu;
		return nullptr;
	}
	PdhCollectQueryData(gpu->query); // 사용률은 두 번 수집한 차이로 계산된다
	return gpu;
}

void destroyGpuUsage(GpuUsage *gpu)
{
	if (!gpu)
		return;
	PdhCloseQuery(gpu->query);
	delete gpu;
}

double Performance::queryGpu(GpuUsage *gpu)
{
	if (!gpu || PdhCollectQueryData(gpu->query) != ERROR_SUCCESS)
		return -1;
	DWORD bytes = 0, count = 0;
	if (PdhGetFormattedCounterArrayW(gpu->counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA)
		return -1;
	std::vector<unsigned char> buffer(bytes);
	auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
	if (PdhGetFormattedCounterArrayW(gpu->counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS)
		return -1;
	double sum = 0;
	for (DWORD i = 0; i < count; ++i)
		if (items[i].FmtValue.CStatus == ERROR_SUCCESS)
			sum += items[i].FmtValue.doubleValue;
	return std::min(100.0, sum);
}

} // namespace goyo::core
