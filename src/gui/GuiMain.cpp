// GuiMain.cpp — KvkSensRandomizer : interface graphique Win32 (aucune dépendance externe).
//
// But principal : faire varier aléatoirement la sensibilité KovaaK's (cm/360)
// toutes les N minutes, en ne changeant QUE le DPI de la souris.
//   - la sensi en jeu reste fixe ; le DPI saisi dans KovaaK's ne doit plus bouger ;
//   - cm/360 est inversement proportionnel au DPI :
//       DPI = DPI de base × cm/360 de base ÷ cm/360 voulu
//
// Organisation :
//   - les échanges avec la souris tournent dans un thread "worker" (runAsync)
//     pour ne pas figer la fenêtre (la détection Logitech peut prendre 1-3 s) ;
//   - le worker écrit dans le journal via logMsg() -> g_logSink -> PostMessage(WM_APP_LOG) ;
//   - quand le travail est fini, WM_APP_DONE exécute la suite sur le thread de la fenêtre ;
//   - un timer Windows (SetTimer, 1 s) gère le compte à rebours des changements ;
//   - option "Sync base with KovaaK's" : la sensi de base est lue dans le fichier
//     PrimaryUserSettings.json de KovaaK's (trouvé via Steam, ou choisi avec Browse).
//     Le fichier est surveillé chaque seconde : une sensi changée en jeu est reprise ici ;
//   - overlay dans KovaaK's : l'appli publie l'état de la session dans une mémoire
//     partagée (OverlayShared.h) et injecte KvkSensRandomizer_overlay.dll dans le jeu, qui
//     l'affiche par-dessus l'image (MinHook + ImGui). Ctrl+Shift+O l'affiche/le masque ;
//   - option "Only while KovaaK's is running" : à chaque seconde on regarde si le
//     processus KovaaK's existe (CreateToolhelp32Snapshot). S'il est fermé, la souris
//     revient au DPI de base et la session attend son prochain lancement.
//
// Doc Win32 : https://learn.microsoft.com/windows/win32/controls/window-controls

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <commdlg.h>
#include <shlobj.h>

#include "../core/BackendRegistry.h"
#include "../core/Verbose.h"
#include "../hid/HidDevice.h"
#include "../kovaaks/KovaaksConfig.h"
#include "../overlay/Injector.h"
#include "../overlay/OverlayShared.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

// --- Identifiants des contrôles -------------------------------------------
enum : int {
    ID_COMBO = 100, ID_REFRESH, ID_DESC,
    ID_GET, ID_STATE, ID_DPI_EDIT, ID_DPI_SET, ID_RANGES,
    ID_KV_SYNC, ID_KV_BROWSE, ID_KV_INFO,
    ID_GAME, ID_GAME_SENS, ID_GAME_FOV, ID_BASE_CM, ID_BASE_DPI,
    ID_MODE_VARIATION, ID_VARIATION,
    ID_MODE_PERCENT, ID_PERCENT, ID_MIN_CHANGE,
    ID_INTERVAL, ID_START, ID_CHANGE_NOW,
    ID_ONLY_KOVAAKS, ID_SESSION_STATE, ID_CM_RESULT,
    ID_OV_SHOW, ID_OV_CORNER, ID_OV_SIZE, ID_OV_COUNTDOWN, ID_OV_CM, ID_OV_DPI, ID_OV_BASE, ID_OV_STATUS,
    ID_MODE_ONBOARD, ID_MODE_HOST, ID_MODE_STATE,
    ID_VERBOSE, ID_DUMP, ID_CLEAR, ID_LOG,
};

constexpr UINT WM_APP_LOG = WM_APP + 1;   // lParam = std::string*
constexpr UINT WM_APP_DONE = WM_APP + 2;  // lParam = std::function<void()>*
constexpr UINT WM_APP_KV_CHANGED = WM_APP + 3;  // le fichier de réglages KovaaK's a été modifié
constexpr UINT_PTR TIMER_SESSION = 1;
constexpr UINT_PTR TIMER_KOVAAKS = 2;      // 1 s : overlay + recherche de KovaaK's si introuvable
constexpr UINT_PTR TIMER_KV_DEBOUNCE = 3;  // relecture du fichier peu après une modification
constexpr int HOTKEY_OVERLAY = 1;      // Ctrl+Shift+O : afficher / masquer l'overlay
constexpr int HOTKEY_SESSION = 2;      // Ctrl+Shift+F9 : démarrer / arrêter le timer
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

HWND g_hwnd = nullptr;
HFONT g_font = nullptr, g_mono = nullptr;
double g_scale = 1.0;
std::atomic<bool> g_busy{false};
std::vector<std::unique_ptr<IMouseBackend>> g_mice;

// Session de variation automatique
struct Session {
    bool running = false;
    bool waiting = true;  // en attente de KovaaK's (ou pas encore démarrée)
    double baseCm = 40;   // cm/360 configuré dans KovaaK's
    int baseDpi = 1600;   // DPI configuré dans KovaaK's (= DPI de départ de la souris)
    // Variation autour de la base : ± variationCm (en cm/360) ou ± percent (%).
    // La plage [minCm, maxCm] est recalculée à chaque changement de base.
    bool usePercent = false;
    double variationCm = 5;
    double minChangeCm = 1;  // écart minimal entre deux sensis successives
    double percent = 10;
    double minCm = 35, maxCm = 45;
    int intervalSec = 600;
    int secondsLeft = 0;
    double currentCm = 0;
    int currentDpi = 0;   // 0 = inconnu
} g_session;

// Fichier de réglages KovaaK's suivi par "Sync base with KovaaK's"
struct KovaaksWatch {
    std::wstring path;
    FILETIME lastWrite{};
    ULONGLONG lastSearch = 0;   // dernière recherche automatique (GetTickCount64)
    std::string lastError;
    int retries = 0;            // relectures après une erreur de lecture
} g_kv;

// Échelles de sensibilité (liste "Game") et helpers
std::vector<SensScale> g_scales;
const SensScale* selectedScale() {
    if (!g_hwnd) return nullptr;
    int i = (int)SendMessageW(GetDlgItem(g_hwnd, ID_GAME), CB_GETCURSEL, 0, 0);
    return i >= 0 && i < (int)g_scales.size() ? &g_scales[i] : nullptr;
}
bool selectedScaleUsesFov() {
    const SensScale* sc = selectedScale();
    return sc && scaleUsesFov(*sc);
}

// Noms d'exe de KovaaK's : le lanceur Steam "FPSAimTrainer.exe" démarre
// "FPSAimTrainer-Win64-Shipping.exe". On cherche donc ce préfixe.
constexpr const wchar_t* KOVAAKS_EXE_PREFIX = L"FPSAimTrainer";

// --- Petits utilitaires ------------------------------------------------------
int S(int v) { return static_cast<int>(v * g_scale + 0.5); }

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

