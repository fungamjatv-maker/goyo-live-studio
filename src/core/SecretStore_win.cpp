// SPDX-License-Identifier: GPL-2.0-or-later
// Windows 자격 증명 관리자 구현: CRED_TYPE_GENERIC, 대상 이름 "GOYO LIVE STUDIO/<키>"
#include "core/SecretStore.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincred.h>

namespace goyo::core::secret {

namespace {

std::wstring widen(const std::string &s)
{
	if (s.empty())
		return {};
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
	std::wstring w(size_t(n), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
	return w;
}

std::wstring target(const std::string &key)
{
	return L"GOYO LIVE STUDIO/" + widen(key);
}

std::string describe(DWORD code)
{
	return "Credential Manager error " + std::to_string(unsigned(code));
}

} // namespace

bool store(const std::string &key, const std::string &value, std::string &error)
{
	std::wstring name = target(key);
	CREDENTIALW cred = {};
	cred.Type = CRED_TYPE_GENERIC;
	cred.TargetName = name.data();
	cred.CredentialBlobSize = DWORD(value.size());
	cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(value.data()));
	cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
	if (!CredWriteW(&cred, 0)) {
		error = describe(GetLastError());
		return false;
	}
	return true;
}

bool load(const std::string &key, std::string &value, std::string &error)
{
	error.clear();
	PCREDENTIALW cred = nullptr;
	if (!CredReadW(target(key).c_str(), CRED_TYPE_GENERIC, 0, &cred)) {
		const DWORD code = GetLastError();
		if (code != ERROR_NOT_FOUND)
			error = describe(code);
		return false;
	}
	value.assign(reinterpret_cast<const char *>(cred->CredentialBlob), cred->CredentialBlobSize);
	CredFree(cred);
	return true;
}

bool exists(const std::string &key)
{
	PCREDENTIALW cred = nullptr;
	if (!CredReadW(target(key).c_str(), CRED_TYPE_GENERIC, 0, &cred))
		return false;
	CredFree(cred);
	return true;
}

bool remove(const std::string &key, std::string &error)
{
	if (!CredDeleteW(target(key).c_str(), CRED_TYPE_GENERIC, 0)) {
		const DWORD code = GetLastError();
		if (code != ERROR_NOT_FOUND) {
			error = describe(code);
			return false;
		}
	}
	return true;
}

} // namespace goyo::core::secret
