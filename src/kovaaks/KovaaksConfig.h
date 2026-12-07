// KovaaksConfig.h — lecture de la sensibilité configurée dans KovaaK's.
//
// Fichiers (dans <bibliothèque Steam>\steamapps\common\FPSAimTrainer\FPSAimTrainer\Saved\SaveGames) :
//   PrimaryUserSettings.json  — réglages du joueur, réécrit par le jeu quand ils changent :
//       floatSettings   : XSens (valeur de sensi), FOV
//       integerSettings : DPI   (le DPI SAISI dans le jeu, pas celui de la souris)
//       stringSettings  : SensScaleString (échelle choisie : "cm/360", "Valorant", ...)
//     Les clés peuvent porter un préfixe ("xxx::XSens") : on compare la fin du nom.
//   FovSensConfig.json (+ FovSensConfigPersonal.json) — une entrée par échelle :
//       { "ScaleName": "...", "Sens": { "IncrementFormula": "Sens * 0.022", ... } }
//     IncrementFormula donne les DEGRÉS PAR COUNT de souris, avec les variables
//     Sens, DPI, FOV et _pi.
//
// cm/360 = 360 × 2,54 / (DPI × degrés par count)
//
// Doc : https://wiki.kovaaks.com/en/home/KovaaK's/CustomSensitivityScales
#pragma once

#include <string>

struct KovaaksSens {
    bool ok = false;
    double cm360 = 0;       // sensibilité de base calculée
    int dpi = 0;            // DPI saisi dans KovaaK's
    double sens = 0;        // valeur brute de XSens
    double fov = 0;
    std::string scale;      // nom de l'échelle de sensi
    std::string error;      // raison de l'échec si !ok
};

// Cherche PrimaryUserSettings.json dans toutes les bibliothèques Steam.
// Retourne une chaîne vide si KovaaK's n'est pas trouvé.
std::wstring findKovaaksSettingsFile();

// Lit le fichier et calcule le cm/360.
KovaaksSens readKovaaksSens(const std::wstring& settingsPath);

// Évalue une IncrementFormula ("Sens * 0.022", "0.00005555 * 10 ^ (Sens / 50) * FOV"...).
// Retourne NaN en cas d'erreur. Exposé pour les tests.
double evalKovaaksFormula(const std::string& formula, double sens, double dpi, double fov);