HWND item(int id) { return GetDlgItem(g_hwnd, id); }
void setText(int id, const std::string& s) { SetWindowTextW(item(id), widen(s).c_str()); }
std::string getText(int id) {
    wchar_t buf[256] = {};
    GetWindowTextW(item(id), buf, 256);
    return narrow(buf);
}
double getNumber(int id, double fallback) {
    std::string t = getText(id);
    for (auto& c : t) if (c == ',') c = '.';  // accepte "45,5"
    char* end = nullptr;
    double v = std::strtod(t.c_str(), &end);
    return (end && end != t.c_str() && v > 0) ? v : fallback;
}
bool isChecked(int id) { return SendMessageW(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }

std::string fmt(const char* f, ...) {
    char buf[512];
    va_list a;
    va_start(a, f);
    std::vsnprintf(buf, sizeof(buf), f, a);
    va_end(a);
    return buf;
}

std::string timestamp() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
    localtime_s(&tmv, &t);
    return fmt("[%02d:%02d:%02d] ", tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
}

// --- Réglages persistants : %APPDATA%\KvkSensRandomizer\settings.ini ---------
// Les réglages de l'ancienne version (%APPDATA%\mousedpi\mousedpi.ini) sont repris
// automatiquement tant que la nouvelle version ne les a pas encore enregistrés.
std::wstring appDataDir() {
    wchar_t* appdata = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appdata))) path = appdata;
    CoTaskMemFree(appdata);
    return path;
}
std::wstring iniPath() {
    std::wstring dir = appDataDir() + L"\\KvkSensRandomizer";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\settings.ini";
}
std::wstring loadSetting(const wchar_t* key, const wchar_t* def = L"") {
    wchar_t buf[1024] = {};
    const wchar_t* missing = L"\x01";
    GetPrivateProfileStringW(L"KvkSensRandomizer", key, missing, buf, 1024, iniPath().c_str());
    if (wcscmp(buf, missing) != 0) return buf;
    std::wstring oldIni = appDataDir() + L"\\mousedpi\\mousedpi.ini";
    GetPrivateProfileStringW(L"mousedpi", key, def, buf, 1024, oldIni.c_str());
    return buf;
}
void saveSetting(const wchar_t* key, const std::wstring& value) {
    WritePrivateProfileStringW(L"KvkSensRandomizer", key, value.c_str(), iniPath().c_str());
}

// --- Processus KovaaK's ------------------------------------------------------------
// Une seule capture de la liste des processus toutes les 2 secondes au plus,
// partagée par la session ("Only while KovaaK's is running") et l'overlay.
// Doc : "Taking a Snapshot and Viewing Processes" (CreateToolhelp32Snapshot).
struct ProcessScan {
    ULONGLONG at = 0;
    bool kovaaks = false;      // un processus FPSAimTrainer* existe
    unsigned long gamePid = 0; // PID du processus qui affiche le jeu
} g_proc;

void refreshProcessScan() {
    ULONGLONG now = GetTickCount64();
    if (g_proc.at && now - g_proc.at < 1900) return;
    g_proc = ProcessScan{};
    g_proc.at = now;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    size_t n = wcslen(KOVAAKS_EXE_PREFIX);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsnicmp(pe.szExeFile, KOVAAKS_EXE_PREFIX, n) != 0) continue;
        g_proc.kovaaks = true;
        if (_wcsicmp(pe.szExeFile, KOVAAKS_GAME_EXE) == 0) g_proc.gamePid = pe.th32ProcessID;
    }
    CloseHandle(snap);
}

bool isKovaaksRunning() { refreshProcessScan(); return g_proc.kovaaks; }
unsigned long kovaaksGamePid() { refreshProcessScan(); return g_proc.gamePid; }

void appendLog(const std::string& text) {
    std::wstring w;
    for (wchar_t c : widen(text)) {  // l'EDIT Win32 veut des \r\n
        if (c == L'\n') w += L'\r';
        w += c;
    }
    HWND log = item(ID_LOG);
    int len = GetWindowTextLengthW(log);
    SendMessageW(log, EM_SETSEL, len, len);
    SendMessageW(log, EM_REPLACESEL, FALSE, (LPARAM)w.c_str());
}

// Utilisable depuis n'importe quel thread
void postLog(const std::string& s) {
    PostMessageW(g_hwnd, WM_APP_LOG, 0, (LPARAM) new std::string(s));
}

IMouseBackend* selectedMouse() {
    int i = (int)SendMessageW(item(ID_COMBO), CB_GETCURSEL, 0, 0);
    if (i < 0 || i >= (int)g_mice.size()) return nullptr;
    return g_mice[i].get();
}

// Active / désactive les contrôles selon l'état (occupé, session en cours).
void updateControls() {
    bool busy = g_busy, run = g_session.running;
    const int always[] = {ID_REFRESH, ID_GET, ID_DPI_SET, ID_MODE_ONBOARD, ID_MODE_HOST, ID_DUMP, ID_CHANGE_NOW};
    for (int id : always) EnableWindow(item(id), !busy);
    // Pendant une session, on fige la souris et les réglages de base.
    const int config[] = {ID_COMBO, ID_MODE_VARIATION, ID_VARIATION, ID_MODE_PERCENT, ID_PERCENT, ID_MIN_CHANGE,
                          ID_INTERVAL};
    for (int id : config) EnableWindow(item(id), !busy && !run);
    // Base synchronisée avec KovaaK's : champs remplis automatiquement, donc en lecture seule.
    bool synced = SendMessageW(item(ID_KV_SYNC), BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool editable = !busy && !run && !synced;
    EnableWindow(item(ID_GAME), editable);
    EnableWindow(item(ID_GAME_SENS), editable);
    EnableWindow(item(ID_BASE_DPI), editable);
    EnableWindow(item(ID_GAME_FOV), editable && selectedScaleUsesFov());
    // Un seul bouton qui bascule entre Start et Stop
    EnableWindow(item(ID_START), !busy);
    SetWindowTextW(item(ID_START), run ? L"Stop  (Ctrl+Shift+F9)" : L"Start  (Ctrl+Shift+F9)");
}

// Lance `work` dans un thread, puis `done` sur le thread de la fenêtre.
bool runAsync(std::function<void()> work, std::function<void()> done = {}) {
    if (g_busy.exchange(true)) return false;
    updateControls();
    SetCursor(LoadCursor(nullptr, IDC_WAIT));
    g_verbose = isChecked(ID_VERBOSE);
    std::thread([work, done] {
        try {
            work();
        } catch (const std::exception& e) {
            postLog(std::string("Error: ") + e.what() + "\n");
        }
        PostMessageW(g_hwnd, WM_APP_DONE, 0, (LPARAM) new std::function<void()>(done));
    }).detach();
    return true;
}

// Exécute une action qui a besoin de la souris sélectionnée.
bool withMouse(std::function<void(IMouseBackend&)> work, std::function<void()> done = {}) {
    IMouseBackend* m = selectedMouse();
    if (!m) {
        appendLog("No mouse selected: click \"Search\".\n");
        return false;
    }
    return runAsync([m, work] { work(*m); }, done);
}

// --- Souris : détection, lecture, réglage ------------------------------------
void onGet();

// Nouvelle souris sélectionnée : on affiche sa description et on lit son état.
void refreshDescription() {
    IMouseBackend* m = selectedMouse();
    setText(ID_DESC, m ? m->description() : "");
    setText(ID_STATE, "—");
    setText(ID_RANGES, "");
    setText(ID_MODE_STATE, "");
    if (m) onGet();
}

void onRefresh() {
    auto found = std::make_shared<std::vector<std::unique_ptr<IMouseBackend>>>();
    appendLog("Searching for mice...\n");
    runAsync([found] { *found = detectAllMice(); },
             [found] {
                 g_mice = std::move(*found);
                 HWND combo = item(ID_COMBO);
                 SendMessageW(combo, CB_RESETCONTENT, 0, 0);
                 for (size_t i = 0; i < g_mice.size(); ++i) {
                     std::string label = fmt("[%zu] %s %s", i, g_mice[i]->brand().c_str(), g_mice[i]->name().c_str());
                     SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)widen(label).c_str());
                     appendLog(label + "\n    " + g_mice[i]->description() + "\n");
                 }
                 if (g_mice.empty())
                     appendLog("No compatible mouse. Close the vendor software, move the mouse, "
                               "then retry (or use \"Dump HID\" to see the collections).\n");
                 else
                     SendMessageW(combo, CB_SETCURSEL, 0, 0);
                 refreshDescription();
             });
}

