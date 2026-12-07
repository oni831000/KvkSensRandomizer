// OverlayDll.cpp — KvkSensRandomizer_overlay.dll, injectée dans KovaaK's par KvkSensRandomizer.exe.
//
// Principe (même méthode que les overlays de jeu classiques) :
//   1. on crée un device D3D11 + swap chain "factices" pour lire l'adresse de
//      IDXGISwapChain::Present (entrée 8 de la vtable) et ResizeBuffers (entrée 13) ;
//   2. MinHook détourne ces deux fonctions : à chaque image affichée par le jeu,
//      notre hkPresent dessine une petite fenêtre ImGui par-dessus, puis appelle
//      le vrai Present ;
//   3. les valeurs à afficher viennent de la mémoire partagée remplie par l'appli.
//
// L'overlay ne prend aucune entrée (souris/clavier) : il ne gêne pas le jeu.
// KovaaK's (Unreal Engine) tourne en D3D11 par défaut. En DX12, l'overlay ne s'affiche pas.
//
// Références : MinHook (https://github.com/TsudaKageyu/minhook),
//              Dear ImGui, exemple example_win32_directx11.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include <MinHook.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#include "OverlayShared.h"

#include <cstdio>

namespace {

using PresentFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(WINAPI*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersFn = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

PresentFn g_originalPresent = nullptr;
Present1Fn g_originalPresent1 = nullptr;
ResizeBuffersFn g_originalResize = nullptr;

IDXGISwapChain* g_swapChain = nullptr;   // swap chain du jeu sur laquelle on dessine
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
bool g_imguiReady = false;

// Mémoire partagée (ouverte en lecture seule, réessaie toutes les secondes)
HANDLE g_mapping = nullptr;
const volatile OverlayData* g_shared = nullptr;
ULONGLONG g_lastOpenTry = 0;

// Statut écrit pour l'appli (diagnostic)
OverlayStatus* g_status = nullptr;

void openStatus() {
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(OverlayStatus),
                                  OVERLAY_STATUS_NAME);
    if (!m) return;  // le handle reste ouvert volontairement : la zone vit tant que le jeu tourne
    g_status = static_cast<OverlayStatus*>(MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, sizeof(OverlayStatus)));
    if (g_status) {
        ZeroMemory(g_status, sizeof(OverlayStatus));
        g_status->magic = OVERLAY_MAGIC;
    }
}

void setError(const char* text) {
    if (g_status) snprintf(g_status->error, sizeof(g_status->error), "%s", text);
}

bool readShared(OverlayData& out) {
    if (!g_shared) {
        ULONGLONG now = GetTickCount64();
        if (now - g_lastOpenTry < 1000) return false;
        g_lastOpenTry = now;
        g_mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, OVERLAY_SHARED_NAME);
        if (!g_mapping) return false;
        g_shared = static_cast<const OverlayData*>(MapViewOfFile(g_mapping, FILE_MAP_READ, 0, 0, sizeof(OverlayData)));
        if (!g_shared) { CloseHandle(g_mapping); g_mapping = nullptr; return false; }
    }
    // Copie locale : l'appli peut écrire pendant qu'on lit (au pire une image incohérente).
    out = *const_cast<const OverlayData*>(g_shared);
    if (out.magic != OVERLAY_MAGIC || out.version != OVERLAY_VERSION) return false;
    // Appli fermée ou figée depuis plus de 3 s : on n'affiche plus rien.
    return GetTickCount64() - out.heartbeat < 3000;
}

void createRenderTarget(IDXGISwapChain* sc) {
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, IID_PPV_ARGS(&backBuffer)))) {
        g_device->CreateRenderTargetView(backBuffer, nullptr, &g_rtv);
        backBuffer->Release();
    }
}

void releaseRenderTarget() {
    if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; }
}

bool initImGui(IDXGISwapChain* sc) {
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&g_device)))) return false;
    g_device->GetImmediateContext(&g_context);
    DXGI_SWAP_CHAIN_DESC desc{};
    sc->GetDesc(&desc);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // pas de fichier imgui.ini dans le dossier du jeu
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoMouseCursorChange;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 6.0f;
    style.WindowBorderSize = 0.0f;
    style.WindowPadding = ImVec2(10, 8);

    ImGui_ImplWin32_Init(desc.OutputWindow);
    ImGui_ImplDX11_Init(g_device, g_context);
    g_swapChain = sc;
    g_imguiReady = true;
    return true;
}

void drawOverlay(const OverlayData& d) {
    ImGuiIO& io = ImGui::GetIO();
    io.FontGlobalScale = d.scale > 0.3f ? d.scale : 1.0f;

    const float margin = 16.0f;
    bool right = d.corner == CornerTopRight || d.corner == CornerBottomRight;
    bool bottom = d.corner == CornerBottomLeft || d.corner == CornerBottomRight;
    ImVec2 pos(right ? io.DisplaySize.x - margin : margin, bottom ? io.DisplaySize.y - margin : margin);
    ImVec2 pivot(right ? 1.0f : 0.0f, bottom ? 1.0f : 0.0f);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    ImGui::SetNextWindowBgAlpha(0.55f);

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    ImGui::Begin("##KvkSensRandomizer", nullptr, flags);

    const ImVec4 dim(0.65f, 0.65f, 0.7f, 1.0f);
    const ImVec4 accent(0.45f, 0.85f, 1.0f, 1.0f);
    auto row = [&](const char* label, const char* value) {
        ImGui::TextColored(dim, "%s", label);
        ImGui::SameLine(105.0f * io.FontGlobalScale);
        ImGui::TextColored(accent, "%s", value);
    };
    char buf[64];

    {
        if (d.showCountdown) {
            int s = d.secondsLeft < 0 ? 0 : d.secondsLeft;
            snprintf(buf, sizeof(buf), "%02d:%02d", s / 60, s % 60);
            row("Next change", buf);
        }
        if (d.showCm360 && d.cm360 > 0) {
            snprintf(buf, sizeof(buf), "%.2f", d.cm360);
            row("cm/360", buf);
        }
        if (d.showDpi && d.dpi > 0) {
            snprintf(buf, sizeof(buf), "%d", d.dpi);
            row("DPI", buf);
        }
        if (d.showBase) {
            snprintf(buf, sizeof(buf), "%.2f @ %d", d.baseCm, d.baseDpi);
            row("Base", buf);
        }
    }
    ImGui::End();
}

