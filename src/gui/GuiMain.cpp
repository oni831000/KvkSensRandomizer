// GuiMain.cpp — interface graphique Win32 de mousedpi (aucune dépendance externe).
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
//   - un timer Windows (SetTimer, 1 s) gère le compte à rebours des changements.
//
// Doc Win32 : https://learn.microsoft.com/windows/win32/controls/window-controls

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commctrl.h>

#include "../core/BackendRegistry.h"
#include "../core/Verbose.h"
#include "../hid/HidDevice.h"

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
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
    ID_BASE_CM, ID_BASE_DPI,
    ID_MODE_RANGE, ID_RANGE_MIN, ID_RANGE_MAX,
    ID_MODE_PERCENT, ID_PERCENT,
    ID_INTERVAL, ID_START, ID_STOP, ID_CHANGE_NOW,
    ID_SESSION_STATE, ID_CM_RESULT,
    ID_MODE_ONBOARD, ID_MODE_HOST, ID_MODE_STATE,
    ID_VERBOSE, ID_DUMP, ID_CLEAR, ID_LOG,
};

constexpr UINT WM_APP_LOG = WM_APP + 1;   // lParam = std::string*
constexpr UINT WM_APP_DONE = WM_APP + 2;  // lParam = std::function<void()>*
constexpr UINT_PTR TIMER_SESSION = 1;

HWND g_hwnd = nullptr;
HFONT g_font = nullptr, g_mono = nullptr;
double g_scale = 1.0;
std::atomic<bool> g_busy{false};
std::vector<std::unique_ptr<IMouseBackend>> g_mice;