void onGet() {
    struct R { DpiState dpi; std::vector<DpiRange> ranges; std::optional<int> battery; std::optional<bool> onboard; };
    auto r = std::make_shared<R>();
    withMouse([r](IMouseBackend& m) {
        logMsg("Reading %s %s...\n", m.brand().c_str(), m.name().c_str());
        r->dpi = m.getDpi();
        r->ranges = m.supportedDpi();
        r->battery = m.batteryPercent();
        r->onboard = m.isOnboardMode();
    }, [r] {
        if (r->dpi.x == 0) return;  // erreur déjà journalisée
        std::string s = r->dpi.y ? fmt("DPI: X %d / Y %d", r->dpi.x, *r->dpi.y) : fmt("DPI: %d", r->dpi.x);
        if (r->battery) s += fmt("   ·   Battery: %d %%", *r->battery);
        if (r->onboard) s += std::string("   ·   ") + (*r->onboard ? "onboard profiles" : "host mode");
        setText(ID_STATE, s);
        setText(ID_RANGES, "Supported DPI: " + formatRanges(r->ranges));
        if (r->onboard) setText(ID_MODE_STATE, *r->onboard ? "Onboard profiles" : "Host mode (controlled by the PC)");
        else setText(ID_MODE_STATE, "Not supported by this mouse");
        appendLog(s + "\n" + "Supported DPI: " + formatRanges(r->ranges) + "\n");
        SetWindowTextW(item(ID_DPI_EDIT), std::to_wstring(r->dpi.x).c_str());
    });
}

// Règle `wantedDpi` (arrondi à une valeur acceptée par la souris) et relit.
// `then` reçoit le DPI réellement appliqué (0 en cas d'échec).
bool applyDpi(double wantedDpi, std::function<void(int)> then = {}) {
    auto applied = std::make_shared<int>(0);
    return withMouse([wantedDpi, applied](IMouseBackend& m) {
        int dpi = nearestSupportedDpi(m.supportedDpi(), wantedDpi);
        m.setDpi(dpi, std::nullopt);
        *applied = m.getDpi().x;
    }, [applied, then] {
        if (*applied) {
            setText(ID_STATE, fmt("DPI: %d", *applied));
            SetWindowTextW(item(ID_DPI_EDIT), std::to_wstring(*applied).c_str());
        }
        if (then) then(*applied);
    });
}

void onSetDpi() {
    double dpi = getNumber(ID_DPI_EDIT, 0);
    if (dpi <= 0) { appendLog("Invalid DPI.\n"); return; }
    applyDpi(dpi, [](int applied) {
        if (applied) appendLog(timestamp() + fmt("DPI set to %d\n", applied));
    });
}

void onMode(bool onboard) {
    auto state = std::make_shared<std::optional<bool>>();
    withMouse([onboard, state](IMouseBackend& m) {
        if (!m.isOnboardMode()) { logMsg("This mouse has no onboard profiles.\n"); return; }
        m.setOnboardMode(onboard);
        *state = m.isOnboardMode();
        if (*state) logMsg("Mode: %s\n", **state ? "onboard profiles" : "host");
    }, [state] {
        if (*state) setText(ID_MODE_STATE, **state ? "Onboard profiles" : "Host mode (controlled by the PC)");
    });
}

void onDump() {
    runAsync([] {
        for (const auto& d : enumerateHidDevices())
            logMsg("VID %04X PID %04X  UsagePage %04X Usage %04X  in %u out %u feat %u  %s\n", d.vendorId,
                   d.productId, d.usagePage, d.usage, d.inputReportLength, d.outputReportLength,
                   d.featureReportLength, narrow(d.product).c_str());
    });
}

// --- Overlay dans KovaaK's --------------------------------------------------------
struct OverlayState {
    HANDLE mapping = nullptr;
    OverlayData* data = nullptr;   // mémoire partagée lue par la DLL
    unsigned long pid = 0;         // processus KovaaK's vu en dernier
    ULONGLONG firstSeen = 0;       // moment où il a été détecté
    unsigned long injectedPid = 0; // processus dans lequel la DLL est chargée
    unsigned long failedPid = 0;   // évite de réessayer en boucle après un échec
    const OverlayStatus* status = nullptr;  // retour de la DLL (diagnostic)
    uint64_t lastPresent = 0;      // pour vérifier que le jeu affiche encore des images
} g_ov;

const float OVERLAY_SCALES[] = {1.0f, 1.3f, 1.7f};  // Small / Normal / Large

void openOverlayShared() {
    g_ov.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(OverlayData),
                                      OVERLAY_SHARED_NAME);
    if (g_ov.mapping)
        g_ov.data = static_cast<OverlayData*>(MapViewOfFile(g_ov.mapping, FILE_MAP_WRITE, 0, 0, sizeof(OverlayData)));
}

int comboIndex(int id) { return (int)SendMessageW(item(id), CB_GETCURSEL, 0, 0); }

// Publie l'état actuel pour la DLL (appelé chaque seconde et à chaque changement).
void writeOverlayData() {
    if (!g_ov.data) return;
    const Session& s = g_session;
    OverlayData d{};
    d.magic = OVERLAY_MAGIC;
    d.version = OVERLAY_VERSION;
    d.heartbeat = GetTickCount64();
    d.visible = isChecked(ID_OV_SHOW);
    d.showCountdown = isChecked(ID_OV_COUNTDOWN);
    d.showCm360 = isChecked(ID_OV_CM);
    d.showDpi = isChecked(ID_OV_DPI);
    d.showBase = isChecked(ID_OV_BASE);
    int corner = comboIndex(ID_OV_CORNER), size = comboIndex(ID_OV_SIZE);
    d.corner = corner < 0 ? CornerTopRight : (uint32_t)corner;
    d.scale = OVERLAY_SCALES[size < 0 || size > 2 ? 1 : size];
    d.session = !s.running ? SessionStopped : s.waiting ? SessionWaiting : SessionRunning;
    d.secondsLeft = s.secondsLeft;
    d.dpi = s.currentDpi;
    d.cm360 = (float)s.currentCm;
    d.baseCm = (float)s.baseCm;
    d.baseDpi = s.baseDpi;
    *g_ov.data = d;
}

std::wstring overlayDllPath() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring path = exe;
    size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos ? L"" : path.substr(0, slash + 1)) + OVERLAY_DLL_NAME;
}

// Lit le statut publié par la DLL et le résume dans la ligne d'état.
std::string overlayStatusText() {
    if (!g_ov.status) {
        HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, OVERLAY_STATUS_NAME);
        if (m) g_ov.status = static_cast<const OverlayStatus*>(MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(OverlayStatus)));
        if (!g_ov.status) return "Overlay loaded (no status yet)";
    }
    const OverlayStatus& st = *g_ov.status;
    if (st.error[0]) return std::string("Overlay error: ") + st.error;
    if (!st.hooksInstalled) return "Overlay starting...";
    uint64_t frames = st.presentCount + st.present1Count;
    bool gameDrawing = frames != g_ov.lastPresent;
    g_ov.lastPresent = frames;
    if (frames == 0) return st.d3d12Loaded ? "No D3D11 frames: KovaaK's runs in DX12?" : "Overlay hooked, waiting for frames";
    if (!gameDrawing) return "Overlay hooked (game not drawing)";
    if (!g_session.running || g_session.waiting) return "Overlay ready: shows during a session";
    return fmt("Overlay active (%llu frames drawn)", (unsigned long long)st.drawnCount);
}