// Dessine l'overlay sur l'image en cours (commun à Present et Present1).
void renderOverlay(IDXGISwapChain* sc) {
    if (!g_imguiReady) {
        if (!initImGui(sc)) { setError("ImGui init failed on the game swap chain"); return; }
        if (g_status) g_status->imguiReady = 1;
    }
    OverlayData data{};
    // Rien à dessiner (masqué, pas de session, appli fermée) : on ne touche à rien.
    if (sc != g_swapChain || !readShared(data) || !data.visible || data.session != SessionRunning) return;
    if (!g_rtv) createRenderTarget(sc);
    if (!g_rtv) return;
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    drawOverlay(data);
    ImGui::Render();
    g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (g_status) ++g_status->drawnCount;
}

// Dans DXGI, Present peut appeler Present1 en interne : ce drapeau évite de dessiner deux fois.
thread_local bool t_inPresent = false;

HRESULT WINAPI hkPresent(IDXGISwapChain* sc, UINT syncInterval, UINT flags) {
    if (g_status) ++g_status->presentCount;
    renderOverlay(sc);
    t_inPresent = true;
    HRESULT hr = g_originalPresent(sc, syncInterval, flags);
    t_inPresent = false;
    return hr;
}

// Certains moteurs affichent avec Present1 (IDXGISwapChain1) au lieu de Present.
HRESULT WINAPI hkPresent1(IDXGISwapChain1* sc, UINT syncInterval, UINT flags, const DXGI_PRESENT_PARAMETERS* params) {
    if (t_inPresent) return g_originalPresent1(sc, syncInterval, flags, params);
    if (g_status) ++g_status->present1Count;
    renderOverlay(sc);
    return g_originalPresent1(sc, syncInterval, flags, params);
}

// Le jeu change de résolution : la vue sur le back buffer doit être recréée.
HRESULT WINAPI hkResizeBuffers(IDXGISwapChain* sc, UINT count, UINT w, UINT h, DXGI_FORMAT fmt, UINT flags) {
    if (sc == g_swapChain) releaseRenderTarget();
    return g_originalResize(sc, count, w, h, fmt, flags);
}

// Récupère les adresses de Present / ResizeBuffers via un device factice.
bool findSwapChainFunctions(void*& present, void*& present1, void*& resize) {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"KvkSensRandomizer_dummy";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr,
                              wc.hInstance, nullptr);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    HRESULT hr = E_FAIL;
    const D3D_DRIVER_TYPE types[] = {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP};
    for (D3D_DRIVER_TYPE type : types) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev,
                                           nullptr, &ctx);
        if (SUCCEEDED(hr)) break;
    }
    bool ok = SUCCEEDED(hr);
    if (ok) {
        void** vtable = *reinterpret_cast<void***>(sc);
        present = vtable[8];   // IDXGISwapChain::Present
        resize = vtable[13];   // IDXGISwapChain::ResizeBuffers
        IDXGISwapChain1* sc1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(IID_PPV_ARGS(&sc1)))) {
            present1 = (*reinterpret_cast<void***>(sc1))[22];  // IDXGISwapChain1::Present1
            sc1->Release();
        }
        sc->Release();
        dev->Release();
        ctx->Release();
    }
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return ok;
}

DWORD WINAPI initThread(LPVOID) {
    openStatus();
    if (g_status) g_status->d3d12Loaded = GetModuleHandleW(L"d3d12.dll") != nullptr;

    void* present = nullptr;
    void* present1 = nullptr;
    void* resize = nullptr;
    if (!findSwapChainFunctions(present, present1, resize)) { setError("could not create a D3D11 test device"); return 1; }
    if (MH_Initialize() != MH_OK) { setError("MH_Initialize failed"); return 2; }
    if (MH_CreateHook(present, reinterpret_cast<void*>(&hkPresent), reinterpret_cast<void**>(&g_originalPresent)) != MH_OK) {
        setError("hook on Present failed");
        return 3;
    }
    if (present1 && present1 != present)
        MH_CreateHook(present1, reinterpret_cast<void*>(&hkPresent1), reinterpret_cast<void**>(&g_originalPresent1));
    if (MH_CreateHook(resize, reinterpret_cast<void*>(&hkResizeBuffers), reinterpret_cast<void**>(&g_originalResize)) != MH_OK) {
        setError("hook on ResizeBuffers failed");
        return 4;
    }
    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) { setError("MH_EnableHook failed"); return 5; }
    if (g_status) g_status->hooksInstalled = 1;
    return 0;
}

}  // namespace

// La DLL reste chargée jusqu'à la fermeture du jeu : la décharger pendant que
// Present est détourné ferait planter KovaaK's. Pour masquer l'overlay, l'appli
// passe simplement `visible` à 0.
BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        HANDLE t = CreateThread(nullptr, 0, initThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t);
    }
    return TRUE;
}
