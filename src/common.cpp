#include "common.h"
#include <shlobj.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <mutex>

namespace lcg {

static std::mutex g_logMutex;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring GetAppDataDir() {
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf))) {
        std::wstring dir = std::wstring(buf) + L"\\LaptopChargeGuard";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    return L".";
}

std::wstring GetExePath() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, n);
}

std::wstring GetInstallDir() {
    wchar_t buf[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, SHGFP_TYPE_CURRENT, buf)))
        return L"C:\\Program Files\\LaptopChargeGuard";
    return std::wstring(buf) + L"\\LaptopChargeGuard";
}

std::wstring GetInstalledExePath() { return GetInstallDir() + L"\\LaptopChargeGuard.exe"; }

bool FileExists(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool IsProcessElevated() {
    BOOL isAdmin = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
            0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin != FALSE;
}

bool ReadTextFileUtf8(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz = {};
    bool ok = false;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart >= 0 && sz.QuadPart <= 16 * 1024 * 1024) {
        out.resize((size_t)sz.QuadPart);
        DWORD read = 0;
        if (sz.QuadPart == 0 || (ReadFile(h, &out[0], (DWORD)sz.QuadPart, &read, nullptr) && read == (DWORD)sz.QuadPart)) {
            if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB && (unsigned char)out[2] == 0xBF)
                out.erase(0, 3);
            ok = true;
        }
    }
    CloseHandle(h);
    return ok;
}

bool WriteTextFileAtomicUtf8(const std::wstring& path, const std::string& content) {
    size_t sep = path.find_last_of(L"\\/");
    if (sep != std::wstring::npos) {
        CreateDirectoryW(path.substr(0, sep).c_str(), nullptr);
    }
    wchar_t tmpSuffix[64];
    swprintf(tmpSuffix, 64, L".%lu.%lu.tmp", GetCurrentProcessId(), GetTickCount());
    std::wstring tmp = path + tmpSuffix;
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = content.empty() || (WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr) && written == (DWORD)content.size());
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

static void WriteLogLine(const char* level, const std::wstring& msg) {
    // The log is in a user-writable folder; an elevated process must not write there.
    if (IsProcessElevated()) return;
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    char head[64];
    snprintf(head, sizeof(head), "%04d-%02d-%02d %02d:%02d:%02d [%s] ",
        st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, level);
    std::string line = std::string(head) + WideToUtf8(msg) + "\r\n";
    std::lock_guard<std::mutex> lock(g_logMutex);
    std::wstring path = GetAppDataDir() + L"\\app.log";
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, line.data(), (DWORD)line.size(), &written, nullptr);
        CloseHandle(h);
    }
}

void LogInfo(const std::wstring& msg) { WriteLogLine("INFO", msg); }
void LogError(const std::wstring& msg) { WriteLogLine("ERROR", msg); }

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    return out;
}

static size_t FindJsonKey(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(needle, pos)) != std::string::npos) {
        size_t p = pos + needle.size();
        while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
        if (p < json.size() && json[p] == ':') {
            ++p;
            while (p < json.size() && (json[p] == ' ' || json[p] == '\t' || json[p] == '\r' || json[p] == '\n')) ++p;
            return p;
        }
        pos += needle.size();
    }
    return std::string::npos;
}

std::string JsonGetString(const std::string& json, const std::string& key, const std::string& fallback) {
    size_t p = FindJsonKey(json, key);
    if (p == std::string::npos || p >= json.size() || json[p] != '"') return fallback;
    ++p;
    std::string out;
    while (p < json.size() && json[p] != '"') {
        if (json[p] == '\\' && p + 1 < json.size()) {
            ++p;
            switch (json[p]) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(json[p]); break;
            }
        } else {
            out.push_back(json[p]);
        }
        ++p;
    }
    return out;
}

int JsonGetInt(const std::string& json, const std::string& key, int fallback) {
    size_t p = FindJsonKey(json, key);
    if (p == std::string::npos || p >= json.size()) return fallback;
    char* end = nullptr;
    long v = strtol(json.c_str() + p, &end, 10);
    if (end == json.c_str() + p) return fallback;
    return (int)v;
}

bool JsonGetBool(const std::string& json, const std::string& key, bool fallback) {
    size_t p = FindJsonKey(json, key);
    if (p == std::string::npos || p >= json.size()) return fallback;
    if (json.compare(p, 4, "true") == 0) return true;
    if (json.compare(p, 5, "false") == 0) return false;
    return fallback;
}

// feed(hash) passes all input to BCryptHashData and returns false on failure.
template <typename Feed>
static bool Sha256Hex(Feed feed, std::string& outHex) {
    outHex.clear();
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    uint8_t hash[32] = {};
    bool ok = false;
    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
        ok = feed(hHash) && BCryptFinishHash(hHash, hash, sizeof(hash), 0) == 0;
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    if (!ok) return false;
    static const char* const hex = "0123456789ABCDEF";
    for (uint8_t b : hash) {
        outHex.push_back(hex[b >> 4]);
        outHex.push_back(hex[b & 0xF]);
    }
    return true;
}

