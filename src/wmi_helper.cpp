#include "wmi_helper.h"
#include "backends.h"
#include "common.h"
#include <windows.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace lcg {

struct ComScope {
    bool uninit = false;
    ComScope() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) uninit = true;
        CoInitializeSecurity(nullptr, -1, nullptr, nullptr,
            RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
    }
    ~ComScope() {
        if (uninit) CoUninitialize();
    }
};

static bool ConnectWmi(const wchar_t* ns, IWbemServices** outSvc) {
    *outSvc = nullptr;
    IWbemLocator* loc = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, (void**)&loc);
    if (FAILED(hr) || !loc) return false;
    BSTR bNs = SysAllocString(ns);
    hr = loc->ConnectServer(bNs, nullptr, nullptr, nullptr, 0, nullptr, nullptr, outSvc);
    SysFreeString(bNs);
    loc->Release();
    if (FAILED(hr) || !*outSvc) return false;
    CoSetProxyBlanket(*outSvc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
        RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
    return true;
}

bool WmiHelper::ClassExists(const wchar_t* wmiNamespace, const wchar_t* className) {
    ComScope com;
    IWbemServices* svc = nullptr;
    if (!ConnectWmi(wmiNamespace, &svc)) return false;
    BSTR bCls = SysAllocString(className);
    IWbemClassObject* obj = nullptr;
    HRESULT hr = svc->GetObject(bCls, 0, nullptr, &obj, nullptr);
    SysFreeString(bCls);
    if (obj) obj->Release();
    svc->Release();
    if (SUCCEEDED(hr)) return true;
    if (hr == (HRESULT)WBEM_E_ACCESS_DENIED || hr == E_ACCESSDENIED) return true;
    return false;
}

static bool EndsWithI(const std::wstring& s, const wchar_t* suffix) {
    size_t slen = wcslen(suffix);
    if (s.size() < slen) return false;
    return _wcsicmp(s.c_str() + s.size() - slen, suffix) == 0;
}