// Chaque seconde : publie les données et injecte la DLL dans KovaaK's si besoin.
void overlayTick() {
    writeOverlayData();
    if (!isChecked(ID_OV_SHOW)) { setText(ID_OV_STATUS, "Overlay hidden"); return; }

    unsigned long pid = kovaaksGamePid();
    if (!pid) {
        g_ov.pid = 0;
        setText(ID_OV_STATUS, "Waiting for KovaaK's");
        return;
    }
    if (pid == g_ov.injectedPid) { setText(ID_OV_STATUS, overlayStatusText()); return; }
    if (pid != g_ov.pid) { g_ov.pid = pid; g_ov.firstSeen = GetTickCount64(); }

    // On laisse au jeu quelques secondes pour démarrer avant d'injecter.
    if (GetTickCount64() - g_ov.firstSeen < 5000) { setText(ID_OV_STATUS, "KovaaK's found, starting overlay..."); return; }
    if (isModuleLoaded(pid, OVERLAY_DLL_NAME)) {  // déjà injectée (appli relancée)
        g_ov.injectedPid = pid;
        setText(ID_OV_STATUS, overlayStatusText());
        return;
    }
    if (pid == g_ov.failedPid) return;

    std::string error;
    if (injectDll(pid, overlayDllPath(), error)) {
        g_ov.injectedPid = pid;
        setText(ID_OV_STATUS, "Overlay loaded");
        appendLog(timestamp() + "Overlay loaded into KovaaK's (it shows while a session is running)\n");
    } else {
        g_ov.failedPid = pid;
        setText(ID_OV_STATUS, "Overlay failed (see log)");
        appendLog("Overlay injection failed: " + error + "\n");
    }
}

void saveOverlaySettings() {
    saveSetting(L"OverlayShow", isChecked(ID_OV_SHOW) ? L"1" : L"0");
    saveSetting(L"OverlayCountdown", isChecked(ID_OV_COUNTDOWN) ? L"1" : L"0");
    saveSetting(L"OverlayCm360", isChecked(ID_OV_CM) ? L"1" : L"0");
    saveSetting(L"OverlayDpi", isChecked(ID_OV_DPI) ? L"1" : L"0");
    saveSetting(L"OverlayBase", isChecked(ID_OV_BASE) ? L"1" : L"0");
    saveSetting(L"OverlayCorner", std::to_wstring(comboIndex(ID_OV_CORNER)));
    saveSetting(L"OverlaySize", std::to_wstring(comboIndex(ID_OV_SIZE)));
}

void onOverlayOption() {
    saveOverlaySettings();
    overlayTick();
}

void toggleOverlayVisible() {
    bool show = !isChecked(ID_OV_SHOW);
    SendMessageW(item(ID_OV_SHOW), BM_SETCHECK, show ? BST_CHECKED : BST_UNCHECKED, 0);
    appendLog(timestamp() + (show ? "Overlay shown (Ctrl+Shift+O)\n" : "Overlay hidden (Ctrl+Shift+O)\n"));
    onOverlayOption();
}

// --- Session de variation de sensibilité --------------------------------------
std::string formatCountdown(int sec) { return fmt("%02d:%02d", sec / 60, sec % 60); }

void updateSessionState() {
    const Session& s = g_session;
    std::string text;
    if (s.running && s.waiting) {
        text = fmt("Waiting for KovaaK's   ·   mouse at base: %.1f cm/360 (%d DPI)", s.baseCm, s.baseDpi);
    } else if (s.running) {
        text = fmt("Running: %.2f-%.2f cm/360, every %s", s.minCm, s.maxCm, formatCountdown(s.intervalSec).c_str());
        if (s.currentDpi) text += fmt("   ·   Now %.2f cm/360 (%d DPI)", s.currentCm, s.currentDpi);
        text += "   ·   Next in " + formatCountdown(s.secondsLeft < 0 ? 0 : s.secondsLeft);
    } else {
        text = "Stopped";
    }
    setText(ID_SESSION_STATE, text);
    writeOverlayData();
}

// Plage de tirage autour de la base : base ± variation (cm/360) ou base ± pourcentage.
void computeRange(Session& s) {
    double delta = s.usePercent ? s.baseCm * s.percent / 100 : s.variationCm;
    s.minCm = s.baseCm - delta;
    s.maxCm = s.baseCm + delta;
    if (s.minCm < 1) s.minCm = 1;  // garde-fou : jamais moins de 1 cm/360
}

// Lit les réglages de la fenêtre dans `s`. Retourne false (et journalise) si invalide.
bool readSessionSettings(Session& s) {
    s.baseCm = getNumber(ID_BASE_CM, 0);
    s.baseDpi = (int)getNumber(ID_BASE_DPI, 0);
    if (s.baseCm <= 0 || s.baseDpi <= 0) { appendLog("Invalid base sensitivity.\n"); return false; }

    s.usePercent = isChecked(ID_MODE_PERCENT);
    if (s.usePercent) {
        s.percent = getNumber(ID_PERCENT, 0);
        if (s.percent <= 0 || s.percent >= 90) { appendLog("Percentage must be between 0 and 90.\n"); return false; }
    } else {
        s.variationCm = getNumber(ID_VARIATION, 0);
        if (s.variationCm <= 0 || s.variationCm >= s.baseCm) {
            appendLog("Variation must be greater than 0 and smaller than the base cm/360.\n");
            return false;
        }
    }
    computeRange(s);
    s.minChangeCm = getNumber(ID_MIN_CHANGE, 0);  // 0 = pas de contrainte
    if (s.minChangeCm > (s.maxCm - s.minCm) / 2)
        appendLog(fmt("Note: a min. change of %.1f cm/360 is large for a %.1f-%.1f range: picks will often "
                      "jump between the two ends.\n", s.minChangeCm, s.minCm, s.maxCm));
    double minutes = getNumber(ID_INTERVAL, 0);
    if (minutes <= 0) { appendLog("Invalid interval.\n"); return false; }
    s.intervalSec = (int)std::lround(minutes * 60);
    if (s.intervalSec < 10) s.intervalSec = 10;
    return true;
}

// Tire un cm/360 au hasard dans la plage (au dixième) et règle le DPI correspondant.
void changeSensitivity() {
    Session cfg = g_session;
    if (!g_session.running && !readSessionSettings(cfg)) return;

    // Tirage au dixième de cm, assez loin de la sensi précédente pour que le
    // changement se sente (au premier tirage, "précédente" = la base).
    static std::mt19937 rng{std::random_device{}()};
    std::uniform_real_distribution<double> dist(cfg.minCm, cfg.maxCm);
    double previous = g_session.currentCm > 0 ? g_session.currentCm : cfg.baseCm;
    auto pick = [&] { return std::round(dist(rng) * 10) / 10; };
    double target = pick();
    for (int i = 0; i < 200 && std::fabs(target - previous) < cfg.minChangeCm; ++i) target = pick();
    if (std::fabs(target - previous) < cfg.minChangeCm) {
        // Plage trop étroite pour l'écart demandé : on prend la borne la plus éloignée.
        target = (cfg.maxCm - previous) >= (previous - cfg.minCm) ? cfg.maxCm : cfg.minCm;
        target = std::round(target * 10) / 10;
    }
    double exact = dpiForCm360(cfg.baseCm, cfg.baseDpi, target);

    applyDpi(exact, [cfg, target, exact](int dpi) {
        if (!dpi) return;
        double actual = cm360ForDpi(cfg.baseCm, cfg.baseDpi, dpi);
        std::string line = fmt("Target %.1f cm/360 -> %d DPI (exact %.1f) = %.2f cm/360 actual", target, dpi,
                               exact, actual);
        setText(ID_CM_RESULT, line);
        appendLog(timestamp() + line + "\n");
        if (g_session.running) {
            g_session.currentCm = actual;
            g_session.currentDpi = dpi;
            updateSessionState();
        }
    });
}

