#include "../src/common.h"
#include "../src/l10n.h"
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <cstdio>
#include <string>

using namespace lcg;

namespace {

constexpr int IDR_EMBEDDED_EXE = 101;
constexpr int IDC_CHK_AUTOSTART = 101;
constexpr int IDC_CHK_DESKTOP = 102;
constexpr int IDC_CHK_AUTH = 103;
constexpr int IDC_BTN_INSTALL = 104;
constexpr int IDC_BTN_LANG = 105;
constexpr int IDC_BTN_CANCEL = 106;
constexpr int IDC_STATUS = 107;

struct SetupState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND hTitle = nullptr, hSub = nullptr, hPath = nullptr, hStatus = nullptr;
    HWND hAutoStart = nullptr, hDesktop = nullptr, hAuth = nullptr;
    HWND hInstall = nullptr, hLang = nullptr, hCancel = nullptr;
    HFONT fTitle = nullptr, fBody = nullptr;
};

bool GetEmbeddedExe(const uint8_t*& data, size_t& size) {
    HRSRC hr = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_EMBEDDED_EXE), RT_RCDATA);
    if (!hr) return false;
    HGLOBAL hg = LoadResource(nullptr, hr);
    if (!hg) return false;
    data = static_cast<const uint8_t*>(LockResource(hg));
    size = (size_t)SizeofResource(nullptr, hr);
    return data != nullptr && size > 1024;
}

// Closes the running program, asking it to exit first.
void StopRunningApp() {
    if (HWND host = FindWindowW(L"LaptopChargeGuardTrayHost", nullptr)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(host, &pid);
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessageW(host, WM_CLOSE, 0, 0);
        if (h) {
            WaitForSingleObject(h, 5000);
            CloseHandle(h);
        }
    }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe = {}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"LaptopChargeGuard.exe") == 0) {
                HANDLE h = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
                if (h) {
                    TerminateProcess(h, 0);
                    WaitForSingleObject(h, 3000);
                    CloseHandle(h);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

bool SaveShortcut(const std::wstring& lnkPath, const std::wstring& targetPath) {
    IShellLinkW* psl = nullptr;
    IPersistFile* ppf = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&psl)) &&
              SUCCEEDED(psl->SetPath(targetPath.c_str())) &&
              SUCCEEDED(psl->SetWorkingDirectory(GetInstallDir().c_str())) &&
              SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf)) &&
              SUCCEEDED(ppf->Save(lnkPath.c_str(), TRUE));
    if (ppf) ppf->Release();
    if (psl) psl->Release();
    return ok;
}

bool ShortcutPointsTo(const std::wstring& lnkPath, const std::wstring& targetPath) {
    IShellLinkW* psl = nullptr;
    IPersistFile* ppf = nullptr;
    wchar_t buf[MAX_PATH] = {};
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&psl)) &&
              SUCCEEDED(psl->QueryInterface(IID_IPersistFile, (void**)&ppf)) &&
              SUCCEEDED(ppf->Load(lnkPath.c_str(), STGM_READ)) &&
              SUCCEEDED(psl->GetPath(buf, MAX_PATH, nullptr, SLGP_RAWPATH)) &&
              _wcsicmp(buf, targetPath.c_str()) == 0;
    if (ppf) ppf->Release();
    if (psl) psl->Release();
    return ok;
}

// Another program may briefly hold an existing shortcut, so check the saved file and retry.
bool CreateShortcut(const std::wstring& lnkPath, const std::wstring& targetPath) {
    const bool uninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    bool ok = false;
    for (int attempt = 0; attempt < 5 && !ok; ++attempt) {
        if (attempt > 0) {
            Sleep(400);
            DeleteFileW(lnkPath.c_str());
        }
        ok = SaveShortcut(lnkPath, targetPath) && ShortcutPointsTo(lnkPath, targetPath);
    }
    if (uninit) CoUninitialize();
    return ok;
}

std::wstring GetStartMenuLnk() {
    wchar_t buf[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_PROGRAMS, nullptr, 0, buf);
    return std::wstring(buf) + L"\\LaptopChargeGuard.lnk";
}