bool WmiHelper::HonorTryQuery(uint64_t command, std::vector<uint8_t>& outBytes, std::string& outError, std::string* outInstance) {
    outBytes.clear();
    outError.clear();
    ComScope com;
    IWbemServices* svc = nullptr;
    if (!ConnectWmi(L"ROOT\\WMI", &svc)) {
        outError = "Cannot connect to ROOT\\WMI";
        return false;
    }

    BSTR bWql = SysAllocString(L"WQL");
    BSTR bQuery = SysAllocString(L"SELECT * FROM OemWMIMethod");
    IEnumWbemClassObject* enumerator = nullptr;
    HRESULT hr = svc->ExecQuery(bWql, bQuery, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
    SysFreeString(bWql);
    SysFreeString(bQuery);
    if (FAILED(hr) || !enumerator) {
        svc->Release();
        outError = (hr == (HRESULT)WBEM_E_ACCESS_DENIED || hr == E_ACCESSDENIED) ? "Access denied (admin required)" : "OemWMIMethod query failed";
        return false;
    }

    std::wstring chosenPath;
    std::wstring chosenName;
    std::wstring fallbackPath;
    std::wstring fallbackName;
    while (true) {
        IWbemClassObject* inst = nullptr;
        ULONG ret = 0;
        hr = enumerator->Next(WBEM_INFINITE, 1, &inst, &ret);
        if (FAILED(hr) || ret == 0 || !inst) break;
        VARIANT vName, vPath;
        VariantInit(&vName);
        VariantInit(&vPath);
        std::wstring name, path;
        if (SUCCEEDED(inst->Get(L"InstanceName", 0, &vName, nullptr, nullptr)) && vName.vt == VT_BSTR && vName.bstrVal)
            name = vName.bstrVal;
        if (SUCCEEDED(inst->Get(L"__RELPATH", 0, &vPath, nullptr, nullptr)) && vPath.vt == VT_BSTR && vPath.bstrVal)
            path = vPath.bstrVal;
        VariantClear(&vName);
        VariantClear(&vPath);
        inst->Release();

        if (fallbackPath.empty() && !path.empty()) {
            fallbackPath = path;
            fallbackName = name;
        }
        if (EndsWithI(name, L"HWMI_0")) {
            chosenPath = path;
            chosenName = name;
            break;
        }
        if (chosenPath.empty() && EndsWithI(name, L"HWMI_1")) {
            chosenPath = path;
            chosenName = name;
        }
    }
    enumerator->Release();

    if (chosenPath.empty()) {
        chosenPath = fallbackPath;
        chosenName = fallbackName;
    }
    if (chosenPath.empty()) {
        svc->Release();
        outError = "OemWMIMethod instance not found";
        return false;
    }
    if (outInstance) *outInstance = WideToUtf8(chosenName);

    BSTR bCls = SysAllocString(L"OemWMIMethod");
    IWbemClassObject* clsObj = nullptr;
    hr = svc->GetObject(bCls, 0, nullptr, &clsObj, nullptr);
    SysFreeString(bCls);
    if (FAILED(hr) || !clsObj) {
        svc->Release();
        outError = "GetObject OemWMIMethod failed";
        return false;
    }

    IWbemClassObject* inDef = nullptr;
    hr = clsObj->GetMethod(L"OemWMIfun", 0, &inDef, nullptr);
    clsObj->Release();
    if (FAILED(hr) || !inDef) {
        svc->Release();
        outError = "GetMethod OemWMIfun failed";
        return false;
    }

    IWbemClassObject* inInst = nullptr;
    hr = inDef->SpawnInstance(0, &inInst);
    inDef->Release();
    if (FAILED(hr) || !inInst) {
        svc->Release();
        outError = "SpawnInstance failed";
        return false;
    }

    SAFEARRAYBOUND bound = { 64, 0 };
    SAFEARRAY* sa = SafeArrayCreate(VT_UI1, 1, &bound);
    BYTE* raw = nullptr;
    if (sa && SUCCEEDED(SafeArrayAccessData(sa, (void**)&raw))) {
        memset(raw, 0, 64);
        memcpy(raw, &command, sizeof(command));
        SafeArrayUnaccessData(sa);
    }
    VARIANT vIn;
    VariantInit(&vIn);
    vIn.vt = VT_ARRAY | VT_UI1;
    vIn.parray = sa;
    inInst->Put(L"u8Input", 0, &vIn, 0);
    VariantClear(&vIn);

    BSTR bPath = SysAllocString(chosenPath.c_str());
    BSTR bMethod = SysAllocString(L"OemWMIfun");
    IWbemClassObject* outInst = nullptr;
    hr = svc->ExecMethod(bPath, bMethod, 0, nullptr, inInst, &outInst, nullptr);
    SysFreeString(bPath);
    SysFreeString(bMethod);
    inInst->Release();
    svc->Release();

    if (FAILED(hr) || !outInst) {
        outError = "ExecMethod OemWMIfun failed";
        return false;
    }

    VARIANT vOut;
    VariantInit(&vOut);
    bool ok = false;
    if (SUCCEEDED(outInst->Get(L"u8Output", 0, &vOut, nullptr, nullptr)) && (vOut.vt == (VT_ARRAY | VT_UI1)) && vOut.parray) {
        LONG lb = 0, ub = -1;
        if (SUCCEEDED(SafeArrayGetLBound(vOut.parray, 1, &lb)) && SUCCEEDED(SafeArrayGetUBound(vOut.parray, 1, &ub)) && ub >= lb) {
            LONG count = ub - lb + 1;
            BYTE* ptr = nullptr;
            if (SUCCEEDED(SafeArrayAccessData(vOut.parray, (void**)&ptr))) {
                outBytes.assign(ptr, ptr + count);
                SafeArrayUnaccessData(vOut.parray);
                ok = true;
            }
        }
    }
    VariantClear(&vOut);
    outInst->Release();
    if (!ok || outBytes.empty()) {
        outError = "Empty BIOS response";
        return false;
    }
    if (outBytes[0] != 0) {
        char buf[64];
        snprintf(buf, sizeof(buf), "BIOS rejected command, code %u", (unsigned)outBytes[0]);
        outError = buf;
        return false;
    }
    return true;
}

ThresholdReading WmiHelper::HonorReadThresholds() {
    ThresholdReading r;
    std::vector<uint8_t> out;
    if (!HonorTryQuery(0x00001103ULL, out, r.error, &r.instanceName)) {
        r.ok = false;
        return r;
    }
    if (out.size() < 3) {
        r.ok = false;
        r.error = "Short BIOS response";
        return r;
    }
    r.start = out[1];
    r.stop = out[2];
    r.ok = true;
    return r;
}

static bool IsHonorAllowed(int start, int stop) {
    return (start == 40 && stop == 70) || (start == 70 && stop == 90) ||
           (start == 95 && stop == 100) || (start == 0 && stop == 100) || (start == 0 && stop == 0);
}

ThresholdReading WmiHelper::HonorSetThresholds(int start, int stop) {
    ThresholdReading r;
    if (!IsHonorAllowed(start, stop)) {
        r.error = "Unsupported threshold pair";
        return r;
    }
    auto writePair = [&](int s, int e, std::string& err) -> bool {
        uint64_t cmd = 0x00001003ULL | ((uint64_t)(uint8_t)s << 16) | ((uint64_t)(uint8_t)e << 24);
        std::vector<uint8_t> out;
        return HonorTryQuery(cmd, out, err);
    };
    if (start == 0 && stop == 100) {
        if (!writePair(0, 0, r.error)) return r;
        Sleep(1000);
        if (!writePair(0, 100, r.error)) return r;
    } else {
        if (!writePair(start, stop, r.error)) return r;
    }
    ThresholdReading after = HonorReadThresholds();
    if (!after.ok) return after;
    if (start == 0 && stop == 100) {
        if (!(after.start == 0 && (after.stop == 100 || after.stop == 0))) {
            after.ok = false;
            after.error = "Readback mismatch";
        }
        return after;
    }
    if (after.start != start || after.stop != stop) {
        after.ok = false;
        after.error = "Readback mismatch";
    }
    return after;
}

static void ReadGenericWmiTemps(std::vector<TempReading>& list, bool wantCpu, bool wantBatt) {
    ComScope com;
    IWbemServices* svc = nullptr;
    if (!ConnectWmi(L"ROOT\\WMI", &svc)) return;
    BSTR bWql = SysAllocString(L"WQL");

    if (wantBatt) {
        BSTR bQ = SysAllocString(L"SELECT * FROM BatteryTemperature");
        IEnumWbemClassObject* en = nullptr;
        if (SUCCEEDED(svc->ExecQuery(bWql, bQ, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            IWbemClassObject* item = nullptr;
            ULONG ret = 0;
            if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &item, &ret)) && ret > 0 && item) {
                VARIANT v; VariantInit(&v);
                if (SUCCEEDED(item->Get(L"Temperature", 0, &v, nullptr, nullptr))) {
                    double raw = 0;
                    if (v.vt == VT_I4) raw = v.lVal;
                    else if (v.vt == VT_UI4) raw = v.ulVal;
                    else if (v.vt == VT_R8) raw = v.dblVal;
                    double c = raw > 2000 ? raw / 10.0 - 273.15 : (raw > 200 ? raw - 273.15 : raw);
                    if (Sensors::IsPlausibleTemp(c)) list.push_back({ "battery", c, "BatteryTemperature" });
                }
                VariantClear(&v);
                item->Release();
            }
            en->Release();
        }
        SysFreeString(bQ);
    }

    if (wantCpu) {
        BSTR bQ = SysAllocString(L"SELECT * FROM MSAcpi_ThermalZoneTemperature");
        IEnumWbemClassObject* en = nullptr;
        if (SUCCEEDED(svc->ExecQuery(bWql, bQ, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            IWbemClassObject* item = nullptr;
            ULONG ret = 0;
            while (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &item, &ret)) && ret > 0 && item) {
                VARIANT v; VariantInit(&v);
                bool added = false;
                if (SUCCEEDED(item->Get(L"CurrentTemperature", 0, &v, nullptr, nullptr))) {
                    double raw = 0;
                    if (v.vt == VT_I4) raw = v.lVal;
                    else if (v.vt == VT_UI4) raw = v.ulVal;
                    double c = raw / 10.0 - 273.15;
                    if (Sensors::IsPlausibleTemp(c)) {
                        list.push_back({ "cpu", c, "MSAcpi_ThermalZoneTemperature" });
                        added = true;
                    }
                }
                VariantClear(&v);
                item->Release();
                if (added) break;
            }
            en->Release();
        }
        SysFreeString(bQ);
    }

    SysFreeString(bWql);
    svc->Release();
}