// Remet la souris au DPI de base (sensi de base dans KovaaK's).
bool restoreBaseDpi(const char* reason, std::function<void()> after = {}) {
    int base = g_session.baseDpi;
    double baseCm = g_session.baseCm;
    std::string why = reason;
    return applyDpi(base, [base, baseCm, why, after](int dpi) {
        if (dpi) {
            g_session.currentDpi = dpi;
            g_session.currentCm = baseCm;
            appendLog(timestamp() + fmt("%s: mouse back to %d DPI (%.1f cm/360)\n", why.c_str(), dpi, baseCm));
        } else {
            appendLog(fmt("Could not restore %d DPI: set it manually.\n", base));
        }
        updateSessionState();
        if (after) after();
    });
}

// Appelé chaque seconde pendant une session (et au démarrage).
void sessionTick() {
    Session& s = g_session;
    if (!s.running) return;
    bool gated = isChecked(ID_ONLY_KOVAAKS);
    bool active = !gated || isKovaaksRunning();

    if (!active) {
        if (!s.waiting) {
            s.waiting = true;
            appendLog(timestamp() + "KovaaK's is not running: waiting for it.\n");
        }
        // Tant qu'on attend, la souris doit être au DPI de base (réessaie si occupé).
        if (s.currentDpi != s.baseDpi && !g_busy) restoreBaseDpi("KovaaK's closed");
        updateSessionState();
        return;
    }

    if (s.waiting) {
        if (g_busy) return;  // on réessaiera à la prochaine seconde
        s.waiting = false;
        if (gated) appendLog(timestamp() + "KovaaK's detected: randomizer active.\n");
        s.secondsLeft = s.intervalSec;
        changeSensitivity();  // premier changement tout de suite
        updateSessionState();
        return;
    }

    if (s.secondsLeft > 0) --s.secondsLeft;
    if (s.secondsLeft <= 0 && !g_busy) {
        s.secondsLeft = s.intervalSec;
        changeSensitivity();
    }
    updateSessionState();
}

void onStart() {
    Session s;
    if (!readSessionSettings(s)) return;
    if (!selectedMouse()) { appendLog("No mouse selected: click \"Search\".\n"); return; }
    s.running = true;
    s.waiting = true;
    s.secondsLeft = s.intervalSec;
    g_session = s;
    appendLog(timestamp() + fmt("Session started: base %.2f cm/360 at %d DPI, range %.2f-%.2f cm/360, every %s%s\n",
                                s.baseCm, s.baseDpi, s.minCm, s.maxCm, formatCountdown(s.intervalSec).c_str(),
                                isChecked(ID_ONLY_KOVAAKS) ? ", only while KovaaK's is running" : ""));
    SetTimer(g_hwnd, TIMER_SESSION, 1000, nullptr);
    updateControls();
    sessionTick();
}

// Arrête la session et remet la souris au DPI de base.
void onStop(std::function<void()> afterRestore = {}) {
    KillTimer(g_hwnd, TIMER_SESSION);
    bool wasRunning = g_session.running;
    g_session.running = false;
    updateControls();
    updateSessionState();
    if (!wasRunning || g_session.currentDpi == g_session.baseDpi) {
        if (wasRunning) appendLog(timestamp() + "Session stopped.\n");
        if (afterRestore) afterRestore();
        return;
    }
    if (!restoreBaseDpi("Session stopped", afterRestore) && afterRestore) afterRestore();
}

void onTimer() { sessionTick(); }

// Bouton Start/Stop ou raccourci Ctrl+Shift+F9.
void toggleSession(bool fromHotkey) {
    if (g_busy) {  // une commande est en cours vers la souris : on ne coupe pas au milieu
        if (fromHotkey) appendLog("Busy talking to the mouse: press Ctrl+Shift+F9 again in a second.\n");
        return;
    }
    if (fromHotkey) appendLog(timestamp() + (g_session.running ? "Ctrl+Shift+F9: stop\n" : "Ctrl+Shift+F9: start\n"));
    if (g_session.running) onStop();
    else onStart();
}

void onChangeNow() {
    if (g_session.running && g_session.waiting) {
        appendLog("Waiting for KovaaK's: no change while it is closed.\n");
        return;
    }
    if (g_session.running) g_session.secondsLeft = g_session.intervalSec;  // repart pour un intervalle complet
    changeSensitivity();
}

// --- Synchronisation de la base avec KovaaK's -----------------------------------
bool syncEnabled() { return isChecked(ID_KV_SYNC); }

// --- Base calculée depuis un jeu (synchro désactivée) ----------------------------
// L'utilisateur choisit son jeu dans la liste des échelles de KovaaK's, saisit sa
// sensi, ses DPI (et son FOV si la formule en dépend) : on calcule la base en cm/360
// avec la même formule que KovaaK's.
bool g_fillingBase = false;  // évite de recalculer pendant qu'on remplit les champs

void selectScaleByName(const std::string& name) {
    for (size_t i = 0; i < g_scales.size(); ++i)
        if (g_scales[i].name == name) { SendMessageW(item(ID_GAME), CB_SETCURSEL, i, 0); return; }
    // Échelle inconnue de la liste (ajoutée récemment dans KovaaK's ?) : on l'ajoute.
    g_scales.push_back({name, ""});
    SendMessageW(item(ID_GAME), CB_ADDSTRING, 0, (LPARAM)widen(name).c_str());
    SendMessageW(item(ID_GAME), CB_SETCURSEL, g_scales.size() - 1, 0);
}

// Recharge la liste des jeux (échelles) depuis KovaaK's, ou la liste intégrée.
void loadScaleList() {
    std::wstring path = g_kv.path.empty() ? findKovaaksSettingsFile() : g_kv.path;
    bool fromKovaaks = false;
    std::string current = selectedScale() ? selectedScale()->name : narrow(loadSetting(L"Game", L"cm/360"));
    g_scales = loadSensScales(path, fromKovaaks);
    HWND combo = item(ID_GAME);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const auto& sc : g_scales) SendMessageW(combo, CB_ADDSTRING, 0, (LPARAM)widen(sc.name).c_str());
    g_fillingBase = true;
    selectScaleByName(current);
    g_fillingBase = false;
    if (fromKovaaks) appendLog(fmt("%zu sensitivity scales loaded from KovaaK's\n", g_scales.size()));
    else appendLog("KovaaK's scale list not found: using a built-in list of games\n");
}

// Synchro désactivée : calcule la base cm/360 depuis le jeu, la sensi et les DPI saisis.
void recomputeBaseFromGame() {
    if (g_fillingBase || syncEnabled()) return;
    const SensScale* sc = selectedScale();
    double sens = getNumber(ID_GAME_SENS, 0);
    double dpi = getNumber(ID_BASE_DPI, 0);
    double fov = getNumber(ID_GAME_FOV, 103);
    double cm = sc ? scaleToCm360(*sc, sens, dpi, fov) : std::nan("");
    if (std::isnan(cm) || cm <= 0) {
        SetWindowTextW(item(ID_BASE_CM), L"");
        setText(ID_KV_INFO, "Enter your in-game sensitivity and DPI to compute the base");
    } else {
        SetWindowTextW(item(ID_BASE_CM), widen(fmt("%.2f", cm)).c_str());
        setText(ID_KV_INFO, fmt("%s: %s at %d DPI  ->  %.2f cm/360", sc->name.c_str(), getText(ID_GAME_SENS).c_str(),
                                (int)dpi, cm));
    }
    // Mémorise la saisie pour le prochain lancement
    if (sc) saveSetting(L"Game", widen(sc->name));
    saveSetting(L"GameSens", widen(getText(ID_GAME_SENS)));
    saveSetting(L"GameDpi", widen(getText(ID_BASE_DPI)));
    saveSetting(L"GameFov", widen(getText(ID_GAME_FOV)));
}

