#include "privilege.h"
#include "backends.h"
#include "wmi_helper.h"
#include "common.h"
#include <windows.h>
#include <shellapi.h>
#include <sddl.h>
#include <taskschd.h>
#include <bcrypt.h>
#include <mutex>
#include <sstream>

namespace lcg {

// The elevated helper is a scheduled task that runs the copy of this program in Program Files,
// which only administrators can modify. Each request passes the random name of a pipe owned by the
// caller; the helper connects to it, so it never reads or writes files in user-writable folders.
static const wchar_t* const HELPER_ARGS = L"--helper-run $(Arg0)";
static const wchar_t* const PIPE_PREFIX = L"LaptopChargeGuard.";
static const size_t PIPE_RANDOM_CHARS = 32;
static const DWORD PIPE_BUFFER = 4096;

static const GUID kClsidTaskScheduler = { 0x0f87369f, 0xa4e5, 0x4cfc, { 0xbd, 0x3e, 0x73, 0xe6, 0x15, 0x45, 0x72, 0xdd } };
static const GUID kIidTaskService = { 0x2faba4c7, 0x4da9, 0x4013, { 0x96, 0x97, 0x20, 0xcc, 0x3f, 0xd4, 0x0f, 0x85 } };
static const GUID kIidExecAction = { 0x4c3d624d, 0xfd6b, 0x49a3, { 0xb9, 0xb7, 0x09, 0xcb, 0x3c, 0xd3, 0xf0, 0x47 } };

static std::mutex g_helperMutex;

struct Bstr {
    BSTR s;
    explicit Bstr(const std::wstring& v) : s(SysAllocString(v.c_str())) {}
    ~Bstr() { SysFreeString(s); }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
};

static VARIANT EmptyVariant() {
    VARIANT v;
    VariantInit(&v);
    return v;
}

// Root folder of the Task Scheduler library, valid for the lifetime of the object.
class TaskFolder {
    bool uninit_ = false;
    ITaskFolder* folder_ = nullptr;
public:
    TaskFolder() {
        uninit_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        ITaskService* svc = nullptr;
        if (FAILED(CoCreateInstance(kClsidTaskScheduler, nullptr, CLSCTX_INPROC_SERVER, kIidTaskService, (void**)&svc)) || !svc) return;
        VARIANT e = EmptyVariant();
        if (SUCCEEDED(svc->Connect(e, e, e, e))) {
            Bstr root(L"\\");
            svc->GetFolder(root.s, &folder_);
        }
        svc->Release();
    }
    ~TaskFolder() {
        if (folder_) folder_->Release();
        if (uninit_) CoUninitialize();
    }
    TaskFolder(const TaskFolder&) = delete;
    TaskFolder& operator=(const TaskFolder&) = delete;

    ITaskFolder* operator->() const { return folder_; }
    explicit operator bool() const { return folder_ != nullptr; }

    IRegisteredTask* Get() const {
        IRegisteredTask* task = nullptr;
        Bstr name(TASK_NAME);
        if (!folder_ || FAILED(folder_->GetTask(name.s, &task))) return nullptr;
        return task;
    }
};

bool PrivilegeHelper::IsAdministrator() { return IsProcessElevated(); }

// True only for a task that runs the protected copy with the arguments this version uses.
static bool TaskMatches(IRegisteredTask* task) {
    bool match = false;
    ITaskDefinition* def = nullptr;
    IActionCollection* actions = nullptr;
    IAction* action = nullptr;
    IExecAction* exec = nullptr;
    if (SUCCEEDED(task->get_Definition(&def)) && def &&
        SUCCEEDED(def->get_Actions(&actions)) && actions &&
        SUCCEEDED(actions->get_Item(1, &action)) && action &&
        SUCCEEDED(action->QueryInterface(kIidExecAction, (void**)&exec)) && exec) {
        BSTR path = nullptr, args = nullptr;
        exec->get_Path(&path);
        exec->get_Arguments(&args);
        match = path && args && _wcsicmp(path, GetInstalledExePath().c_str()) == 0 && wcscmp(args, HELPER_ARGS) == 0;
        SysFreeString(path);
        SysFreeString(args);
    }
    if (exec) exec->Release();
    if (action) action->Release();
    if (actions) actions->Release();
    if (def) def->Release();
    return match;
}

bool PrivilegeHelper::IsTaskRegistered() {
    if (!FileExists(GetInstalledExePath())) return false;
    TaskFolder folder;
    IRegisteredTask* task = folder.Get();
    if (!task) return false;
    bool ok = TaskMatches(task);
    task->Release();
    return ok;
}

static std::wstring EscapeXml(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 8);
    for (wchar_t c : s) {
        switch (c) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

static std::wstring CurrentUserSid() {
    std::wstring out;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return out;
    DWORD cb = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &cb);
    std::vector<BYTE> buf(cb);
    LPWSTR sid = nullptr;
    if (cb && GetTokenInformation(token, TokenUser, buf.data(), cb, &cb) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &sid)) {
        out = sid;
        LocalFree(sid);
    }
    CloseHandle(token);
    return out;
}