std::vector<TempReading> WmiHelper::ReadPrivilegedTemps() {
    std::vector<TempReading> list;
    const int zones[2] = { 0x00, 0x0E };
    const char* ids[2] = { "cpu", "battery" };
    // The command below is specific to these brands; never send it to other firmware.
    const HardwareIdentity& hw = BackendRegistry::Identity();
    const bool honor = hw.ManufacturerContains(L"HONOR") || hw.ManufacturerContains(L"HUAWEI");
    for (int i = 0; honor && i < 2; ++i) {
        uint64_t cmd = 0x00000202ULL | ((uint64_t)zones[i] << 16);
        std::vector<uint8_t> out;
        std::string err;
        if (HonorTryQuery(cmd, out, err) && out.size() >= 3) {
            double c = (double)out[2];
            if (Sensors::IsPlausibleTemp(c)) {
                list.push_back({ ids[i], c, "OemWMIfun" });
            }
        }
    }
    bool hasCpu = false, hasBatt = false;
    for (const auto& t : list) {
        if (t.id == "cpu") hasCpu = true;
        if (t.id == "battery") hasBatt = true;
    }
    if (!hasCpu || !hasBatt) {
        ReadGenericWmiTemps(list, !hasCpu, !hasBatt);
    }
    return list;
}

