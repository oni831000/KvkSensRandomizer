// PulsarXs1Backend.h — souris Pulsar à protocole "XS-1" (X2A v3, X3, X2H mini, dongles 8K).
//
// Protocole repris d'OpenMouse (OpenMouse-Project/mouse-protocol, AGPL-3.0) :
//   src/pulsar/index.ts                  -> constantes, checksum
//   src/drivers/pulsar/pulsar-xs1-hid.ts -> commandes et offsets
//
// Ce protocole n'utilise PAS de rapports d'entrée/sortie comme HID++, mais des
// FEATURE REPORTS de 64 octets sans Report ID (ID 0) :
//
//   octet  0      0x00 (Report ID)
//   octets 1..n   commande, ex. 05 82 05 = "lire le DPI"
//   octets 62-63  checksum = somme des octets 0..61, sur 16 bits, little-endian
//
// Lecture : on envoie la commande (HidD_SetFeature), on attend ~25 ms, puis
// on lit la réponse (HidD_GetFeature). Écriture : on envoie seulement.
//
// Collection HID visée : Usage Page 0xFFFF, Usage 0x01, VID 0x3710.
#pragma once

#include "../../core/IMouseBackend.h"
#include "../../hid/HidDevice.h"

#include <memory>
#include <vector>

class PulsarXs1Backend : public IMouseBackend {
public:
    explicit PulsarXs1Backend(std::shared_ptr<HidDevice> hid);

    std::string brand() const override { return "Pulsar"; }
    std::string name() const override;
    std::string description() const override;

    DpiState getDpi() override;
    std::vector<DpiRange> supportedDpi() override;
    bool supportsSeparateY() override { return false; }  // le firmware écrit X et Y identiques
    void setDpi(int x, std::optional<int> y) override;

    std::optional<int> batteryPercent() override;

    // Échange brut (public pour pouvoir tester d'autres commandes).
    std::vector<uint8_t> query(const std::vector<uint8_t>& command);
    void send(const std::vector<uint8_t>& command);

private:
    std::vector<uint8_t> buildPacket(const std::vector<uint8_t>& command) const;
    std::shared_ptr<HidDevice> hid_;
};

void detectPulsar(std::vector<std::unique_ptr<IMouseBackend>>& out);