// A portable copy may sit in a folder any program can write to, so it is never registered itself:
// it is copied to Program Files first. An existing full installation is left alone.
static bool EnsureProtectedCopy() {
    const std::wstring target = GetInstalledExePath();
    if (_wcsicmp(GetExePath().c_str(), target.c_str()) == 0) return true;
    if (FileExists(target) && FileExists(GetInstallDir() + L"\\Uninstall.exe")) return true;
    CreateDirectoryW(GetInstallDir().c_str(), nullptr);
    return CopyFileW(GetExePath().c_str(), target.c_str(), FALSE) != FALSE;
}

static std::wstring BuildTaskXml(const std::wstring& userSid) {
    return
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo><Description>Reads and sets the battery charge limit for LaptopChargeGuard</Description></RegistrationInfo>\r\n"
        L"  <Triggers />\r\n"
        L"  <Principals><Principal id=\"Author\">\r\n"
        L"    <UserId>" + EscapeXml(userSid) + L"</UserId>\r\n"
        L"    <LogonType>InteractiveToken</LogonType>\r\n"
        L"    <RunLevel>HighestAvailable</RunLevel>\r\n"
        L"  </Principal></Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <MultipleInstancesPolicy>Parallel</MultipleInstancesPolicy>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
        L"    <Enabled>true</Enabled>\r\n"
        L"    <ExecutionTimeLimit>PT2M</ExecutionTimeLimit>\r\n"
        L"    <Priority>7</Priority>\r\n"
        L"  </Settings>\r\n"
        L"  <Actions Context=\"Author\"><Exec>\r\n"
        L"    <Command>" + EscapeXml(GetInstalledExePath()) + L"</Command>\r\n"
        L"    <Arguments>" + EscapeXml(HELPER_ARGS) + L"</Arguments>\r\n"
        L"    <WorkingDirectory>" + EscapeXml(GetInstallDir()) + L"</WorkingDirectory>\r\n"
        L"  </Exec></Actions>\r\n"
        L"</Task>\r\n";
}

bool PrivilegeHelper::InstallTask() {
    const std::wstring sid = CurrentUserSid();
    if (sid.empty() || !EnsureProtectedCopy()) return false;
    {
        TaskFolder folder;
        if (!folder) return false;
        Bstr name(TASK_NAME), xml(BuildTaskXml(sid));
        VARIANT e = EmptyVariant();
        auto registerTask = [&]() {
            IRegisteredTask* task = nullptr;
            HRESULT hr = folder->RegisterTask(name.s, xml.s, TASK_CREATE_OR_UPDATE, e, e, TASK_LOGON_INTERACTIVE_TOKEN, e, &task);
            if (task) task->Release();
            return SUCCEEDED(hr);
        };
        if (!registerTask()) {
            // Overwriting a damaged registration can fail; remove it and try once more.
            folder->DeleteTask(name.s, 0);
            if (!registerTask()) return false;
        }
    }
    return IsTaskRegistered();
}

bool PrivilegeHelper::UninstallTask() {
    {
        TaskFolder folder;
        if (!folder) return false;
        Bstr name(TASK_NAME);
        folder->DeleteTask(name.s, 0);
        if (IRegisteredTask* task = folder.Get()) {
            task->Release();
            return false;
        }
    }
    // Remove the copy made for a portable version; a full installation has its own uninstaller.
    if (!FileExists(GetInstallDir() + L"\\Uninstall.exe") &&
        _wcsicmp(GetExePath().c_str(), GetInstalledExePath().c_str()) != 0) {
        DeleteFileW(GetInstalledExePath().c_str());
        RemoveDirectoryW(GetInstallDir().c_str());
    }
    return true;
}

