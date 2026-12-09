// GWolvesBackend.h — souris G-Wolves (VID 0x33E4).
//
// Protocoles repris d'OpenMouse (OpenMouse-Project/mouse-protocol, AGPL-3.0) :
//   src/gwolves/index.ts                  -> XVI:0 (encodage, adresses)
//   src/drivers/gwolves/hid.ts            -> XVI:0 (transport)
//   src/drivers/gwolves/xvi-hid.ts        -> XVI:1 ancien protocole
//   src/drivers/gwolves/xvi-new-hid.ts    -> XVI:1 nouveau protocole
//   src/drivers/gwolves/products.ts       -> liste des modèles (GWolvesProducts.h)
//
// Trois familles, mais seulement deux façons de régler le DPI :
//
// 1) XVI:0 (HTX Ultra, HTS Plus, Lycan, Fenrir Pro/Asym, WARG...) :
//    rapport 0x08 de 16 octets, lecture/écriture directe dans la mémoire de
//    configuration — le même protocole que les Pulsar "report 8" sur récepteur
//    Nordic (même encodage du DPI, pas de 50). Différence : pas de commande de
//    prise de contrôle. Collection HID : Usage Page 0xFF02.
//
// 2) XVI:1, ancien et nouveau protocole (HTX Mini, VUK, Fenrir, HSK Pro, HTM Plus...) :
//    feature reports de 64 octets sans Report ID. Requête :
//        [00] [00] [02] [longueur] [classe] [commande] [profil] [données...]
//    Réponse dans le même format, avec un statut à l'octet 0 :
//        0xA1 = OK, 0x02 = souris endormie, 0xA0 = seul le récepteur répond.
//    On envoie, puis on relit toutes les 20 ms jusqu'à ce que la commande soit
//    renvoyée à l'octet 5 (30 lectures par envoi, 5 envois au maximum).
//    Pour le DPI, les deux variantes envoient exactement les mêmes trames :
//        0x81 lire la table des paliers, 0x82 lire le palier actif,
//        0x01 écrire la table (X et Y en 16 bits big-endian par palier).
//    Seuls la batterie et le DPI maximum diffèrent.
#pragma once

#include "../../core/IMouseBackend.h"
#include "../../hid/HidDevice.h"
#include "GWolvesProducts.h"

#include <memory>
#include <vector>

// --- XVI:0 : rapport 0x08, mémoire de configuration ---------------------------
class GWolvesXvi0Backend : public IMouseBackend {
public:
    GWolvesXvi0Backend(std::shared_ptr<HidDevice> hid, const GWolvesProduct& product, std::string model);

    std::string brand() const override { return "G-Wolves"; }
    std::string name() const override { return model_; }
    std::string description() const override;

    DpiState getDpi() override;
    std::vector<DpiRange> supportedDpi() override { return {{50, 26000, 50}}; }
    bool supportsSeparateY() override { return false; }
    void setDpi(int x, std::optional<int> y) override;
    std::optional<int> batteryPercent() override;

private:
    std::vector<uint8_t> readFlash(int address, int length);
    void writeFlash(int address, const std::vector<uint8_t>& data);
    int activeStageAddress();

    std::shared_ptr<HidDevice> hid_;
    GWolvesProduct product_;
    std::string model_;
};

// --- XVI:1 (ancien et nouveau) : feature reports de 64 octets -----------------
class GWolvesXviBackend : public IMouseBackend {
public:
    GWolvesXviBackend(std::shared_ptr<HidDevice> hid, const GWolvesProduct& product);

    std::string brand() const override { return "G-Wolves"; }
    std::string name() const override { return product_.model; }
    std::string description() const override;

    DpiState getDpi() override;
    std::vector<DpiRange> supportedDpi() override;
    bool supportsSeparateY() override { return false; }
    void setDpi(int x, std::optional<int> y) override;
    std::optional<int> batteryPercent() override;

private:
    struct Stages {
        std::vector<std::pair<int, int>> xy;  // (X, Y) par palier
        int active = 1;                       // palier actif, compté à partir de 1
    };
    Stages readStages();
    // Envoie une requête de 64 octets et attend la réponse qui renvoie la même commande.
    std::vector<uint8_t> transact(const std::vector<uint8_t>& request);

    std::shared_ptr<HidDevice> hid_;
    GWolvesProduct product_;
};

void detectGWolves(std::vector<std::unique_ptr<IMouseBackend>>& out);
