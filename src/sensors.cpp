#include "sensors.h"
#include "common.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace lcg {

static ULONGLONG g_prevIdle = 0;
static ULONGLONG g_prevKernel = 0;
static ULONGLONG g_prevUser = 0;
static bool g_hasPrevCpu = false;

static ULONGLONG FtToU64(const FILETIME& ft) {
    return ((ULONGLONG)ft.dwHighDateTime << 32) | (ULONGLONG)ft.dwLowDateTime;
}

bool Sensors::IsPlausibleTemp(double c) {
    return std::isfinite(c) && c > 1.0 && c <= 120.0;
}

UsageSnapshot Sensors::ReadUsage() {
    UsageSnapshot snap;
    FILETIME idle = {}, kernel = {}, user = {};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        ULONGLONG i = FtToU64(idle), k = FtToU64(kernel), u = FtToU64(user);
        if (!g_hasPrevCpu) {
            g_prevIdle = i; g_prevKernel = k; g_prevUser = u;
            g_hasPrevCpu = true;
            Sleep(100);
            if (GetSystemTimes(&idle, &kernel, &user)) {
                i = FtToU64(idle); k = FtToU64(kernel); u = FtToU64(user);
            }
        }
        ULONGLONG di = i - g_prevIdle;
        ULONGLONG dk = k - g_prevKernel;
        ULONGLONG du = u - g_prevUser;
        g_prevIdle = i; g_prevKernel = k; g_prevUser = u;
        ULONGLONG total = dk + du;
        if (total > 0) {
            double busy = (double)(total - di) * 100.0 / (double)total;
            if (busy < 0.0) busy = 0.0;
            if (busy > 100.0) busy = 100.0;
            snap.hasCpu = true;
            snap.cpuPercent = busy;
        }
    }

    MEMORYSTATUSEX ms = {};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        snap.hasMemory = true;
        snap.memoryPercent = (double)ms.dwMemoryLoad;
        const double kGb = 1024.0 * 1024.0 * 1024.0;
        snap.totalGb = (double)ms.ullTotalPhys / kGb;
        snap.usedGb = (double)(ms.ullTotalPhys - ms.ullAvailPhys) / kGb;
    }
    return snap;
}

static void ReadNvmeTemp(std::vector<TempReading>& out) {
    HANDLE h = CreateFileW(L"\\\\.\\PhysicalDrive0", 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    BYTE input[12] = {};
    DWORD propId = 52; // StorageDeviceTemperatureProperty
    memcpy(input, &propId, 4);
    BYTE output[1024] = {};
    DWORD returned = 0;
    if (DeviceIoControl(h, 0x2D1400, input, sizeof(input), output, sizeof(output), &returned, nullptr) && returned >= 28) {
        WORD count = 0;
        memcpy(&count, output + 12, 2);
        if (count > 0 && count <= 16) {
            int offset = 24;
            if (offset + 4 <= (int)returned) {
                SHORT raw = 0;
                memcpy(&raw, output + offset + 2, 2);
                if (Sensors::IsPlausibleTemp((double)raw)) {
                    out.push_back({ "ssd", (double)raw, "NVMe" });
                }
            }
        }
    }
    CloseHandle(h);
}

static bool g_nvmlChecked = false;
static bool g_nvmlPresent = false;

static void ReadNvidiaTemp(std::vector<TempReading>& out) {
    if (g_nvmlChecked && !g_nvmlPresent) return;
    HMODULE lib = LoadLibraryW(L"nvml.dll");
    g_nvmlChecked = true;
    if (!lib) { g_nvmlPresent = false; return; }
    g_nvmlPresent = true;
    using FnInit = int(*)();
    using FnShutdown = int(*)();
    using FnCount = int(*)(unsigned int*);
    using FnHandle = int(*)(unsigned int, void**);
    using FnTemp = int(*)(void*, int, unsigned int*);
    auto init = reinterpret_cast<FnInit>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlInit_v2")));
    if (!init) init = reinterpret_cast<FnInit>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlInit")));
    auto shutdown = reinterpret_cast<FnShutdown>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlShutdown")));
    auto countFn = reinterpret_cast<FnCount>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetCount_v2")));
    if (!countFn) countFn = reinterpret_cast<FnCount>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetCount")));
    auto handleFn = reinterpret_cast<FnHandle>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetHandleByIndex_v2")));
    if (!handleFn) handleFn = reinterpret_cast<FnHandle>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetHandleByIndex")));
    auto tempFn = reinterpret_cast<FnTemp>(reinterpret_cast<void*>(GetProcAddress(lib, "nvmlDeviceGetTemperature")));
    if (init && countFn && handleFn && tempFn && init() == 0) {
        unsigned int count = 0;
        if (countFn(&count) == 0 && count > 0) {
            void* dev = nullptr;
            unsigned int temp = 0;
            if (handleFn(0, &dev) == 0 && tempFn(dev, 0, &temp) == 0 && Sensors::IsPlausibleTemp((double)temp)) {
                out.push_back({ "gpu", (double)temp, "nvml" });
            }
        }
        if (shutdown) shutdown();
    }
    FreeLibrary(lib);
}

std::vector<TempReading> Sensors::ReadLocalTemps() {
    std::vector<TempReading> list;
    ReadNvmeTemp(list);
    ReadNvidiaTemp(list);
    return list;
}

std::vector<TempReading> Sensors::MergeTemps(const std::vector<TempReading>& a, const std::vector<TempReading>& b) {
    std::vector<TempReading> out = a;
    for (const auto& item : b) {
        bool exists = false;
        for (const auto& have : out) {
            if (have.id == item.id) { exists = true; break; }
        }
        if (!exists) out.push_back(item);
    }
    return out;
}

std::string Sensors::SerializeTemps(const std::vector<TempReading>& list) {
    std::ostringstream oss;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) oss << ";";
        char buf[32];
        snprintf(buf, sizeof(buf), "%.1f", list[i].celsius);
        oss << list[i].id << "=" << buf;
    }
    return oss.str();
}

std::vector<TempReading> Sensors::DeserializeTemps(const std::string& text) {
    std::vector<TempReading> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t semi = text.find(';', pos);
        std::string part = (semi == std::string::npos) ? text.substr(pos) : text.substr(pos, semi - pos);
        pos = (semi == std::string::npos) ? text.size() : semi + 1;
        size_t eq = part.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string id = part.substr(0, eq);
        double val = atof(part.c_str() + eq + 1);
        if (IsPlausibleTemp(val)) {
            out.push_back({ id, val, "helper" });
        }
    }
    return out;
}

} // namespace lcg