static bool LaunchElevated(const wchar_t* arg) {
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    std::wstring exe = GetExePath();
    sei.lpFile = exe.c_str();
    sei.lpParameters = arg;
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) return false;
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 30000);
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        return code == 0;
    }
    return true;
}

bool PrivilegeHelper::RequestInstallTask() {
    bool ok = IsAdministrator() ? InstallTask() : LaunchElevated(L"--install-task");
    if (ok) LogInfo(L"Installed scheduled task LaptopChargeGuardHelper");
    else LogError(L"Failed to install scheduled task");
    return ok;
}

static std::string ThresholdJson(const ThresholdReading& r) {
    std::ostringstream o;
    o << "{\"ok\":" << (r.ok ? "true" : "false") << ",\"start\":" << r.start << ",\"stop\":" << r.stop
      << ",\"error\":\"" << JsonEscape(r.error) << "\"}";
    return o.str();
}

static bool IsValidPipeName(const std::wstring& name) {
    const std::wstring prefix = PIPE_PREFIX;
    if (name.size() != prefix.size() + PIPE_RANDOM_CHARS || name.compare(0, prefix.size(), prefix) != 0) return false;
    return name.find_first_not_of(L"0123456789abcdef", prefix.size()) == std::wstring::npos;
}

int PrivilegeHelper::RunHelper(const std::wstring& pipeName) {
    if (!IsValidPipeName(pipeName)) return 2;
    // Identification level: the pipe owner must not be able to impersonate this elevated process.
    HANDLE pipe = CreateFileW((L"\\\\.\\pipe\\" + pipeName).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) return 3;
    DWORD mode = PIPE_READMODE_MESSAGE;
    SetNamedPipeHandleState(pipe, &mode, nullptr, nullptr);

    std::string req(PIPE_BUFFER, '\0');
    DWORD n = 0;
    if (!ReadFile(pipe, &req[0], (DWORD)req.size(), &n, nullptr)) {
        CloseHandle(pipe);
        return 4;
    }
    req.resize(n);

    std::string op = JsonGetString(req, "op"), res;
    BackendRegistry::Detect(true);
    if (op == "read") {
        res = ThresholdJson(BackendRegistry::Active().ReadThreshold());
    } else if (op == "set") {
        res = ThresholdJson(BackendRegistry::Active().SetThreshold(JsonGetInt(req, "start", 0), JsonGetInt(req, "stop", 100)));
    } else if (op == "temps") {
        res = "{\"ok\":true,\"temps\":\"" + JsonEscape(Sensors::SerializeTemps(WmiHelper::ReadPrivilegedTemps())) + "\"}";
    } else {
        res = "{\"ok\":false,\"error\":\"unknown op\"}";
    }
    DWORD written = 0;
    BOOL ok = WriteFile(pipe, res.data(), (DWORD)res.size(), &written, nullptr);
    if (ok) FlushFileBuffers(pipe);
    CloseHandle(pipe);
    return ok ? 0 : 5;
}

