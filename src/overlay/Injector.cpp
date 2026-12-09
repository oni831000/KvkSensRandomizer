#include "Injector.h"
#include "OverlayShared.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <cstdio>
#include <cwchar>

unsigned long findProcessId(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    DWORD pid = 0;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, exeName) == 0) { pid = pe.th32ProcessID; break; }
    }
    CloseHandle(snap);
    return pid;
}

bool isModuleLoaded(unsigned long pid, const wchar_t* dllName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    for (BOOL ok = Module32FirstW(snap, &me); ok && !found; ok = Module32NextW(snap, &me))
        found = _wcsicmp(me.szModule, dllName) == 0;
    CloseHandle(snap);
    return found;
}

static std::string lastErrorText(const char* what) {
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s failed (error %lu)", what, GetLastError());
    return buf;
}

bool injectDll(unsigned long pid, const std::wstring& dllPath, std::string& error) {
    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        error = "overlay DLL not found next to the app";
        return false;
    }
    HANDLE process = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
                                     PROCESS_VM_WRITE | PROCESS_VM_READ,
                                 FALSE, pid);
    if (!process) {
        if (GetLastError() == ERROR_ACCESS_DENIED)
            // KovaaK's tourne en administrateur et pas nous : Windows refuse l'accès.
            error = "access denied: KovaaK's is running as administrator. Start KovaaK's normally, "
                    "or run KvkSensRandomizer as administrator too";
        else
            error = lastErrorText("OpenProcess");
        return false;
    }

    size_t bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        error = lastErrorText("VirtualAllocEx");
        CloseHandle(process);
        return false;
    }

    bool ok = false;
    if (!WriteProcessMemory(process, remote, dllPath.c_str(), bytes, nullptr)) {
        error = lastErrorText("WriteProcessMemory");
    } else {
        auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW")));
        HANDLE thread = CreateRemoteThread(process, nullptr, 0, loadLibrary, remote, 0, nullptr);
        if (!thread) {
            error = lastErrorText("CreateRemoteThread");
        } else {
            WaitForSingleObject(thread, 5000);
            DWORD exitCode = 0;  // HMODULE tronqué : 0 = LoadLibrary a échoué
            GetExitCodeThread(thread, &exitCode);
            CloseHandle(thread);
            ok = exitCode != 0 || isModuleLoaded(pid, OVERLAY_DLL_NAME);
            if (!ok) error = "LoadLibrary failed inside KovaaK's";
        }
    }
    VirtualFreeEx(process, remote, 0, MEM_RELEASE);
    CloseHandle(process);
    return ok;
}