static std::wstring FirstInstancePath(IWbemServices* svc, const wchar_t* className) {
    std::wstring path;
    BSTR bWql = SysAllocString(L"WQL");
    BSTR bQ = SysAllocString((std::wstring(L"SELECT * FROM ") + className).c_str());
    IEnumWbemClassObject* en = nullptr;
    if (SUCCEEDED(svc->ExecQuery(bWql, bQ, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
        IWbemClassObject* item = nullptr;
        ULONG ret = 0;
        if (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &item, &ret)) && ret > 0 && item) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(item->Get(L"__RELPATH", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) path = v.bstrVal;
            VariantClear(&v);
            item->Release();
        }
        en->Release();
    }
    SysFreeString(bWql);
    SysFreeString(bQ);
    return path;
}

struct WmiArg {
    const wchar_t* name;
    bool isString;
    LONG number;
    std::wstring text;
};

// Calls a method on an instance. True if WMI ran it; the caller must still check the firmware's
// own status in *out (which may be null and must be released).
static bool CallMethod(IWbemServices* svc, const wchar_t* className, const std::wstring& path, const wchar_t* method,
                       const std::vector<WmiArg>& args, IWbemClassObject** out) {
    *out = nullptr;
    BSTR bCls = SysAllocString(className), bPath = SysAllocString(path.c_str()), bM = SysAllocString(method);
    IWbemClassObject *cls = nullptr, *inDef = nullptr, *in = nullptr;
    bool ok = SUCCEEDED(svc->GetObject(bCls, 0, nullptr, &cls, nullptr)) && cls &&
              SUCCEEDED(cls->GetMethod(method, 0, &inDef, nullptr)) && inDef &&
              SUCCEEDED(inDef->SpawnInstance(0, &in)) && in;
    for (size_t i = 0; ok && i < args.size(); ++i) {
        VARIANT v; VariantInit(&v);
        if (args[i].isString) { v.vt = VT_BSTR; v.bstrVal = SysAllocString(args[i].text.c_str()); }
        else { v.vt = VT_I4; v.lVal = args[i].number; }
        ok = SUCCEEDED(in->Put(args[i].name, 0, &v, 0));
        VariantClear(&v);
    }
    ok = ok && SUCCEEDED(svc->ExecMethod(bPath, bM, 0, nullptr, in, out, nullptr));
    if (in) in->Release();
    if (inDef) inDef->Release();
    if (cls) cls->Release();
    SysFreeString(bCls);
    SysFreeString(bPath);
    SysFreeString(bM);
    return ok;
}

