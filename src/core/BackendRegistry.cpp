#include "BackendRegistry.h"

#include "../backends/gwolves/GWolvesBackend.h"
#include "../backends/logitech/LogitechBackend.h"
#include "../backends/pulsar/PulsarFlashBackend.h"
#include "../backends/pulsar/PulsarXs1Backend.h"

#include <cstdio>

std::vector<std::unique_ptr<IMouseBackend>> detectAllMice() {
    std::vector<std::unique_ptr<IMouseBackend>> all;

    // Chaque détecteur ajoute ses souris à la liste.
    // Ajoute ici les futurs backends : detectSteelSeries(all); detectRazer(all); ...
    detectLogitech(all);
    detectPulsarFlash(all);  // Pulsar CrazyLight / Nordic (report 8)
    detectPulsar(all);       // Pulsar XS-1 (X2A v3, X3...)
    detectGWolves(all);      // G-Wolves XVI:0 et XVI:1

    return all;
}

bool isDpiSupported(const std::vector<DpiRange>& ranges, int dpi) {
    if (ranges.empty()) return true;  // liste inconnue : on laisse la souris décider
    for (const auto& r : ranges)
        if (r.contains(dpi)) return true;
    return false;
}

std::string formatRanges(const std::vector<DpiRange>& ranges) {
    std::string s;
    char buf[64];
    for (const auto& r : ranges) {
        if (!s.empty()) s += ", ";
        if (r.min == r.max)
            std::snprintf(buf, sizeof(buf), "%d", r.min);
        else
            std::snprintf(buf, sizeof(buf), "%d-%d (step %d)", r.min, r.max, r.step);
        s += buf;
    }
    return s.empty() ? "unknown" : s;
}

int nearestSupportedDpi(const std::vector<DpiRange>& ranges, double wanted) {
    if (ranges.empty()) return static_cast<int>(wanted + 0.5);
    int best = ranges.front().min;
    double bestDiff = 1e18;
    for (const auto& r : ranges) {
        // on se cale sur la grille min, min+step, min+2*step... sans sortir de la plage
        double clamped = wanted < r.min ? r.min : (wanted > r.max ? r.max : wanted);
        int step = r.step > 0 ? r.step : 1;
        int candidate = r.min + static_cast<int>(((clamped - r.min) / step) + 0.5) * step;
        if (candidate > r.max) candidate -= step;
        double diff = candidate > wanted ? candidate - wanted : wanted - candidate;
        if (diff < bestDiff) { bestDiff = diff; best = candidate; }
    }
    return best;
}
