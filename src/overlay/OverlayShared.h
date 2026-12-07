// OverlayShared.h — données partagées entre KvkSensRandomizer.exe et la DLL injectée dans KovaaK's.
//
// Communication par mémoire partagée nommée (CreateFileMapping / OpenFileMapping) :
//   - l'appli crée la zone et la met à jour chaque seconde ;
//   - la DLL l'ouvre en lecture seule et l'affiche à chaque image.
// Si `heartbeat` n'avance plus (appli fermée), l'overlay se masque tout seul.
//
// Doc : https://learn.microsoft.com/windows/win32/memory/creating-named-shared-memory
#pragma once

#include <cstdint>

constexpr wchar_t OVERLAY_SHARED_NAME[] = L"Local\\KvkSensRandomizer_overlay_v1";
constexpr wchar_t OVERLAY_STATUS_NAME[] = L"Local\\KvkSensRandomizer_overlay_status_v1";  // DLL -> appli
constexpr wchar_t OVERLAY_DLL_NAME[] = L"KvkSensRandomizer_overlay.dll";
constexpr wchar_t KOVAAKS_GAME_EXE[] = L"FPSAimTrainer-Win64-Shipping.exe";  // processus qui affiche le jeu
constexpr uint32_t OVERLAY_MAGIC = 0x4D445049;  // "MDPI"
constexpr uint32_t OVERLAY_VERSION = 1;

enum OverlayCorner : uint32_t { CornerTopLeft = 0, CornerTopRight, CornerBottomLeft, CornerBottomRight };
enum OverlaySession : uint32_t { SessionStopped = 0, SessionWaiting, SessionRunning };

#pragma pack(push, 8)
struct OverlayData {
    uint32_t magic;
    uint32_t version;
    uint64_t heartbeat;      // GetTickCount64() de la dernière mise à jour

    // Affichage
    uint32_t visible;        // interrupteur général (case ou Ctrl+Shift+O)
    uint32_t showCountdown;  // temps avant le prochain changement
    uint32_t showCm360;      // sensi actuelle en cm/360
    uint32_t showDpi;        // DPI actuel de la souris
    uint32_t showBase;       // sensi de base
    uint32_t corner;         // OverlayCorner
    float scale;             // taille du texte (1 = normal)

    // Session
    uint32_t session;        // OverlaySession
    int32_t secondsLeft;
    int32_t dpi;
    float cm360;
    float baseCm;
    int32_t baseDpi;
};

// Écrit par la DLL : permet à l'appli de savoir si le hook fonctionne vraiment.
struct OverlayStatus {
    uint32_t magic;
    uint32_t hooksInstalled;   // Present / ResizeBuffers détournés
    uint32_t imguiReady;       // ImGui initialisé sur la swap chain du jeu
    uint32_t d3d12Loaded;      // d3d12.dll présente dans le jeu (mode DX12 ?)
    uint64_t presentCount;     // images vues via Present
    uint64_t present1Count;    // images vues via Present1
    uint64_t drawnCount;       // images sur lesquelles l'overlay a été dessiné
    char error[96];            // dernière erreur d'initialisation
};
#pragma pack(pop)
