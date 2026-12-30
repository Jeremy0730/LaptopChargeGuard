#include "updater.h"
#include "common.h"
#include "l10n.h"
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <cstdio>
#include <cctype>
#include <sstream>

namespace lcg {

static const char* const SETUP_FILE = "LaptopChargeGuard-Setup.exe";
static const wchar_t* const DOWNLOAD_PREFIX = L"LaptopChargeGuard-Setup-";

static bool ParseSemver(const std::string& s, int& maj, int& min, int& pat) {
    size_t i = 0;
    while (i < s.size() && (s[i] == 'v' || s[i] == 'V' || s[i] == ' ')) ++i;
    maj = min = pat = 0;
    return sscanf(s.c_str() + i, "%d.%d.%d", &maj, &min, &pat) >= 2;
}

int Updater::CompareSemver(const std::string& a, const std::string& b) {
    int a1, a2, a3, b1, b2, b3;
    if (!ParseSemver(a, a1, a2, a3) || !ParseSemver(b, b1, b2, b3)) return 0;
    if (a1 != b1) return a1 < b1 ? -1 : 1;
    if (a2 != b2) return a2 < b2 ? -1 : 1;
    if (a3 != b3) return a3 < b3 ? -1 : 1;
    return 0;
}

// HTTPS only. Returns true only when the whole body was received with status 200.
static bool HttpGetBytes(const std::wstring& url, std::string& outBody, int& outStatus) {
    outBody.clear();
    outStatus = 0;
    URL_COMPONENTSW uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) return false;

    HINTERNET hSession = WinHttpOpen(L"LaptopChargeGuard/" LCG_VERSION_STR, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 8000, 8000, 15000, 15000);
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(hSession, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));

    HINTERNET hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return false; }

    HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return false; }

    WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD);
    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &sz, nullptr);
        outStatus = (int)status;
        if (status == 200) {
            for (;;) {
                DWORD avail = 0;
                if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
                if (avail == 0) { ok = true; break; }
                size_t cur = outBody.size();
                if (cur + avail > 32 * 1024 * 1024) break;
                outBody.resize(cur + avail);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, &outBody[cur], avail, &read)) break;
                outBody.resize(cur + read);
            }
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok;
}

static std::wstring HttpErrorText(int status) {
    // Status 0 means no response; 200 means the transfer broke off.
    if (status == 0 || status == 200) return L10n::T(L"网络连接失败或中断", L"network connection failed or was interrupted");
    return L"HTTP " + std::to_wstring(status);
}

// Looks up a file in "hash  name" lines, as written by sha256sum.
static std::string FindSha256(const std::string& sums, const std::string& fileName) {
    std::istringstream lines(sums);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream fields(line);
        std::string hash, name;
        if (!(fields >> hash >> name)) continue;
        if (name[0] == '*') name.erase(0, 1);
        if (name != fileName || hash.size() != 64) continue;
        for (char& c : hash) {
            if (!isxdigit((unsigned char)c)) return "";
            c = (char)toupper((unsigned char)c);
        }
        return hash;
    }
    return "";
}

static std::string FindAssetUrl(const std::string& json, const std::string& fileName) {
    const std::string needle = "\"browser_download_url\"";
    const std::string suffix = "/" + fileName;
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        size_t colon = json.find(':', pos + needle.size());
        if (colon == std::string::npos) break;
        size_t q1 = json.find('"', colon + 1);
        if (q1 == std::string::npos) break;
        size_t q2 = json.find('"', q1 + 1);
        if (q2 == std::string::npos) break;
        std::string url = json.substr(q1 + 1, q2 - q1 - 1);
        pos = q2 + 1;
        if (url.compare(0, 8, "https://") == 0 && url.size() > suffix.size() &&
            url.compare(url.size() - suffix.size(), suffix.size(), suffix) == 0) return url;
    }
    return "";
}

UpdateCheckResult Updater::CheckLatest() {
    UpdateCheckResult r;
    std::wstring apiUrl = std::wstring(L"https://api.github.com/repos/") + GITHUB_REPO + L"/releases/latest";
    std::string body;
    bool ok = HttpGetBytes(apiUrl, body, r.httpStatus);
    if (r.httpStatus == 404) {
        r.status = UpdateStatus::NotPublished;
        r.message = L10n::UpdateNotPublished();
        return r;
    }
    if (!ok || body.empty()) {
        r.status = UpdateStatus::Error;
        r.message = L10n::UpdateCheckFailed() + HttpErrorText(r.httpStatus);
        return r;
    }
    r.latestVersion = JsonGetString(body, "tag_name");
    r.setupUrl = FindAssetUrl(body, SETUP_FILE);
    r.sumsUrl = FindAssetUrl(body, "SHA256SUMS.txt");

    int maj, min, pat;
    if (!ParseSemver(r.latestVersion, maj, min, pat)) {
        r.status = UpdateStatus::Error;
        r.message = L10n::UpdateCheckFailed() + L10n::T(L"无法识别版本信息", L"unrecognized version information");
        return r;
    }
    if (CompareSemver(APP_VERSION_A, r.latestVersion) >= 0) {
        r.status = UpdateStatus::UpToDate;
        r.message = L10n::UpToDate();
        return r;
    }
    r.status = UpdateStatus::Available;
    r.message = L10n::UpdateAvailableTitle() + L": " + Utf8ToWide(r.latestVersion);
    return r;
}