bool ComputeSha256Hex(const uint8_t* data, size_t len, std::string& outHex) {
    return Sha256Hex([&](BCRYPT_HASH_HANDLE hash) {
        return len == 0 || BCryptHashData(hash, (PUCHAR)data, (ULONG)len, 0) == 0;
    }, outHex);
}

bool ComputeFileSha256Hex(const std::wstring& path, std::string& outHex) {
    outHex.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = Sha256Hex([&](BCRYPT_HASH_HANDLE hash) {
        uint8_t buf[65536];
        for (;;) {
            DWORD read = 0;
            if (!ReadFile(h, buf, sizeof(buf), &read, nullptr)) return false;
            if (read == 0) return true;
            if (BCryptHashData(hash, buf, read, 0) != 0) return false;
        }
    }, outHex);
    CloseHandle(h);
    return ok;
}

static uint32_t Crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
        c = table[(c ^ data[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static void AppendBe32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back((uint8_t)((x >> 24) & 0xFF));
    v.push_back((uint8_t)((x >> 16) & 0xFF));
    v.push_back((uint8_t)((x >> 8) & 0xFF));
    v.push_back((uint8_t)(x & 0xFF));
}

static void AppendChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
    AppendBe32(out, (uint32_t)len);
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0) out.insert(out.end(), data, data + len);
    uint32_t crc = Crc32(out.data() + start, 4 + len);
    AppendBe32(out, crc);
}

bool SaveBgraToPng(const std::wstring& path, const uint8_t* bgra, int width, int height) {
    if (!bgra || width <= 0 || height <= 0) return false;
    size_t rowBytes = 1 + (size_t)width * 4;
    std::vector<uint8_t> raw(rowBytes * (size_t)height);
    for (int y = 0; y < height; ++y) {
        uint8_t* dst = raw.data() + (size_t)y * rowBytes;
        const uint8_t* src = bgra + (size_t)y * (size_t)width * 4;
        dst[0] = 0; // filter None
        for (int x = 0; x < width; ++x) {
            dst[1 + x * 4 + 0] = src[x * 4 + 2]; // R
            dst[1 + x * 4 + 1] = src[x * 4 + 1]; // G
            dst[1 + x * 4 + 2] = src[x * 4 + 0]; // B
            dst[1 + x * 4 + 3] = 255;            // A
        }
    }
    // Wrap raw in zlib stored blocks (no compression needed for selftest PNG)
    std::vector<uint8_t> z;
    z.reserve(raw.size() + (raw.size() / 65535 + 1) * 5 + 6);
    z.push_back(0x78);
    z.push_back(0x01);
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    size_t offset = 0;
    while (offset < raw.size()) {
        size_t chunk = std::min<size_t>(65535, raw.size() - offset);
        uint8_t finalFlag = (offset + chunk >= raw.size()) ? 1 : 0;
        z.push_back(finalFlag);
        uint16_t len16 = (uint16_t)chunk;
        uint16_t nlen16 = (uint16_t)(~len16);
        z.push_back((uint8_t)(len16 & 0xFF));
        z.push_back((uint8_t)((len16 >> 8) & 0xFF));
        z.push_back((uint8_t)(nlen16 & 0xFF));
        z.push_back((uint8_t)((nlen16 >> 8) & 0xFF));
        z.insert(z.end(), raw.data() + offset, raw.data() + offset + chunk);
        offset += chunk;
    }
    AppendBe32(z, (s2 << 16) | s1);

    std::vector<uint8_t> png;
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    png.insert(png.end(), sig, sig + 8);
    uint8_t ihdr[13] = {};
    ihdr[0] = (uint8_t)((width >> 24) & 0xFF);
    ihdr[1] = (uint8_t)((width >> 16) & 0xFF);
    ihdr[2] = (uint8_t)((width >> 8) & 0xFF);
    ihdr[3] = (uint8_t)(width & 0xFF);
    ihdr[4] = (uint8_t)((height >> 24) & 0xFF);
    ihdr[5] = (uint8_t)((height >> 16) & 0xFF);
    ihdr[6] = (uint8_t)((height >> 8) & 0xFF);
    ihdr[7] = (uint8_t)(height & 0xFF);
    ihdr[8] = 8; // bit depth
    ihdr[9] = 6; // RGBA
    AppendChunk(png, "IHDR", ihdr, sizeof(ihdr));
    AppendChunk(png, "IDAT", z.data(), z.size());
    AppendChunk(png, "IEND", nullptr, 0);

    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, png.data(), (DWORD)png.size(), &written, nullptr) && written == (DWORD)png.size();
    CloseHandle(h);
    return ok != FALSE;
}

} // namespace lcg
