#include "RawInputMeter.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <thread>

namespace {

std::atomic<bool> g_recording{false};
std::map<HANDLE, long long> g_countsX;  // une somme par souris (hDevice)
std::map<HANDLE, long long> g_countsY;

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INPUT) {
        RAWINPUT raw{};
        UINT size = sizeof(raw);
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lp), RID_INPUT, &raw, &size,
                            sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
            raw.header.dwType == RIM_TYPEMOUSE &&
            !(raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {  // on ignore tablettes/bureau à distance
            if (g_recording) {
                g_countsX[raw.header.hDevice] += raw.data.mouse.lLastX;
                g_countsY[raw.header.hDevice] += raw.data.mouse.lLastY;
            }
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

double measureDpiInteractive(double distanceCm) {
    // 1) Fenêtre invisible "message-only" pour recevoir WM_INPUT
    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MouseDpiRawInput";
    RegisterClassW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                                nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        std::printf("Could not create the Raw Input window.\n");
        return 0;
    }

    // 2) Abonnement aux souris (Usage Page 0x01 Generic Desktop, Usage 0x02 Mouse).
    //    RIDEV_INPUTSINK : on reçoit les entrées même si la fenêtre n'a pas le focus.
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = hwnd;
    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        std::printf("RegisterRawInputDevices failed (%lu).\n", GetLastError());
        DestroyWindow(hwnd);
        return 0;
    }

    std::printf("Place the mouse against a ruler.\n");
    std::printf("Press Enter, move the mouse %.1f cm to the right, then press Enter again.\n",
                distanceCm);

    // 3) Un thread attend les appuis sur Entrée pendant que le thread principal
    //    pompe les messages Windows (obligatoire pour recevoir WM_INPUT).
    std::atomic<int> enterCount{0};
    std::thread keyboard([&] {
        std::string line;
        while (enterCount < 2 && std::getline(std::cin, line)) {
            ++enterCount;
            if (enterCount == 1) {
                g_countsX.clear();
                g_countsY.clear();
                g_recording = true;
                std::printf("Measuring... (Enter to stop)\n");
            } else {
                g_recording = false;
            }
        }
        enterCount = 2;
    });

    MSG msg;
    while (enterCount < 2) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    keyboard.join();
    DestroyWindow(hwnd);

    // 4) On garde la souris qui a le plus bougé (s'il y en a plusieurs de branchées).
    long long best = 0, bestY = 0;
    for (const auto& [dev, x] : g_countsX) {
        if (std::llabs(x) > std::llabs(best)) {
            best = x;
            bestY = g_countsY[dev];
        }
    }
    if (best == 0) {
        std::printf("No movement detected.\n");
        return 0;
    }

    double inches = distanceCm / 2.54;
    double dpi = std::llabs(best) / inches;
    std::printf("Counts X: %lld (Y: %lld, should be close to 0)\n", best, bestY);
    std::printf("Measured DPI: %.0f\n", dpi);
    return dpi;
}