static std::wstring TempDir() {
    wchar_t buf[MAX_PATH + 1] = {};
    GetTempPathW(MAX_PATH + 1, buf);
    return buf;
}

bool Updater::CanInstallUpdate() {
    return _wcsicmp(GetExePath().c_str(), GetInstalledExePath().c_str()) == 0;
}

void Updater::OpenReleasePage() {
    std::wstring url = std::wstring(L"https://github.com/") + GITHUB_REPO + L"/releases/latest";
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void Updater::RemoveOldDownloads() {
    const std::wstring dir = TempDir();
    WIN32_FIND_DATAW fd = {};
    HANDLE h = FindFirstFileW((dir + DOWNLOAD_PREFIX + L"*.exe").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do { DeleteFileW((dir + fd.cFileName).c_str()); } while (FindNextFileW(h, &fd));
    FindClose(h);
}

// Signer name of a file with a valid, trusted Authenticode signature; empty otherwise.
static std::wstring TrustedSigner(const std::wstring& path) {
    WINTRUST_FILE_INFO file = {};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data = {};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    std::wstring name;
    if (WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &data) == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA* prov = WTHelperProvDataFromStateData(data.hWVTStateData);
        CRYPT_PROVIDER_SGNR* signer = prov ? WTHelperGetProvSignerFromChain(prov, 0, FALSE, 0) : nullptr;
        if (signer && signer->csCertChain > 0) {
            wchar_t buf[256] = {};
            CertGetNameStringW(signer->pasCertChain[0].pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, buf, 256);
            name = buf;
        }
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust((HWND)INVALID_HANDLE_VALUE, &action, &data);
    return name;
}

bool Updater::DownloadAndRunSetup(const UpdateCheckResult& info, bool keepHelperTask, std::wstring& outError) {
    if (info.setupUrl.empty() || info.sumsUrl.empty()) {
        outError = L10n::T(L"此版本没有可用的安装包。", L"This release has no installer.");
        return false;
    }
    std::string sums, setup;
    int st = 0;
    if (!HttpGetBytes(Utf8ToWide(info.sumsUrl), sums, st) || !HttpGetBytes(Utf8ToWide(info.setupUrl), setup, st)) {
        outError = L10n::T(L"下载更新失败：", L"Update download failed: ") + HttpErrorText(st);
        return false;
    }
    const std::string expected = FindSha256(sums, SETUP_FILE);
    if (expected.empty()) {
        outError = L10n::UpdateHashMismatch();
        return false;
    }

    const std::wstring path = TempDir() + DOWNLOAD_PREFIX + std::to_wstring(GetCurrentProcessId()) + L"-" +
                              std::to_wstring(GetTickCount64()) + L".exe";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, setup.data(), (DWORD)setup.size(), &written, nullptr) && written == setup.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);

    // Reopen without write/delete sharing before verifying, so that the file which was checked is
    // the file that runs. On success the handle stays open until this process exits.
    HANDLE lock = ok ? CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)
                     : INVALID_HANDLE_VALUE;
    if (lock == INVALID_HANDLE_VALUE) {
        DeleteFileW(path.c_str());
        outError = L10n::T(L"无法保存安装包。", L"Cannot save the installer.");
        return false;
    }
    std::string actual;
    ok = ComputeFileSha256Hex(path, actual) && actual == expected;
    if (!ok) {
        outError = L10n::UpdateHashMismatch();
    } else {
        // A signed build only accepts updates signed by the same publisher.
        const std::wstring signer = TrustedSigner(GetExePath());
        if (!signer.empty() && TrustedSigner(path) != signer) {
            ok = false;
            outError = L10n::T(L"安装包的数字签名无效或发布者不符，已取消更新。",
                               L"The installer is not signed by the same publisher. Update cancelled.");
        }
    }
    if (ok && (INT_PTR)ShellExecuteW(nullptr, L"open", path.c_str(), keepHelperTask ? L"--update --task" : L"--update",
                                     nullptr, SW_SHOWNORMAL) <= 32) {
        ok = false;
        outError = L10n::T(L"无法启动安装包。", L"Cannot start the installer.");
    }
    if (!ok) {
        CloseHandle(lock);
        DeleteFileW(path.c_str());
    }
    return ok;
}

} // namespace lcg
