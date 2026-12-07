// HidDevice.cpp — implémentation Windows (SetupAPI + HID.dll).
//
// Fonctions clés (toutes documentées sur learn.microsoft.com) :
//   HidD_GetHidGuid            -> GUID de la classe d'interface HID
//   SetupDiGetClassDevs        -> énumère les interfaces présentes
//   SetupDiGetDeviceInterfaceDetail -> récupère le chemin de chaque interface
//   HidD_GetAttributes         -> VID / PID
//   HidD_GetPreparsedData + HidP_GetCaps -> Usage Page, Usage, tailles des rapports
//   ReadFile / WriteFile en mode OVERLAPPED -> lecture avec timeout

#include "HidDevice.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <setupapi.h>

extern "C" {
#include <hidsdi.h>
#include <hidpi.h>
}

#include <cstdio>

std::string toHex(const uint8_t* data, size_t len) {
    std::string s;
    char buf[4];
    for (size_t i = 0; i < len; ++i) {
        std::snprintf(buf, sizeof(buf), "%02X", data[i]);
        if (i) s += ' ';
        s += buf;
    }
    return s;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

// Remplit VID/PID/caps d'une collection. On l'ouvre avec un accès 0 :
// ça permet de lire les infos même sur les collections que Windows garde
// en exclusif (souris, clavier).
static bool queryInfo(HidDeviceInfo& info) {
    HANDLE h = CreateFileW(info.path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    HIDD_ATTRIBUTES attr{};
    attr.Size = sizeof(attr);
    if (HidD_GetAttributes(h, &attr)) {
        info.vendorId = attr.VendorID;
        info.productId = attr.ProductID;
    }

    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(h, &pp)) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
            info.usagePage = caps.UsagePage;
            info.usage = caps.Usage;
            info.inputReportLength = caps.InputReportByteLength;
            info.outputReportLength = caps.OutputReportByteLength;
            info.featureReportLength = caps.FeatureReportByteLength;
        }
        HidD_FreePreparsedData(pp);
    }

    wchar_t name[256] = {};
    if (HidD_GetProductString(h, name, sizeof(name))) info.product = name;

    CloseHandle(h);
    return true;
}

std::vector<HidDeviceInfo> enumerateHidDevices() {
    std::vector<HidDeviceInfo> result;

    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO set = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return result;

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);

    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(set, nullptr, &hidGuid, i, &ifData); ++i) {
        // 1er appel : taille nécessaire. 2e appel : on récupère le chemin.
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &ifData, nullptr, 0, &needed, nullptr);
        if (needed == 0) continue;

        std::vector<uint8_t> buffer(needed);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buffer.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(set, &ifData, detail, needed, nullptr, nullptr))
            continue;

        HidDeviceInfo info;
        info.path = detail->DevicePath;
        if (queryInfo(info)) result.push_back(std::move(info));
    }

    SetupDiDestroyDeviceInfoList(set);
    return result;
}

HidDevice::HidDevice(const HidDeviceInfo& info) : info_(info) {}

HidDevice::~HidDevice() {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
    if (readEvent_) CloseHandle(static_cast<HANDLE>(readEvent_));
    if (writeEvent_) CloseHandle(static_cast<HANDLE>(writeEvent_));
}

bool HidDevice::open() {
    if (handle_) return true;
    HANDLE h = CreateFileW(info_.path.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    handle_ = h;
    readEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    writeEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    return true;
}

bool HidDevice::isOpen() const { return handle_ != nullptr; }

bool HidDevice::write(const std::vector<uint8_t>& data) {
    if (!handle_) return false;

    // Windows exige un buffer qui fait exactement la taille du rapport de sortie.
    std::vector<uint8_t> buf(data);
    if (buf.size() < info_.outputReportLength) buf.resize(info_.outputReportLength, 0);

    OVERLAPPED ov{};
    ov.hEvent = static_cast<HANDLE>(writeEvent_);
    ResetEvent(ov.hEvent);

    DWORD written = 0;
    if (!WriteFile(static_cast<HANDLE>(handle_), buf.data(), (DWORD)buf.size(), nullptr, &ov)) {
        if (GetLastError() != ERROR_IO_PENDING) return false;
    }
    if (WaitForSingleObject(ov.hEvent, 1000) != WAIT_OBJECT_0) {
        CancelIo(static_cast<HANDLE>(handle_));
        return false;
    }
    return GetOverlappedResult(static_cast<HANDLE>(handle_), &ov, &written, FALSE) && written == buf.size();
}

int HidDevice::read(std::vector<uint8_t>& out, int timeoutMs) {
    if (!handle_) return -1;
    out.assign(info_.inputReportLength ? info_.inputReportLength : 64, 0);

    OVERLAPPED ov{};
    ov.hEvent = static_cast<HANDLE>(readEvent_);
    ResetEvent(ov.hEvent);

    HANDLE h = static_cast<HANDLE>(handle_);
    DWORD got = 0;
    if (!ReadFile(h, out.data(), (DWORD)out.size(), nullptr, &ov)) {
        if (GetLastError() != ERROR_IO_PENDING) return -1;
    }

    DWORD w = WaitForSingleObject(ov.hEvent, (DWORD)timeoutMs);
    if (w != WAIT_OBJECT_0) {
        // Timeout : on annule la lecture et on attend la fin de l'annulation.
        CancelIo(h);
        GetOverlappedResult(h, &ov, &got, TRUE);
        return 0;
    }
    if (!GetOverlappedResult(h, &ov, &got, FALSE)) return -1;
    out.resize(got);
    return (int)got;
}

bool HidDevice::setFeature(const std::vector<uint8_t>& data) {
    if (!handle_) return false;
    std::vector<uint8_t> buf(data);
    buf.resize(info_.featureReportLength ? info_.featureReportLength : data.size(), 0);
    // HidD_SetFeature : doc "HidD_SetFeature function (hidsdi.h)" sur Microsoft Learn
    return HidD_SetFeature(static_cast<HANDLE>(handle_), buf.data(), (ULONG)buf.size()) != FALSE;
}

bool HidDevice::getFeature(std::vector<uint8_t>& out) {
    if (!handle_) return false;
    uint8_t reportId = out.empty() ? 0 : out[0];
    out.assign(info_.featureReportLength ? info_.featureReportLength : 65, 0);
    out[0] = reportId;  // Windows veut le Report ID dans le 1er octet avant l'appel
    return HidD_GetFeature(static_cast<HANDLE>(handle_), out.data(), (ULONG)out.size()) != FALSE;
}

void HidDevice::flush() {
    std::vector<uint8_t> tmp;
    while (read(tmp, 5) > 0) {}
}
