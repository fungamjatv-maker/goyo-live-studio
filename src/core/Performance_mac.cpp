// SPDX-License-Identifier: GPL-2.0-or-later
// macOS GPU 사용률: IOKit IOAccelerator 서비스의 PerformanceStatistics["Device Utilization %"]
// (활성 상태 보기의 GPU 기록과 같은 값. 관리자 권한 없이 읽힘. Apple Silicon·Intel 모두)
#include "core/Performance.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>

#include <algorithm>

namespace goyo::core {

class GpuUsage {};

GpuUsage *createGpuUsage()
{
	return new GpuUsage;
}

void destroyGpuUsage(GpuUsage *gpu)
{
	delete gpu;
}

double Performance::queryGpu(GpuUsage *gpu)
{
	if (!gpu)
		return -1;
	io_iterator_t it = 0;
	if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOAccelerator"), &it) != KERN_SUCCESS)
		return -1;
	double best = -1;
	while (io_registry_entry_t entry = IOIteratorNext(it)) {
		CFMutableDictionaryRef props = nullptr;
		if (IORegistryEntryCreateCFProperties(entry, &props, kCFAllocatorDefault, 0) == KERN_SUCCESS && props) {
			auto stats = static_cast<CFDictionaryRef>(CFDictionaryGetValue(props, CFSTR("PerformanceStatistics")));
			if (stats && CFGetTypeID(stats) == CFDictionaryGetTypeID()) {
				auto value = static_cast<CFNumberRef>(CFDictionaryGetValue(stats, CFSTR("Device Utilization %")));
				long long percent = 0;
				if (value && CFGetTypeID(value) == CFNumberGetTypeID() &&
				    CFNumberGetValue(value, kCFNumberLongLongType, &percent))
					best = std::max(best, double(percent));
			}
			CFRelease(props);
		}
		IOObjectRelease(entry);
	}
	IOObjectRelease(it);
	return best;
}

} // namespace goyo::core