static bool GetUInt(IWbemClassObject* obj, const wchar_t* name, ULONG& out) {
    VARIANT v; VariantInit(&v);
    bool ok = obj && SUCCEEDED(obj->Get(name, 0, &v, nullptr, nullptr)) && (v.vt == VT_I4 || v.vt == VT_UI4);
    if (ok) out = v.ulVal;
    VariantClear(&v);
    return ok;
}

static const LONG ASUS_CHARGE_LIMIT = 0x00120057;
static const wchar_t* const ASUS_CLASS = L"AsusAtkWmi_WMNB";

static bool IsAsusLimit(int v) { return v == 60 || v == 80 || v == 100; }

ThresholdReading WmiHelper::AsusReadThreshold() {
    ThresholdReading r;
    ComScope com;
    IWbemServices* svc = nullptr;
    if (!ConnectWmi(L"ROOT\\WMI", &svc)) { r.error = "WMI connect failed"; return r; }
    std::wstring path = FirstInstancePath(svc, ASUS_CLASS);
    if (path.empty()) { svc->Release(); r.error = "AsusAtkWmi_WMNB not found"; return r; }
    IWbemClassObject* out = nullptr;
    ULONG raw = 0;
    if (CallMethod(svc, ASUS_CLASS, path, L"DSTS", { { L"Device_ID", false, ASUS_CHARGE_LIMIT, L"" } }, &out) &&
        GetUInt(out, L"device_status", raw) && IsAsusLimit((int)(raw & 0xFF))) {
        r.ok = true;
        r.start = 0;
        r.stop = (int)(raw & 0xFF);
    } else {
        r.error = "ASUS charge limit not readable";
    }
    if (out) out->Release();
    svc->Release();
    return r;
}

ThresholdReading WmiHelper::AsusSetThreshold(int stop) {
    ThresholdReading r;
    if (!IsAsusLimit(stop)) { r.error = "ASUS supports 60, 80, 100"; return r; }
    bool accepted = false;
    {
        ComScope com;
        IWbemServices* svc = nullptr;
        if (!ConnectWmi(L"ROOT\\WMI", &svc)) { r.error = "WMI connect failed"; return r; }
        std::wstring path = FirstInstancePath(svc, ASUS_CLASS);
        if (path.empty()) { svc->Release(); r.error = "AsusAtkWmi_WMNB not found"; return r; }
        IWbemClassObject* out = nullptr;
        ULONG status = 0;
        bool called = CallMethod(svc, ASUS_CLASS, path, L"DEVS",
            { { L"Device_ID", false, ASUS_CHARGE_LIMIT, L"" }, { L"Control_status", false, stop, L"" } }, &out);
        accepted = called && GetUInt(out, L"result", status) && status == 1;
        if (out) out->Release();
        svc->Release();
        if (!called) { r.error = "ASUS DEVS failed"; return r; }
    }
    // Many models cannot report the limit, so a readable value decides and otherwise the
    // firmware's own status does.
    ThresholdReading after = AsusReadThreshold();
    if (after.ok ? after.stop != stop : !accepted) {
        r.error = after.ok ? "Readback mismatch" : "ASUS firmware did not confirm the limit";
        return r;
    }
    r.ok = true;
    r.start = 0;
    r.stop = stop;
    return r;
}

