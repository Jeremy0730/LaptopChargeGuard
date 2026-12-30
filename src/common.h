#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "version.h"
#include <windows.h>
#include <string>
#include <vector>
#include <cstdint>

namespace lcg {

constexpr const wchar_t* APP_NAME = L"LaptopChargeGuard";
constexpr const wchar_t* APP_VERSION = L"" LCG_VERSION_STR;
constexpr const char* APP_VERSION_A = LCG_VERSION_STR;
constexpr const wchar_t* TASK_NAME = L"LaptopChargeGuardHelper";
constexpr const wchar_t* GITHUB_REPO = L"Jeremy0730/LaptopChargeGuard";

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& s);
std::wstring GetAppDataDir();
std::wstring GetExePath();
std::wstring GetInstallDir();        // %ProgramFiles%\\LaptopChargeGuard (writable by administrators only)
std::wstring GetInstalledExePath();
bool FileExists(const std::wstring& path);
bool IsProcessElevated();

bool ReadTextFileUtf8(const std::wstring& path, std::string& out);
bool WriteTextFileAtomicUtf8(const std::wstring& path, const std::string& content);

void LogInfo(const std::wstring& msg);
void LogError(const std::wstring& msg);

// Minimal safe JSON helpers for flat objects
std::string JsonEscape(const std::string& s);
std::string JsonGetString(const std::string& json, const std::string& key, const std::string& fallback = "");
int JsonGetInt(const std::string& json, const std::string& key, int fallback = 0);
bool JsonGetBool(const std::string& json, const std::string& key, bool fallback = false);

// SHA-256 hex (uppercase) via Windows BCrypt
bool ComputeSha256Hex(const uint8_t* data, size_t len, std::string& outHex);
bool ComputeFileSha256Hex(const std::wstring& path, std::string& outHex);

// Uncompressed valid PNG writer from top-down BGRA 32-bit pixels
bool SaveBgraToPng(const std::wstring& path, const uint8_t* bgra, int width, int height);

} // namespace lcg