std::wstring GetDesktopLnk() {
    wchar_t buf[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr, 0, buf);
    return std::wstring(buf) + L"\\LaptopChargeGuard.lnk";
}

const wchar_t* const UNINSTALL_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LaptopChargeGuard";
const wchar_t* const RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring GetUninstallerPath() { return GetInstallDir() + L"\\Uninstall.exe"; }

void RegisterUninstallKey() {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, UNINSTALL_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) return;
    auto setSz = [&](const wchar_t* name, const std::wstring& val) {
        RegSetValueExW(hKey, name, 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    };
    setSz(L"DisplayName", L"LaptopChargeGuard");
    setSz(L"DisplayVersion", APP_VERSION);
    setSz(L"DisplayIcon", GetInstalledExePath());
    setSz(L"Publisher", L"Jianlong Chen");
    setSz(L"InstallLocation", GetInstallDir());
    setSz(L"UninstallString", L"\"" + GetUninstallerPath() + L"\" --uninstall");
    DWORD one = 1;
    RegSetValueExW(hKey, L"NoModify", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegSetValueExW(hKey, L"NoRepair", 0, REG_DWORD, (const BYTE*)&one, sizeof(one));
    RegCloseKey(hKey);
}

enum MachineExit : int { MX_OK = 0, MX_FILES = 10, MX_TASK = 11, MX_CANCELLED = 12 };

int WaitExitCode(HANDLE process) {
    DWORD code = 1;
    WaitForSingleObject(process, INFINITE);
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    return (int)code;
}

// Runs this installer again with administrator rights and returns its exit code.
int RunSelfElevated(HWND owner, const wchar_t* args) {
    const std::wstring self = GetExePath();
    SHELLEXECUTEINFOW sei = {}; sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args;
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) return MX_CANCELLED;
    return WaitExitCode(sei.hProcess);
}

int RunInstalledApp(const wchar_t* args) {
    const std::wstring exe = GetInstalledExePath();
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si = {}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return 1;
    CloseHandle(pi.hThread);
    return WaitExitCode(pi.hProcess);
}

// Elevated part of the installation: Program Files, HKLM and the helper task.
int MachineInstall(bool withTask) {
    const uint8_t* data = nullptr;
    size_t sz = 0;
    if (!GetEmbeddedExe(data, sz)) return MX_FILES;
    StopRunningApp();
    CreateDirectoryW(GetInstallDir().c_str(), nullptr);
    HANDLE h = CreateFileW(GetInstalledExePath().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return MX_FILES;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data, (DWORD)sz, &written, nullptr) && written == (DWORD)sz;
    CloseHandle(h);
    if (!ok || !CopyFileW(GetExePath().c_str(), GetUninstallerPath().c_str(), FALSE)) return MX_FILES;
    RegisterUninstallKey();
    if (withTask && RunInstalledApp(L"--install-task") != 0) return MX_TASK;
    return MX_OK;
}

