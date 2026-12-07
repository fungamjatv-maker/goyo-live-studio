// SPDX-License-Identifier: GPL-2.0-or-later
// macOS 키체인 구현: kSecClassGenericPassword, 서비스 이름 kService + 계정 = 키
#include "core/SecretStore.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

namespace goyo::core::secret {

namespace {

constexpr const char *kService = "studio.goyo.live.secrets";

// CF 객체 소유 도우미 (CFRelease 짝 맞추기)
template<typename T> class CFRef {
public:
	explicit CFRef(T ref = nullptr) : ref_(ref) {}
	~CFRef()
	{
		if (ref_)
			CFRelease(ref_);
	}
	CFRef(const CFRef &) = delete;
	CFRef &operator=(const CFRef &) = delete;
	T get() const { return ref_; }
	T *out() { return &ref_; }

private:
	T ref_;
};

CFStringRef cfString(const std::string &s)
{
	return CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(s.data()), CFIndex(s.size()),
				       kCFStringEncodingUTF8, false);
}

std::string describe(OSStatus status)
{
	CFRef<CFStringRef> msg(SecCopyErrorMessageString(status, nullptr));
	std::string text = "Keychain error " + std::to_string(int(status));
	if (msg.get()) {
		char buf[512];
		if (CFStringGetCString(msg.get(), buf, sizeof(buf), kCFStringEncodingUTF8))
			text += ": " + std::string(buf);
	}
	return text;
}

// 서비스·계정으로 항목을 찾는 기본 질의 (호출자가 해제)
CFMutableDictionaryRef baseQuery(const std::string &key)
{
	CFMutableDictionaryRef q = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
							      &kCFTypeDictionaryValueCallBacks);
	CFRef<CFStringRef> service(cfString(kService));
	CFRef<CFStringRef> account(cfString(key));
	CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(q, kSecAttrService, service.get());
	CFDictionarySetValue(q, kSecAttrAccount, account.get());
	return q;
}

} // namespace

bool store(const std::string &key, const std::string &value, std::string &error)
{
	CFRef<CFMutableDictionaryRef> query(baseQuery(key));
	CFRef<CFDataRef> data(CFDataCreate(kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(value.data()),
					   CFIndex(value.size())));

	// 있으면 값만 바꾸고, 없으면 새로 만든다
	CFRef<CFMutableDictionaryRef> update(CFDictionaryCreateMutable(
		kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
	CFDictionarySetValue(update.get(), kSecValueData, data.get());
	OSStatus status = SecItemUpdate(query.get(), update.get());
	if (status == errSecItemNotFound) {
		CFRef<CFStringRef> label(cfString("GOYO LIVE STUDIO stream key"));
		CFDictionarySetValue(query.get(), kSecValueData, data.get());
		CFDictionarySetValue(query.get(), kSecAttrLabel, label.get());
		status = SecItemAdd(query.get(), nullptr);
	}
	if (status != errSecSuccess) {
		error = describe(status);
		return false;
	}
	return true;
}

bool load(const std::string &key, std::string &value, std::string &error)
{
	error.clear();
	CFRef<CFMutableDictionaryRef> query(baseQuery(key));
	CFDictionarySetValue(query.get(), kSecReturnData, kCFBooleanTrue);
	CFDictionarySetValue(query.get(), kSecMatchLimit, kSecMatchLimitOne);
	CFRef<CFTypeRef> result;
	const OSStatus status = SecItemCopyMatching(query.get(), result.out());
	if (status == errSecItemNotFound)
		return false;
	if (status != errSecSuccess || !result.get() || CFGetTypeID(result.get()) != CFDataGetTypeID()) {
		error = describe(status);
		return false;
	}
	auto data = static_cast<CFDataRef>(result.get());
	value.assign(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), size_t(CFDataGetLength(data)));
	return true;
}

bool exists(const std::string &key)
{
	CFRef<CFMutableDictionaryRef> query(baseQuery(key));
	CFDictionarySetValue(query.get(), kSecReturnAttributes, kCFBooleanTrue);
	CFDictionarySetValue(query.get(), kSecMatchLimit, kSecMatchLimitOne);
	CFRef<CFTypeRef> result;
	return SecItemCopyMatching(query.get(), result.out()) == errSecSuccess;
}

bool remove(const std::string &key, std::string &error)
{
	CFRef<CFMutableDictionaryRef> query(baseQuery(key));
	const OSStatus status = SecItemDelete(query.get());
	if (status != errSecSuccess && status != errSecItemNotFound) {
		error = describe(status);
		return false;
	}
	return true;
}

} // namespace goyo::core::secret
