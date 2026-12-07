// IMouseBackend.h — l'interface commune à toutes les marques.
//
// Chaque marque a son propre protocole. Pour en ajouter une :
//   1. crée src/backends/<marque>/<Marque>Backend.{h,cpp} qui hérite de IMouseBackend
//   2. écris une fonction de détection qui renvoie les souris trouvées
//   3. ajoute-la dans src/core/BackendRegistry.cpp
#pragma once

#include <optional>
#include <string>
#include <vector>

// Une plage de DPI supportée : min..max par pas de step.
// Une valeur isolée = plage avec min == max.
struct DpiRange {
    int min = 0;
    int max = 0;
    int step = 1;
    bool contains(int dpi) const {
        return dpi >= min && dpi <= max && (step <= 0 || (dpi - min) % step == 0);
    }
};

struct DpiState {
    int x = 0;                   // DPI actuel (axe X, ou les deux axes si pas de Y séparé)
    std::optional<int> y;        // DPI axe Y si la souris gère X/Y séparés
    int defaultDpi = 0;          // DPI par défaut du capteur (0 si inconnu)
};

class IMouseBackend {
public:
    virtual ~IMouseBackend() = default;

    virtual std::string brand() const = 0;
    virtual std::string name() const = 0;
    virtual std::string description() const = 0;   // infos de connexion, protocole...

    virtual DpiState getDpi() = 0;
    virtual std::vector<DpiRange> supportedDpi() = 0;
    virtual bool supportsSeparateY() = 0;
    virtual void setDpi(int x, std::optional<int> y) = 0;

    // Capacité optionnelle : profils stockés dans la souris (mémoire embarquée).
    // nullopt = pas géré par ce backend.
    virtual std::optional<bool> isOnboardMode() { return std::nullopt; }
    virtual void setOnboardMode(bool /*enabled*/) {}

    // Capacité optionnelle : niveau de batterie en %.
    virtual std::optional<int> batteryPercent() { return std::nullopt; }
};

bool isDpiSupported(const std::vector<DpiRange>& ranges, int dpi);
std::string formatRanges(const std::vector<DpiRange>& ranges);

// DPI accepté par la souris le plus proche de `wanted` (arrondi au pas de la plage).
int nearestSupportedDpi(const std::vector<DpiRange>& ranges, double wanted);

// Sensibilité : avec une sensi en jeu fixe, cm/360 est inversement proportionnel au DPI.
//   DPI cible = DPI de base × cm/360 de base ÷ cm/360 voulu
inline double dpiForCm360(double baseCm, int baseDpi, double targetCm) { return baseDpi * baseCm / targetCm; }
inline double cm360ForDpi(double baseCm, int baseDpi, int dpi) { return baseCm * baseDpi / dpi; }