ThresholdReading WmiHelper::ThinkPadReadThreshold() {
    ThresholdReading r;
    r.error = "ThinkPad BIOS charge threshold not readable";
    ComScope com;
    IWbemServices* svc = nullptr;
    if (!ConnectWmi(L"ROOT\\WMI", &svc)) return r;
    BSTR bWql = SysAllocString(L"WQL"), bQ = SysAllocString(L"SELECT CurrentSetting FROM Lenovo_BiosSetting");
    IEnumWbemClassObject* en = nullptr;
    int startVal = -1, stopVal = -1;
    if (SUCCEEDED(svc->ExecQuery(bWql, bQ, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
        IWbemClassObject* item = nullptr; ULONG ret = 0;
        while (SUCCEEDED(en->Next(WBEM_INFINITE, 1, &item, &ret)) && ret > 0 && item) {
            VARIANT v; VariantInit(&v);
            if (SUCCEEDED(item->Get(L"CurrentSetting", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) {
                std::wstring s = v.bstrVal;
                size_t comma = s.find(L',');
                if (comma != std::wstring::npos) {
                    std::wstring k = s.substr(0, comma);
                    int val = _wtoi(s.c_str() + comma + 1);
                    if (_wcsicmp(k.c_str(), L"ChargeStartControl") == 0) startVal = val;
                    if (_wcsicmp(k.c_str(), L"ChargeStopControl") == 0) stopVal = val;
                }
            }
            VariantClear(&v);
            item->Release();
        }
        en->Release();
    }
    SysFreeString(bWql); SysFreeString(bQ);
    svc->Release();
    if (stopVal > 0) {
        r.ok = true;
        r.start = (startVal >= 0) ? startVal : 0;
        r.stop = stopVal;
        r.error.clear();
    }
    return r;
}

// Lenovo BIOS methods report their result as text; anything but "Success" is a failure.
static bool LenovoCall(IWbemServices* svc, const wchar_t* className, const wchar_t* method,
                       const std::wstring& parameter, std::string& error) {
    std::string status = "call failed";
    std::wstring path = FirstInstancePath(svc, className);
    IWbemClassObject* out = nullptr;
    if (!path.empty() && CallMethod(svc, className, path, method, { { L"parameter", true, 0, parameter } }, &out) && out) {
        VARIANT v; VariantInit(&v);
        if (SUCCEEDED(out->Get(L"return", 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) status = WideToUtf8(v.bstrVal);
        VariantClear(&v);
    }
    if (out) out->Release();
    if (status == "Success") return true;
    error = WideToUtf8(method) + ": " + status;
    return false;
}

ThresholdReading WmiHelper::ThinkPadSetThreshold(int start, int stop) {
    ThresholdReading r;
    ThresholdReading before = ThinkPadReadThreshold();
    if (!before.ok) return before;
    {
        ComScope com;
        IWbemServices* svc = nullptr;
        if (!ConnectWmi(L"ROOT\\WMI", &svc)) { r.error = "WMI connect failed"; return r; }
        const std::wstring setStart = L"ChargeStartControl," + std::to_wstring(start);
        const std::wstring setStop = L"ChargeStopControl," + std::to_wstring(stop);
        // Keep start below stop at every step.
        const bool stopFirst = stop > before.stop;
        auto set = [&](const std::wstring& kv) {
            return LenovoCall(svc, L"Lenovo_SetBiosSetting", L"SetBiosSetting", kv, r.error);
        };
        bool ok = set(stopFirst ? setStop : setStart) && set(stopFirst ? setStart : setStop) &&
                  LenovoCall(svc, L"Lenovo_SaveBiosSettings", L"SaveBiosSettings", L"", r.error);
        svc->Release();
        if (!ok) return r;
    }
    ThresholdReading after = ThinkPadReadThreshold();
    if (after.ok && (after.start != start || after.stop != stop)) {
        after.ok = false;
        after.error = "Readback mismatch";
    }
    return after;
}

} // namespace lcg