// A running program cannot delete itself but can be renamed, which lets its folder go right away.
void RemoveProgramFile(const std::wstring& path) {
    if (DeleteFileW(path.c_str()) || !FileExists(path)) return;
    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    std::wstring moved = std::wstring(win) + L"\\Temp\\LaptopChargeGuard-" + std::to_wstring(GetCurrentProcessId()) +
                         L"-" + std::to_wstring(GetTickCount64()) + L".tmp";
    MoveFileExW((MoveFileExW(path.c_str(), moved.c_str(), 0) ? moved : path).c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
}

int MachineUninstall() {
    StopRunningApp();
    if (FileExists(GetInstalledExePath()) && RunInstalledApp(L"--uninstall-task") != 0) return MX_TASK;
    RemoveProgramFile(GetInstalledExePath());
    RemoveProgramFile(GetUninstallerPath());
    if (!RemoveDirectoryW(GetInstallDir().c_str())) MoveFileExW(GetInstallDir().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    RegDeleteKeyW(HKEY_LOCAL_MACHINE, UNINSTALL_KEY);
    return MX_OK;
}

bool HasAutoStart() {
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, L"LaptopChargeGuard", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

void SetAutoStart(bool enable) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return;
    if (enable) {
        std::wstring val = L"\"" + GetInstalledExePath() + L"\"";
        RegSetValueExW(key, L"LaptopChargeGuard", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, L"LaptopChargeGuard");
    }
    RegCloseKey(key);
}

std::wstring MachineError(int code) {
    if (code == MX_CANCELLED) return L10n::T(L"未获得管理员权限，操作已取消。", L"Administrator permission was not granted. Cancelled.");
    if (code == MX_FILES) return L10n::T(L"无法写入安装目录。", L"Cannot write to the installation folder.");
    if (code == MX_TASK) return L10n::T(L"无法更新硬件控制任务。", L"Cannot update the hardware control task.");
    return L10n::T(L"操作失败，代码 ", L"Failed with code ") + std::to_wstring(code);
}

bool PerformInstall(HWND owner, bool autoStart, bool desktopShortcut, bool authTask, std::wstring& outErr, std::wstring& outWarning) {
    int code = RunSelfElevated(owner, authTask ? L"--machine-install --task" : L"--machine-install");
    // Without the task the program still works and offers authorization itself.
    if (code != MX_OK && code != MX_TASK) { outErr = MachineError(code); return false; }

    const std::wstring exe = GetInstalledExePath();
    bool shortcutsOk = CreateShortcut(GetStartMenuLnk(), exe);
    if (desktopShortcut) shortcutsOk = CreateShortcut(GetDesktopLnk(), exe) && shortcutsOk;
    if (!shortcutsOk) {
        LogError(L"Setup could not write a shortcut");
        outWarning = L10n::T(L"程序已安装，但快捷方式未能更新。请直接运行：\n", L"The program is installed, but a shortcut could not be updated. Run it from:\n") + exe;
    }
    SetAutoStart(autoStart);
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, GetInstallDir().c_str(), SW_SHOWNORMAL);
    return true;
}

int PerformUpdate(bool withTask) {
    std::wstring err, warning;
    if (PerformInstall(nullptr, HasAutoStart(), FileExists(GetDesktopLnk()), withTask, err, warning)) {
        if (!warning.empty()) MessageBoxW(nullptr, warning.c_str(), L"LaptopChargeGuard Setup", MB_OK | MB_ICONWARNING);
        return 0;
    }
    MessageBoxW(nullptr, err.c_str(), L"LaptopChargeGuard Setup", MB_OK | MB_ICONERROR);
    return 1;
}

int PerformUninstall() {
    // Do not keep the installation folder in use as the current directory.
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    SetCurrentDirectoryW(sys);

    int code = RunSelfElevated(nullptr, L"--machine-uninstall");
    if (code != MX_OK) {
        MessageBoxW(nullptr, MachineError(code).c_str(), L"LaptopChargeGuard Setup", MB_OK | MB_ICONERROR);
        return 1;
    }
    DeleteFileW(GetStartMenuLnk().c_str());
    DeleteFileW(GetDesktopLnk().c_str());
    SetAutoStart(false);
    const std::wstring data = GetAppDataDir();
    DeleteFileW((data + L"\\config.json").c_str());
    DeleteFileW((data + L"\\app.log").c_str());
    RemoveDirectoryW(data.c_str());  // only succeeds if nothing else is in it
    MessageBoxW(nullptr,
        L10n::T(L"LaptopChargeGuard 已卸载。", L"LaptopChargeGuard has been uninstalled.").c_str(),
        L"LaptopChargeGuard Setup", MB_OK | MB_ICONINFORMATION);
    return 0;
}

// Keeps this file from being replaced between now and the administrator prompt.
void LockSelf() {
    CreateFileW(GetExePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

void RefreshLabels(SetupState* st) {
    bool zh = L10n::IsChinese();
    SetWindowTextW(st->hwnd, zh ? L"LaptopChargeGuard 安装程序" : L"LaptopChargeGuard Setup");
    SetWindowTextW(st->hTitle, L"LaptopChargeGuard v" LCG_VERSION_STR);
    SetWindowTextW(st->hSub, zh ? L"原生轻量级笔记本电池充电保护与硬件监控（内存占用约 2 MB）"
                                : L"Native Lightweight Laptop Charge Guard & Telemetry (~2 MB RAM)");
    std::wstring pathTxt = (zh ? L"安装目录：" : L"Install path: ") + GetInstallDir();
    SetWindowTextW(st->hPath, pathTxt.c_str());
    SetWindowTextW(st->hAutoStart, zh ? L"开机自动启动" : L"Launch at Windows startup");
    SetWindowTextW(st->hDesktop, zh ? L"创建桌面快捷方式" : L"Create Desktop shortcut");
    SetWindowTextW(st->hAuth, zh ? L"启用硬件充电控制（创建提权计划任务）" : L"Enable hardware charge control (creates an elevated task)");
    SetWindowTextW(st->hInstall, zh ? L"立即安装" : L"Install");
    SetWindowTextW(st->hCancel, zh ? L"取消" : L"Cancel");
    SetWindowTextW(st->hLang, zh ? L"EN" : L"中");
}

LRESULT CALLBACK SetupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<SetupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            st = static_cast<SetupState*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)st);
            st->hwnd = hwnd;
            UINT dpi = GetDpiForWindow(hwnd);
            if (!dpi) dpi = 96;
            auto S = [&](int d) { return MulDiv(d, (int)dpi, 96); };
            st->fTitle = CreateFontW(-MulDiv(13, (int)dpi, 72), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
            st->fBody = CreateFontW(-MulDiv(9, (int)dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

            st->hTitle = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, S(20), S(16), S(360), S(26), hwnd, nullptr, st->hInst, nullptr);
            st->hLang = CreateWindowW(L"BUTTON", L"EN", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, S(390), S(14), S(48), S(26), hwnd, (HMENU)(INT_PTR)IDC_BTN_LANG, st->hInst, nullptr);
            st->hSub = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, S(20), S(44), S(418), S(22), hwnd, nullptr, st->hInst, nullptr);
            st->hPath = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, S(20), S(74), S(418), S(22), hwnd, nullptr, st->hInst, nullptr);
            st->hAutoStart = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, S(20), S(106), S(400), S(24), hwnd, (HMENU)(INT_PTR)IDC_CHK_AUTOSTART, st->hInst, nullptr);
            st->hDesktop = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, S(20), S(134), S(400), S(24), hwnd, (HMENU)(INT_PTR)IDC_CHK_DESKTOP, st->hInst, nullptr);
            st->hAuth = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, S(20), S(162), S(400), S(24), hwnd, (HMENU)(INT_PTR)IDC_CHK_AUTH, st->hInst, nullptr);
            st->hStatus = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE, S(20), S(194), S(418), S(22), hwnd, (HMENU)(INT_PTR)IDC_STATUS, st->hInst, nullptr);
            st->hInstall = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, S(244), S(224), S(96), S(30), hwnd, (HMENU)(INT_PTR)IDC_BTN_INSTALL, st->hInst, nullptr);
            st->hCancel = CreateWindowW(L"BUTTON", L"", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, S(348), S(224), S(90), S(30), hwnd, (HMENU)(INT_PTR)IDC_BTN_CANCEL, st->hInst, nullptr);

            SendMessageW(st->hTitle, WM_SETFONT, (WPARAM)st->fTitle, TRUE);
            for (HWND h : { st->hSub, st->hPath, st->hAutoStart, st->hDesktop, st->hAuth, st->hStatus, st->hInstall, st->hCancel, st->hLang }) {
                SendMessageW(h, WM_SETFONT, (WPARAM)st->fBody, TRUE);
            }
            SendMessageW(st->hAutoStart, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(st->hAuth, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(st->hInstall, BCM_SETSHIELD, 0, TRUE);
            RefreshLabels(st);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDC_BTN_LANG && st) {
                L10n::Apply(L10n::IsChinese() ? "en" : "zh");
                RefreshLabels(st);
            } else if (LOWORD(wp) == IDC_BTN_CANCEL) {
                PostQuitMessage(0);
            } else if (LOWORD(wp) == IDC_BTN_INSTALL && st) {
                bool autoS = SendMessageW(st->hAutoStart, BM_GETCHECK, 0, 0) == BST_CHECKED;
                bool desk = SendMessageW(st->hDesktop, BM_GETCHECK, 0, 0) == BST_CHECKED;
                bool auth = SendMessageW(st->hAuth, BM_GETCHECK, 0, 0) == BST_CHECKED;
                std::wstring err, warning;
                if (PerformInstall(hwnd, autoS, desk, auth, err, warning)) {
                    if (!warning.empty()) MessageBoxW(hwnd, warning.c_str(), L"LaptopChargeGuard Setup", MB_OK | MB_ICONWARNING);
                    MessageBoxW(hwnd,
                        L10n::IsChinese() ? L"安装完成，LaptopChargeGuard 已在托盘启动！" : L"Installation complete! LaptopChargeGuard is now running in the tray.",
                        L"LaptopChargeGuard Setup", MB_OK | MB_ICONINFORMATION);
                    PostQuitMessage(0);
                } else {
                    MessageBoxW(hwnd, err.c_str(), L"LaptopChargeGuard Setup", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        case WM_DESTROY:
            if (st) {
                if (st->fTitle) DeleteObject(st->fTitle);
                if (st->fBody) DeleteObject(st->fBody);
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);
    L10n::Apply("auto");

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        std::wstring a1 = argv[1];
        if (a1 == L"--uninstall") {
            LocalFree(argv);
            return PerformUninstall();
        }
        const bool task = argc >= 3 && wcscmp(argv[2], L"--task") == 0;
        if (a1 == L"--update") { LocalFree(argv); LockSelf(); return PerformUpdate(task); }
        if (a1 == L"--machine-install") { LocalFree(argv); return MachineInstall(task); }
        if (a1 == L"--machine-uninstall") { LocalFree(argv); return MachineUninstall(); }
        if (a1 == L"--selftest") {
            if (AttachConsole(ATTACH_PARENT_PROCESS)) {
                freopen("CONOUT$", "w", stdout);
            }
            const uint8_t* data = nullptr;
            size_t sz = 0;
            if (!GetEmbeddedExe(data, sz)) {
                printf("SetupSelfTest: FAIL (missing RCDATA 101)\n");
                LocalFree(argv);
                return 1;
            }
            std::string sha;
            ComputeSha256Hex(data, sz, sha);
            char buf[256];
            snprintf(buf, sizeof(buf), "SetupSelfTest: OK embedded_bytes=%zu sha256=%s\n", sz, sha.c_str());
            HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
            if (hOut && hOut != INVALID_HANDLE_VALUE && GetFileType(hOut) != FILE_TYPE_UNKNOWN) {
                DWORD w = 0; WriteFile(hOut, buf, (DWORD)strlen(buf), &w, nullptr);
            } else { fputs(buf, stdout); fflush(stdout); }
            LocalFree(argv);
            return 0;
        }
    }
    if (argv) LocalFree(argv);
    LockSelf();

    WNDCLASSEXW wc = {}; wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = SetupProc;
    wc.hInstance = hInst;
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LaptopChargeGuardSetupClass";
    RegisterClassExW(&wc);

    SetupState st;
    st.hInst = hInst;
    int dpi = 96;
    HDC hdc = GetDC(nullptr);
    if (hdc) { dpi = GetDeviceCaps(hdc, LOGPIXELSX); ReleaseDC(nullptr, hdc); }
    int w = MulDiv(470, dpi, 96);
    int h = MulDiv(305, dpi, 96);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"LaptopChargeGuard Setup",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        sx, sy, w, h, nullptr, nullptr, hInst, &st);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