static std::wstring NewPipeName() {
    BYTE rnd[PIPE_RANDOM_CHARS / 2];
    if (BCryptGenRandom(nullptr, rnd, sizeof(rnd), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return L"";
    std::wstring name = PIPE_PREFIX;
    for (BYTE b : rnd) {
        name.push_back(L"0123456789abcdef"[b >> 4]);
        name.push_back(L"0123456789abcdef"[b & 15]);
    }
    return name;
}

// Waits for an overlapped operation; on timeout it is cancelled and fully completed first,
// because the OVERLAPPED and the buffer live on the caller's stack.
static bool FinishIo(HANDLE pipe, BOOL started, OVERLAPPED& ov, DWORD timeoutMs, DWORD& bytes) {
    if (!started) {
        DWORD err = GetLastError();
        if (err == ERROR_PIPE_CONNECTED) return true;
        if (err != ERROR_IO_PENDING) return false;
        if (WaitForSingleObject(ov.hEvent, timeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
            GetOverlappedResult(pipe, &ov, &bytes, TRUE);
            return false;
        }
    }
    return GetOverlappedResult(pipe, &ov, &bytes, FALSE) != FALSE;
}

static bool Exchange(HANDLE pipe, HANDLE event, const std::string& req, std::string& res) {
    DWORD n = 0;
    OVERLAPPED ov = {};
    ov.hEvent = event;
    if (!FinishIo(pipe, ConnectNamedPipe(pipe, &ov), ov, 15000, n)) return false;
    ov = {};
    ov.hEvent = event;
    if (!FinishIo(pipe, WriteFile(pipe, req.data(), (DWORD)req.size(), nullptr, &ov), ov, 5000, n)) return false;
    ov = {};
    ov.hEvent = event;
    res.assign(PIPE_BUFFER, '\0');
    if (!FinishIo(pipe, ReadFile(pipe, &res[0], (DWORD)res.size(), nullptr, &ov), ov, 20000, n)) return false;
    res.resize(n);
    return true;
}

static bool StartHelperTask(const std::wstring& pipeName) {
    TaskFolder folder;
    IRegisteredTask* task = folder.Get();
    if (!task) return false;
    Bstr arg(pipeName);
    VARIANT v = EmptyVariant();
    v.vt = VT_BSTR;
    v.bstrVal = arg.s;
    IRunningTask* running = nullptr;
    HRESULT hr = task->Run(v, &running);
    if (running) running->Release();
    task->Release();
    return SUCCEEDED(hr);
}

static bool InvokeHelper(const std::string& request, std::string& outJson, std::string& outErr, bool& needsAuth) {
    std::lock_guard<std::mutex> lock(g_helperMutex);
    needsAuth = false;
    if (!PrivilegeHelper::IsTaskRegistered()) {
        needsAuth = true;
        outErr = "Not authorized";
        return false;
    }
    const std::wstring name = NewPipeName();
    HANDLE pipe = name.empty() ? INVALID_HANDLE_VALUE : CreateNamedPipeW((L"\\\\.\\pipe\\" + name).c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_REJECT_REMOTE_CLIENTS, 1, PIPE_BUFFER, PIPE_BUFFER, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        outErr = "Cannot create helper pipe";
        return false;
    }
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool ok = false;
    if (!event) {
        outErr = "Cannot create helper pipe";
    } else if (!StartHelperTask(name)) {
        // The task can still be queried but no longer runs (e.g. antivirus quarantine
        // followed by a partial restore). Re-registering it is the only fix.
        LogError(L"Helper task is registered but cannot be started");
        needsAuth = true;
        outErr = "Cannot start helper task";
    } else if (!Exchange(pipe, event, request, outJson)) {
        outErr = "Helper timed out";
    } else {
        ok = true;
    }
    if (event) CloseHandle(event);
    CloseHandle(pipe);
    return ok;
}

static HelperResult FromReading(const ThresholdReading& r) {
    HelperResult hr;
    hr.ok = r.ok;
    hr.start = r.start;
    hr.stop = r.stop;
    hr.error = r.error;
    return hr;
}

static HelperResult InvokeForThresholds(const std::string& request) {
    HelperResult hr;
    std::string res;
    if (InvokeHelper(request, res, hr.error, hr.needsAuth)) {
        hr.ok = JsonGetBool(res, "ok", false);
        hr.start = JsonGetInt(res, "start", 0);
        hr.stop = JsonGetInt(res, "stop", 100);
        hr.error = JsonGetString(res, "error");
    }
    return hr;
}

HelperResult PrivilegeHelper::ReadThresholds() {
    if (!BackendRegistry::Active().RequiresElevation() || IsAdministrator())
        return FromReading(BackendRegistry::Active().ReadThreshold());
    return InvokeForThresholds("{\"op\":\"read\"}");
}

HelperResult PrivilegeHelper::SetThresholds(int start, int stop) {
    if (!BackendRegistry::Active().CanControl()) {
        HelperResult hr;
        hr.error = "Backend is read-only";
        return hr;
    }
    if (!BackendRegistry::Active().RequiresElevation() || IsAdministrator())
        return FromReading(BackendRegistry::Active().SetThreshold(start, stop));
    std::ostringstream req;
    req << "{\"op\":\"set\",\"start\":" << start << ",\"stop\":" << stop << "}";
    return InvokeForThresholds(req.str());
}

std::vector<TempReading> PrivilegeHelper::ReadPrivilegedTemps() {
    if (IsAdministrator()) return WmiHelper::ReadPrivilegedTemps();
    std::string res, err;
    bool needsAuth = false;
    if (!InvokeHelper("{\"op\":\"temps\"}", res, err, needsAuth)) return {};
    return Sensors::DeserializeTemps(JsonGetString(res, "temps"));
}

} // namespace lcg