// La base a changé dans KovaaK's : on met à jour les champs et la session en cours.
void onBaseChanged(double cm, int dpi) {
    SetWindowTextW(item(ID_BASE_CM), widen(fmt("%.2f", cm)).c_str());
    SetWindowTextW(item(ID_BASE_DPI), std::to_wstring(dpi).c_str());
    Session& s = g_session;
    if (!s.running) return;
    if (std::fabs(s.baseCm - cm) < 0.005 && s.baseDpi == dpi) return;
    s.baseCm = cm;
    s.baseDpi = dpi;
    computeRange(s);  // la plage suit toujours la nouvelle base
    appendLog(timestamp() + fmt("New base from KovaaK's: %.2f cm/360 at %d DPI (range %.2f-%.2f cm/360)\n", cm, dpi,
                                s.minCm, s.maxCm));
    // Session active : nouveau tirage à la prochaine seconde. En attente : la souris
    // sera remise au nouveau DPI de base par sessionTick().
    if (!s.waiting) s.secondsLeft = 0;
    updateSessionState();
}

// Surveillance du dossier SaveGames par événement (ReadDirectoryChangesW) :
// Windows réveille ce thread quand un fichier y est modifié, sans aucune
// vérification périodique. Le thread prévient la fenêtre par WM_APP_KV_CHANGED.
// Doc : https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-readdirectorychangesw
struct KovaaksWatcher {
    std::thread thread;
    HANDLE stop = nullptr;
    std::wstring dir;
} g_kvWatch;

void stopKovaaksWatcher() {
    if (g_kvWatch.thread.joinable()) {
        SetEvent(g_kvWatch.stop);
        g_kvWatch.thread.join();
    }
    g_kvWatch.dir.clear();
}

void startKovaaksWatcher(const std::wstring& file) {
    size_t slash = file.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return;
    std::wstring dir = file.substr(0, slash), name = file.substr(slash + 1);
    if (g_kvWatch.thread.joinable() && _wcsicmp(dir.c_str(), g_kvWatch.dir.c_str()) == 0) return;  // déjà surveillé
    stopKovaaksWatcher();
    if (!g_kvWatch.stop) g_kvWatch.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ResetEvent(g_kvWatch.stop);
    g_kvWatch.dir = dir;
    HANDLE stop = g_kvWatch.stop;
    HWND target = g_hwnd;

    g_kvWatch.thread = std::thread([dir, name, stop, target] {
        HANDLE h = CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        alignas(DWORD) BYTE buffer[16 * 1024];
        OVERLAPPED ov{};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        for (;;) {
            ResetEvent(ov.hEvent);
            if (!ReadDirectoryChangesW(h, buffer, sizeof(buffer), FALSE,
                                       FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_FILE_NAME,
                                       nullptr, &ov, nullptr))
                break;
            HANDLE events[2] = {ov.hEvent, stop};
            if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0) {  // arrêt demandé
                CancelIo(h);
                DWORD ignored = 0;
                GetOverlappedResult(h, &ov, &ignored, TRUE);
                break;
            }
            DWORD bytes = 0;
            if (!GetOverlappedResult(h, &ov, &bytes, FALSE)) break;
            bool ourFile = bytes == 0;  // 0 = trop d'événements d'un coup : on relit par sécurité
            for (auto* info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer); bytes && !ourFile;) {
                std::wstring changed(info->FileName, info->FileNameLength / sizeof(wchar_t));
                ourFile = _wcsicmp(changed.c_str(), name.c_str()) == 0;
                if (!info->NextEntryOffset) break;
                info = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(reinterpret_cast<BYTE*>(info) + info->NextEntryOffset);
            }
            if (ourFile) PostMessageW(target, WM_APP_KV_CHANGED, 0, 0);
        }
        CloseHandle(ov.hEvent);
        CloseHandle(h);
    });
}

// Lit le fichier de réglages : au démarrage, après une modification signalée par
// le watcher (avec un petit délai), ou quand on change de fichier.
void checkKovaaksFile(bool force) {
    if (!syncEnabled()) return;

    if (g_kv.path.empty()) {
        // Recherche automatique, au plus toutes les 10 secondes
        ULONGLONG now = GetTickCount64();
        if (!force && now - g_kv.lastSearch < 10000) return;
        g_kv.lastSearch = now;
        g_kv.path = findKovaaksSettingsFile();
        if (g_kv.path.empty()) {
            setText(ID_KV_INFO, "KovaaK's not found: use Browse to pick PrimaryUserSettings.json");
            return;
        }
        saveSetting(L"KovaaksSettings", g_kv.path);
        appendLog("KovaaK's settings found: " + narrow(g_kv.path) + "\n");
        loadScaleList();  // la liste des jeux de KovaaK's devient disponible
        force = true;
    }
    startKovaaksWatcher(g_kv.path);

    WIN32_FILE_ATTRIBUTE_DATA attr{};
    if (!GetFileAttributesExW(g_kv.path.c_str(), GetFileExInfoStandard, &attr)) {
        setText(ID_KV_INFO, "Cannot access " + narrow(g_kv.path) + " (use Browse)");
        return;
    }
    if (!force && CompareFileTime(&attr.ftLastWriteTime, &g_kv.lastWrite) == 0) return;  // inchangé
    g_kv.lastWrite = attr.ftLastWriteTime;

    KovaaksSens k = readKovaaksSens(g_kv.path);
    if (!k.ok) {
        // Fichier en cours d'écriture par le jeu ? On réessaie un peu plus tard (5 fois max).
        setText(ID_KV_INFO, "KovaaK's: " + k.error);
        if (k.error != g_kv.lastError) appendLog("KovaaK's settings: " + k.error + "\n");
        g_kv.lastError = k.error;
        g_kv.lastWrite = {};
        if (g_kv.retries++ < 5) SetTimer(g_hwnd, TIMER_KV_DEBOUNCE, 500, nullptr);
        return;
    }
    g_kv.lastError.clear();
    g_kv.retries = 0;
    // Remplit aussi le jeu, la sensi et le FOV : ils restent en place si on décoche la synchro.
    g_fillingBase = true;
    if (!k.scale.empty()) selectScaleByName(k.scale);
    SetWindowTextW(item(ID_GAME_SENS), widen(fmt("%.6g", k.sens)).c_str());
    SetWindowTextW(item(ID_GAME_FOV), widen(fmt("%.6g", k.fov)).c_str());
    g_fillingBase = false;
    setText(ID_KV_INFO, fmt("KovaaK's: %.4g (%s), %d DPI  ->  %.2f cm/360", k.sens, k.scale.c_str(), k.dpi, k.cm360));

    double fieldCm = getNumber(ID_BASE_CM, 0);
    int fieldDpi = (int)getNumber(ID_BASE_DPI, 0);
    bool changed = std::fabs(fieldCm - k.cm360) >= 0.005 || fieldDpi != k.dpi;
    if (changed || g_session.running) onBaseChanged(k.cm360, k.dpi);
}

void onSyncToggled() {
    bool on = syncEnabled();
    saveSetting(L"SyncBase", on ? L"1" : L"0");
    updateControls();
    if (on) {
        checkKovaaksFile(true);
    } else {
        stopKovaaksWatcher();
        recomputeBaseFromGame();  // base calculée depuis le jeu choisi
    }
}

void onBrowseKovaaks() {
    wchar_t file[MAX_PATH] = L"PrimaryUserSettings.json";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"KovaaK's settings (PrimaryUserSettings.json)\0PrimaryUserSettings.json\0JSON files\0*.json\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Select KovaaK's PrimaryUserSettings.json (FPSAimTrainer\\Saved\\SaveGames)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn)) return;
    g_kv.path = file;
    g_kv.lastWrite = {};
    loadScaleList();  // la liste des jeux vient du même dossier
    saveSetting(L"KovaaksSettings", g_kv.path);
    appendLog("KovaaK's settings file: " + narrow(g_kv.path) + "\n");
    if (!syncEnabled()) {
        SendMessageW(item(ID_KV_SYNC), BM_SETCHECK, BST_CHECKED, 0);
        onSyncToggled();
    } else {
        checkKovaaksFile(true);
    }
}

