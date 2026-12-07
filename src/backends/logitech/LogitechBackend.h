// LogitechBackend.h — DPI des souris Logitech via HID++ 2.0.
//
// Deux features possibles selon l'âge de la souris :
//   0x2201 Adjustable DPI           (souris plus anciennes)
//   0x2202 Extended Adjustable DPI  (récentes : X/Y séparés, Lift-Off Distance — ex. Superlight 2)
//
// Et 0x8100 Onboard Profiles : quand la souris est en mode "profils embarqués"
// (c'est le cas sans G HUB), le DPI du profil peut écraser celui qu'on règle.
//   - souris branchée en USB (index 0xFF) : l'écriture "en direct" est acceptée
//     même en mode embarqué, on ne touche pas au mode ;
//   - souris via récepteur : il faut passer en mode "hôte" avant d'écrire.
//     ATTENTION : ce changement de mode est PERSISTANT (la souris ignore ses
//     profils jusqu'à 'mousedpi mode onboard' ou G HUB).
// Même logique que OpenMouse (mouse-protocol, src/drivers/logitech/hidpp.ts).
#pragma once

#include "../../core/IMouseBackend.h"
#include "Hidpp20.h"

#include <memory>
#include <vector>

class LogitechBackend : public IMouseBackend {
public:
    LogitechBackend(std::unique_ptr<hidpp::Device> dev, std::string name, uint16_t dpiFeature,
                    int protoMajor, int protoMinor);

    std::string brand() const override { return "Logitech"; }
    std::string name() const override { return name_; }
    std::string description() const override;

    DpiState getDpi() override;
    std::vector<DpiRange> supportedDpi() override;
    bool supportsSeparateY() override;
    void setDpi(int x, std::optional<int> y) override;

    std::optional<bool> isOnboardMode() override;
    void setOnboardMode(bool enabled) override;

private:
    uint8_t dpiIndex();
    std::vector<uint8_t> readDpiListBytes();
    void readCapabilities();
    void ensureHostControl();
    bool isDirect() const { return dev_->index() == hidpp::DEVICE_DIRECT; }

    std::unique_ptr<hidpp::Device> dev_;
    std::string name_;
    uint16_t dpiFeature_;  // 0x2201 ou 0x2202
    int protoMajor_, protoMinor_;

    bool capsRead_ = false;
    bool hasY_ = false;
    bool hasLod_ = false;
};

// Ajoute à `out` toutes les souris Logitech HID++ 2.0 qui gèrent le DPI.
void detectLogitech(std::vector<std::unique_ptr<IMouseBackend>>& out);

// Décode une liste de DPI au format HID++ (valeurs 16 bits big-endian, terminée par 0).
// Une valeur 0xE000 | pas signifie : "de la valeur précédente à la suivante, par ce pas".
std::vector<DpiRange> parseDpiList(const std::vector<uint8_t>& bytes);