// Session de variation automatique
struct Session {
    bool running = false;
    double baseCm = 40;   // cm/360 configuré dans KovaaK's
    int baseDpi = 1600;   // DPI configuré dans KovaaK's (= DPI de départ de la souris)
    double minCm = 40, maxCm = 47;
    int intervalSec = 600;
    int secondsLeft = 0;
    double currentCm = 0;
    int currentDpi = 0;
} g_session;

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
    const int config[] = {ID_COMBO, ID_BASE_CM, ID_BASE_DPI, ID_MODE_RANGE, ID_RANGE_MIN, ID_RANGE_MAX,
                          ID_MODE_PERCENT, ID_PERCENT, ID_INTERVAL};
    for (int id : config) EnableWindow(item(id), !busy && !run);
    EnableWindow(item(ID_START), !busy && !run);
    EnableWindow(item(ID_STOP), !busy && run);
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
void refreshDescription() {
    IMouseBackend* m = selectedMouse();
    setText(ID_DESC, m ? m->description() : "");
    setText(ID_STATE, "—");
    setText(ID_RANGES, "");
    setText(ID_MODE_STATE, "");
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

// --- Session de variation de sensibilité --------------------------------------
std::string formatCountdown(int sec) { return fmt("%02d:%02d", sec / 60, sec % 60); }

void updateSessionState() {
    const Session& s = g_session;
    std::string text;
    if (s.running) {
        text = fmt("Running: %.1f-%.1f cm/360, every %s", s.minCm, s.maxCm, formatCountdown(s.intervalSec).c_str());
        if (s.currentDpi) text += fmt("   ·   Now %.2f cm/360 (%d DPI)", s.currentCm, s.currentDpi);
        text += "   ·   Next in " + formatCountdown(s.secondsLeft < 0 ? 0 : s.secondsLeft);
    } else {
        text = "Stopped";
    }
    setText(ID_SESSION_STATE, text);
}

// Lit les réglages de la fenêtre dans `s`. Retourne false (et journalise) si invalide.
bool readSessionSettings(Session& s) {
    s.baseCm = getNumber(ID_BASE_CM, 0);
    s.baseDpi = (int)getNumber(ID_BASE_DPI, 0);
    if (s.baseCm <= 0 || s.baseDpi <= 0) { appendLog("Invalid base sensitivity.\n"); return false; }

    if (isChecked(ID_MODE_PERCENT)) {
        double p = getNumber(ID_PERCENT, 0);
        if (p <= 0 || p >= 90) { appendLog("Percentage must be between 0 and 90.\n"); return false; }
        s.minCm = s.baseCm * (1 - p / 100);
        s.maxCm = s.baseCm * (1 + p / 100);
    } else {
        s.minCm = getNumber(ID_RANGE_MIN, 0);
        s.maxCm = getNumber(ID_RANGE_MAX, 0);
        if (s.minCm <= 0 || s.maxCm <= 0) { appendLog("Invalid range.\n"); return false; }
        if (s.maxCm < s.minCm) std::swap(s.minCm, s.maxCm);
    }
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

    static std::mt19937 rng{std::random_device{}()};
    double target = std::uniform_real_distribution<double>(cfg.minCm, cfg.maxCm)(rng);
    target = std::round(target * 10) / 10;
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

void onStart() {
    Session s;
    if (!readSessionSettings(s)) return;
    if (!selectedMouse()) { appendLog("No mouse selected: click \"Search\".\n"); return; }
    s.running = true;
    s.secondsLeft = s.intervalSec;
    g_session = s;
    appendLog(timestamp() + fmt("Session started: base %.1f cm/360 at %d DPI, range %.1f-%.1f cm/360, every %s\n",
                                s.baseCm, s.baseDpi, s.minCm, s.maxCm, formatCountdown(s.intervalSec).c_str()));
    SetTimer(g_hwnd, TIMER_SESSION, 1000, nullptr);
    updateControls();
    updateSessionState();
    changeSensitivity();  // premier changement tout de suite
}

// Arrête la session et remet la souris au DPI de base (sensi de base dans KovaaK's).
void onStop(std::function<void()> afterRestore = {}) {
    KillTimer(g_hwnd, TIMER_SESSION);
    bool wasRunning = g_session.running;
    g_session.running = false;
    updateControls();
    updateSessionState();
    if (!wasRunning) { if (afterRestore) afterRestore(); return; }

    int base = g_session.baseDpi;
    double baseCm = g_session.baseCm;
    bool started = applyDpi(base, [base, baseCm, afterRestore](int dpi) {
        if (dpi) appendLog(timestamp() + fmt("Session stopped: mouse back to %d DPI (%.1f cm/360)\n", dpi, baseCm));
        else appendLog(fmt("Could not restore %d DPI: set it manually.\n", base));
        if (afterRestore) afterRestore();
    });
    if (!started && afterRestore) afterRestore();
}

void onTimer() {
    if (!g_session.running) return;
    if (g_session.secondsLeft > 0) --g_session.secondsLeft;
    if (g_session.secondsLeft <= 0 && !g_busy) {
        g_session.secondsLeft = g_session.intervalSec;
        changeSensitivity();
    }
    updateSessionState();
}

void onChangeNow() {
    if (g_session.running) g_session.secondsLeft = g_session.intervalSec;  // repart pour un intervalle complet
    changeSensitivity();
}

void updateModeFields() {
    bool percent = isChecked(ID_MODE_PERCENT);
    if (g_session.running) return;
    EnableWindow(item(ID_RANGE_MIN), !percent);
    EnableWindow(item(ID_RANGE_MAX), !percent);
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

    group(L"KovaaK's sensitivity (in-game settings stay unchanged)", 8, 190, 630, 200);
    label(L"Base:", 20, 212, 70);
    edit(L"40", 95, 212, 55, ID_BASE_CM);
    label(L"cm/360 at", 157, 212, 60);
    edit(L"1600", 220, 212, 60, ID_BASE_DPI);
    label(L"DPI  (same values as in KovaaK's)", 287, 212, 300);

    radio(L"Range:", 20, 242, 72, ID_MODE_RANGE, true);
    edit(L"40", 95, 242, 55, ID_RANGE_MIN);
    label(L"to", 157, 242, 20);
    edit(L"47", 180, 242, 55, ID_RANGE_MAX);
    label(L"cm/360", 242, 242, 60);

    radio(L"Percent:", 20, 272, 72, ID_MODE_PERCENT, false);
    label(L"±", 98, 272, 12);
    edit(L"10", 112, 272, 45, ID_PERCENT);
    label(L"% around the base", 162, 272, 200);

    label(L"Every", 20, 302, 70);
    edit(L"10", 95, 302, 55, ID_INTERVAL);
    label(L"minutes", 157, 302, 60);
    button(L"Start", 260, 301, 110, ID_START);
    button(L"Stop", 380, 301, 110, ID_STOP);
    button(L"Change now", 500, 301, 125, ID_CHANGE_NOW);

    label(L"Stopped", 20, 332, 605, ID_SESSION_STATE);
    label(L"", 20, 356, 605, ID_CM_RESULT);

    group(L"Profiles (Logitech)", 8, 398, 630, 60);
    button(L"Onboard mode", 20, 420, 140, ID_MODE_ONBOARD);
    button(L"Host mode", 170, 420, 140, ID_MODE_HOST);
    label(L"", 320, 420, 305, ID_MODE_STATE);

    add(L"BUTTON", L"Show packets (verbose)", BS_AUTOCHECKBOX | WS_TABSTOP, 12, 470, 260, 22, ID_VERBOSE);
    button(L"Dump HID", 400, 468, 110, ID_DUMP);
    button(L"Clear", 520, 468, 110, ID_CLEAR);
    HWND log = add(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_HSCROLL, 8, 500,
                   630, 222, ID_LOG, WS_EX_CLIENTEDGE);
    SendMessageW(log, WM_SETFONT, (WPARAM)g_mono, TRUE);
    SendMessageW(log, EM_SETLIMITTEXT, 0, 0);  // pas de limite de 32 Ko

    SendMessageW(item(ID_MODE_RANGE), BM_SETCHECK, BST_CHECKED, 0);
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
            if (HIWORD(wp) != BN_CLICKED) break;
            switch (id) {
                case ID_REFRESH: onRefresh(); break;
                case ID_GET: onGet(); break;
                case ID_DPI_SET: onSetDpi(); break;
                case ID_MODE_RANGE:
                case ID_MODE_PERCENT: updateModeFields(); break;
                case ID_START: onStart(); break;
                case ID_STOP: onStop(); break;
                case ID_CHANGE_NOW: onChangeNow(); break;
                case ID_MODE_ONBOARD: onMode(true); break;
                case ID_MODE_HOST: onMode(false); break;
                case ID_DUMP: onDump(); break;
                case ID_CLEAR: SetWindowTextW(item(ID_LOG), L""); break;
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_SESSION) onTimer();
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
        case WM_DESTROY:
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

    WNDCLASSW wc{};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.lpszClassName = L"MouseDpiGui";
    RegisterClassW(&wc);

    RECT r{0, 0, S(646), S(730)};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    HWND hwnd = CreateWindowW(wc.lpszClassName, L"mousedpi — KovaaK's sensitivity randomizer", style, CW_USEDEFAULT,
                              CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(hwnd, show);
    onRefresh();  // détection au démarrage

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if (IsDialogMessageW(hwnd, &msg)) continue;  // Tab entre les champs
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