void updateModeFields() {
    bool percent = isChecked(ID_MODE_PERCENT);
    if (g_session.running) return;
    EnableWindow(item(ID_VARIATION), !percent);
    EnableWindow(item(ID_PERCENT), percent);
}

// --- Construction de la fenêtre ---------------------------------------------
HWND add(const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id,
         DWORD exStyle = 0) {
    HWND h_ = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_hwnd,
                              (HMENU)(INT_PTR)id, GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h_, WM_SETFONT, (WPARAM)g_font, TRUE);
    return h_;
}
void label(const wchar_t* t, int x, int y, int w, int id = -1) { add(L"STATIC", t, SS_LEFT, x, y + 4, w, 20, id); }
void button(const wchar_t* t, int x, int y, int w, int id) { add(L"BUTTON", t, BS_PUSHBUTTON | WS_TABSTOP, x, y, w, 26, id); }
void edit(const wchar_t* t, int x, int y, int w, int id) {
    add(L"EDIT", t, ES_AUTOHSCROLL | WS_TABSTOP, x, y + 1, w, 24, id, WS_EX_CLIENTEDGE);
}
void radio(const wchar_t* t, int x, int y, int w, int id, bool first) {
    add(L"BUTTON", t, BS_AUTORADIOBUTTON | WS_TABSTOP | (first ? WS_GROUP : 0), x, y + 2, w, 22, id);
}
void group(const wchar_t* t, int x, int y, int w, int h) { add(L"BUTTON", t, BS_GROUPBOX, x, y, w, h, -1); }

