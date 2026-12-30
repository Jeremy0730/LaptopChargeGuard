#pragma once
#include <string>

namespace lcg {

enum class UpdateStatus {
    UpToDate,
    Available,
    NotPublished,
    Error
};

struct UpdateCheckResult {
    UpdateStatus status = UpdateStatus::Error;
    std::string latestVersion;
    std::string setupUrl;   // LaptopChargeGuard-Setup.exe
    std::string sumsUrl;    // SHA256SUMS.txt
    std::wstring message;
    int httpStatus = 0;
};

class Updater {
public:
    static int CompareSemver(const std::string& a, const std::string& b);
    static UpdateCheckResult CheckLatest();
    // Portable copies are not replaced automatically; they are sent to the download page instead.
    static bool CanInstallUpdate();
    static void OpenReleasePage();
    // Downloads and verifies the installer, then starts it. The installer closes this program.
    // Blocks during the download: call it from a worker thread with COM initialized.
    static bool DownloadAndRunSetup(const UpdateCheckResult& info, bool keepHelperTask, std::wstring& outError);
    static void RemoveOldDownloads();
};

} // namespace lcg