void createControls() {
    label(L"Mouse:", 12, 12, 60);
    add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 75, 12, 420, 200, ID_COMBO);
    button(L"Search", 505, 11, 130, ID_REFRESH);
    label(L"", 12, 42, 620, ID_DESC);

    group(L"DPI", 8, 70, 630, 112);
    button(L"Read", 20, 92, 100, ID_GET);
    label(L"—", 130, 92, 495, ID_STATE);
    label(L"New DPI:", 20, 122, 90);
    edit(L"", 115, 122, 80, ID_DPI_EDIT);
    button(L"Apply", 205, 121, 100, ID_DPI_SET);
    label(L"", 20, 150, 605, ID_RANGES);

    group(L"KovaaK's sensitivity (in-game settings stay unchanged)", 8, 190, 630, 300);
    add(L"BUTTON", L"Sync base with KovaaK's settings", BS_AUTOCHECKBOX | WS_TABSTOP, 20, 212, 300, 22, ID_KV_SYNC);
    button(L"Browse...", 500, 210, 125, ID_KV_BROWSE);
    label(L"", 20, 236, 605, ID_KV_INFO);

    // Jeu, sensi en jeu, DPI, FOV -> base en cm/360 (remplis par la synchro si elle est active)
    label(L"Game:", 20, 262, 45);
    add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 68, 262, 175, 300, ID_GAME);
    label(L"Sens:", 252, 262, 36);
    edit(L"", 290, 262, 65, ID_GAME_SENS);
    label(L"DPI:", 364, 262, 30);
    edit(L"1600", 396, 262, 60, ID_BASE_DPI);
    label(L"FOV:", 465, 262, 32);
    edit(L"103", 499, 262, 50, ID_GAME_FOV);

    label(L"Base:", 20, 292, 45);
    add(L"EDIT", L"", ES_AUTOHSCROLL | ES_READONLY, 68, 293, 60, 24, ID_BASE_CM, WS_EX_CLIENTEDGE);
    label(L"cm/360  (computed from the game, sensitivity and DPI above)", 134, 292, 420);

    radio(L"Variation:", 20, 322, 72, ID_MODE_VARIATION, true);
    label(L"±", 98, 322, 12);
    edit(L"5", 112, 322, 45, ID_VARIATION);
    label(L"cm/360 around the base", 162, 322, 160);
    label(L"Min. change:", 335, 322, 85);
    edit(L"1", 422, 322, 45, ID_MIN_CHANGE);
    label(L"cm/360 between two picks", 472, 322, 160);

    radio(L"Percent:", 20, 352, 72, ID_MODE_PERCENT, false);
    label(L"±", 98, 352, 12);
    edit(L"10", 112, 352, 45, ID_PERCENT);
    label(L"% around the base", 162, 352, 300);

    label(L"Every", 20, 382, 70);
    edit(L"10", 95, 382, 55, ID_INTERVAL);
    label(L"minutes", 157, 382, 60);
    button(L"Start  (Ctrl+Shift+F9)", 260, 381, 230, ID_START);
    button(L"Change now", 500, 381, 125, ID_CHANGE_NOW);

    add(L"BUTTON", L"Only while KovaaK's is running (back to base DPI when it closes)",
        BS_AUTOCHECKBOX | WS_TABSTOP, 20, 412, 500, 22, ID_ONLY_KOVAAKS);
    label(L"Stopped", 20, 438, 605, ID_SESSION_STATE);
    label(L"", 20, 462, 605, ID_CM_RESULT);

    group(L"In-game overlay (KovaaK's)", 8, 498, 630, 86);
    auto check = [](const wchar_t* t, int x, int y, int w, int id) {
        add(L"BUTTON", t, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, w, 22, id);
    };
    check(L"Show in KovaaK's  (Ctrl+Shift+O)", 20, 520, 250, ID_OV_SHOW);
    label(L"Corner:", 290, 518, 50);
    HWND corner = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 343, 518, 115, 200, ID_OV_CORNER);
    for (const wchar_t* c : {L"Top left", L"Top right", L"Bottom left", L"Bottom right"})
        SendMessageW(corner, CB_ADDSTRING, 0, (LPARAM)c);
    label(L"Size:", 470, 518, 35);
    HWND size = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 508, 518, 117, 200, ID_OV_SIZE);
    for (const wchar_t* c : {L"Small", L"Normal", L"Large"}) SendMessageW(size, CB_ADDSTRING, 0, (LPARAM)c);
    check(L"Next change", 20, 550, 110, ID_OV_COUNTDOWN);
    check(L"cm/360", 135, 550, 75, ID_OV_CM);
    check(L"DPI", 215, 550, 55, ID_OV_DPI);
    check(L"Base", 275, 550, 60, ID_OV_BASE);
    label(L"", 345, 548, 280, ID_OV_STATUS);

    group(L"Profiles (Logitech)", 8, 592, 630, 60);
    button(L"Onboard mode", 20, 614, 140, ID_MODE_ONBOARD);
    button(L"Host mode", 170, 614, 140, ID_MODE_HOST);
    label(L"", 320, 614, 305, ID_MODE_STATE);

    add(L"BUTTON", L"Show packets (verbose)", BS_AUTOCHECKBOX | WS_TABSTOP, 12, 664, 260, 22, ID_VERBOSE);
    button(L"Dump HID", 400, 662, 110, ID_DUMP);
    button(L"Clear", 520, 662, 110, ID_CLEAR);
    HWND log = add(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL, 8, 694,
                   630, 112, ID_LOG, WS_EX_CLIENTEDGE);
    SendMessageW(log, WM_SETFONT, (WPARAM)g_mono, TRUE);
    SendMessageW(log, EM_SETLIMITTEXT, 0, 0);  // pas de limite de 32 Ko

    SendMessageW(item(ID_MODE_VARIATION), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(item(ID_ONLY_KOVAAKS), BM_SETCHECK, BST_CHECKED, 0);

    // Synchronisation KovaaK's : réglages mémorisés (cochée par défaut)
    g_kv.path = loadSetting(L"KovaaksSettings");
    bool sync = loadSetting(L"SyncBase", L"1") == L"1";
    SendMessageW(item(ID_KV_SYNC), BM_SETCHECK, sync ? BST_CHECKED : BST_UNCHECKED, 0);
    // Jeu / sensi / DPI / FOV mémorisés (utilisés quand la synchro est décochée)
    g_fillingBase = true;
    SetWindowTextW(item(ID_GAME_SENS), loadSetting(L"GameSens", L"").c_str());
    SetWindowTextW(item(ID_BASE_DPI), loadSetting(L"GameDpi", L"1600").c_str());
    SetWindowTextW(item(ID_GAME_FOV), loadSetting(L"GameFov", L"103").c_str());
    g_fillingBase = false;
    loadScaleList();
    if (!sync) recomputeBaseFromGame();

    // Overlay : réglages mémorisés
    auto setCheck = [](int id, bool on) { SendMessageW(item(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); };
    setCheck(ID_OV_SHOW, loadSetting(L"OverlayShow", L"1") == L"1");
    setCheck(ID_OV_COUNTDOWN, loadSetting(L"OverlayCountdown", L"1") == L"1");
    setCheck(ID_OV_CM, loadSetting(L"OverlayCm360", L"1") == L"1");
    setCheck(ID_OV_DPI, loadSetting(L"OverlayDpi", L"1") == L"1");
    setCheck(ID_OV_BASE, loadSetting(L"OverlayBase", L"0") == L"1");
    int cornerIdx = _wtoi(loadSetting(L"OverlayCorner", L"1").c_str());
    int sizeIdx = _wtoi(loadSetting(L"OverlaySize", L"1").c_str());
    SendMessageW(item(ID_OV_CORNER), CB_SETCURSEL, cornerIdx >= 0 && cornerIdx <= 3 ? cornerIdx : 1, 0);
    SendMessageW(item(ID_OV_SIZE), CB_SETCURSEL, sizeIdx >= 0 && sizeIdx <= 2 ? sizeIdx : 1, 0);
    openOverlayShared();
    if (!RegisterHotKey(g_hwnd, HOTKEY_OVERLAY, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'O'))
        appendLog("Ctrl+Shift+O is already used by another app: use the checkbox instead.\n");
    if (!RegisterHotKey(g_hwnd, HOTKEY_SESSION, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, VK_F9))
        appendLog("Ctrl+Shift+F9 is already used by another app: use the Start/Stop button instead.\n");

    SetTimer(g_hwnd, TIMER_KOVAAKS, 1000, nullptr);
    updateControls();
    updateModeFields();
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            g_hwnd = hwnd;
            createControls();
            return 0;
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == ID_COMBO && HIWORD(wp) == CBN_SELCHANGE) { refreshDescription(); return 0; }
            if ((id == ID_OV_CORNER || id == ID_OV_SIZE) && HIWORD(wp) == CBN_SELCHANGE) { onOverlayOption(); return 0; }
            if (id == ID_GAME && HIWORD(wp) == CBN_SELCHANGE) {
                updateControls();  // le champ FOV n'est actif que si la formule l'utilise
                recomputeBaseFromGame();
                return 0;
            }
            if ((id == ID_GAME_SENS || id == ID_BASE_DPI || id == ID_GAME_FOV) && HIWORD(wp) == EN_CHANGE) {
                recomputeBaseFromGame();
                return 0;
            }
            if (HIWORD(wp) != BN_CLICKED) break;
            switch (id) {
                case ID_REFRESH: onRefresh(); break;
                case ID_GET: onGet(); break;
                case ID_DPI_SET: onSetDpi(); break;
                case ID_KV_SYNC: onSyncToggled(); break;
                case ID_KV_BROWSE: onBrowseKovaaks(); break;
                case ID_MODE_VARIATION:
                case ID_MODE_PERCENT: updateModeFields(); break;
                case ID_START: toggleSession(false); break;
                case ID_CHANGE_NOW: onChangeNow(); break;
                case ID_MODE_ONBOARD: onMode(true); break;
                case ID_MODE_HOST: onMode(false); break;
                case ID_DUMP: onDump(); break;
                case ID_CLEAR: SetWindowTextW(item(ID_LOG), L""); break;
                case ID_OV_SHOW:
                case ID_OV_COUNTDOWN:
                case ID_OV_CM:
                case ID_OV_DPI:
                case ID_OV_BASE: onOverlayOption(); break;
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_SESSION) onTimer();
            if (wp == TIMER_KOVAAKS) {
                // Le fichier est surveillé par événement : ici on ne fait que chercher
                // KovaaK's tant qu'il est introuvable (au plus toutes les 10 s).
                if (syncEnabled() && g_kv.path.empty()) checkKovaaksFile(false);
                overlayTick();
            }
            if (wp == TIMER_KV_DEBOUNCE) {
                KillTimer(hwnd, TIMER_KV_DEBOUNCE);
                checkKovaaksFile(false);  // la date de modification évite les relectures inutiles
            }
            return 0;
        case WM_APP_KV_CHANGED:
            // Le jeu écrit souvent le fichier en plusieurs fois : on attend 200 ms
            // sans nouvelle modification avant de le relire.
            SetTimer(hwnd, TIMER_KV_DEBOUNCE, 200, nullptr);
            return 0;
        case WM_APP_LOG: {
            std::unique_ptr<std::string> s(reinterpret_cast<std::string*>(lp));
            appendLog(*s);
            return 0;
        }
        case WM_APP_DONE: {
            std::unique_ptr<std::function<void()>> f(reinterpret_cast<std::function<void()>*>(lp));
            g_busy = false;
            updateControls();
            updateModeFields();
            if (*f) (*f)();
            return 0;
        }
        case WM_SETCURSOR:
            if (g_busy) { SetCursor(LoadCursor(nullptr, IDC_WAIT)); return TRUE; }
            break;
        case WM_CLOSE:
            // Session en cours : on remet le DPI de base avant de fermer.
            if (g_session.running && !g_busy) {
                onStop([hwnd] { DestroyWindow(hwnd); });
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_HOTKEY:
            if (wp == HOTKEY_OVERLAY) toggleOverlayVisible();
            if (wp == HOTKEY_SESSION) toggleSession(true);
            return 0;
        case WM_DESTROY:
            stopKovaaksWatcher();
            UnregisterHotKey(hwnd, HOTKEY_OVERLAY);
            UnregisterHotKey(hwnd, HOTKEY_SESSION);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    // Mise à l'échelle selon le DPI de l'écran (125 %, 150 %...)
    HDC screen = GetDC(nullptr);
    int dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(nullptr, screen);
    g_scale = dpi / 96.0;

    g_font = CreateFontW(-S(13), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_mono = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");

    // Tout ce que les backends journalisent arrive dans la zone de journal.
    g_logSink = [](const std::string& s) { postLog(s); };

    // Icône de l'appli (ressource 101 dans app.rc), en grand et en petit format
    constexpr int IDI_APP = 101;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                 GetSystemMetrics(SM_CYICON), 0);
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    wc.lpszClassName = L"KvkSensRandomizer";
    RegisterClassExW(&wc);

    RECT r{0, 0, S(646), S(814)};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"KvkSensRandomizer", style, CW_USEDEFAULT,
                              CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(hwnd, show);
    onRefresh();               // détection des souris au démarrage
    checkKovaaksFile(true);    // lecture de la sensi KovaaK's

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (IsDialogMessageW(hwnd, &msg)) continue;  // Tab entre les champs
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
