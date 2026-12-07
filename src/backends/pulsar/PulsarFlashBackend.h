// PulsarFlashBackend.h — souris Pulsar à protocole "report 8" (gamme CrazyLight :
// X2N / X2 / X2H / Xlite / X3 CrazyLight, et souris "Nordic" sur récepteur 4K).
//
// Protocole repris d'OpenMouse (OpenMouse-Project/mouse-protocol, AGPL-3.0) :
//   src/pulsar/index.ts                -> constantes, adresses mémoire, encodage du DPI
//   src/drivers/pulsar/pulsar-hid.ts   -> transport, séquences de lecture/écriture
//
// Ici, pas de "features" comme chez Logitech : on lit et on écrit directement
// dans la MÉMOIRE de configuration de la souris (la "flash"), à des adresses fixes.
//
// Paquet (rapport de sortie 0x08, 16 octets après le Report ID) :
//   [0] commande  [1] statut (0 = OK dans la réponse)  [2-3] adresse (big-endian)
//   [4] longueur  [5..14] données (10 octets max)        [15] checksum
//   checksum = 0x55 - (0x08 + somme des octets 0..14)
//
// Séquence pour changer le DPI :
//   1. commande 0x03 "device online" = 1     -> le PC prend la main
//   2. lire 0x0004 (2 octets)               -> numéro du palier DPI actif
//   3. écrire 4 octets à 0x000C + palier*4  -> nouvelle valeur du palier
//   4. relire pour vérifier
//   5. commande 0x03 = 0                    -> on rend la main
#pragma once

#include "../../core/IMouseBackend.h"
#include "../../hid/HidDevice.h"

#include <memory>
#include <vector>

class PulsarFlashBackend : public IMouseBackend {
public:
    PulsarFlashBackend(std::shared_ptr<HidDevice> hid, int cid, int mid, int type);

    std::string brand() const override { return "Pulsar"; }
    std::string name() const override;
    std::string description() const override;

    DpiState getDpi() override;
    std::vector<DpiRange> supportedDpi() override;
    bool supportsSeparateY() override { return false; }
    void setDpi(int x, std::optional<int> y) override;
    std::optional<int> batteryPercent() override;

    // Envoie un paquet et attend la réponse de la même commande.
    // Le résultat est indexé comme dans OpenMouse : [0] = commande, [1] = statut...
    static std::vector<uint8_t> exchange(HidDevice& hid, std::vector<uint8_t> packet);

private:
    bool usesVgnEncoding() const;  // récepteurs VID 0x3554 : encodage du DPI différent
    void setDeviceOnline(bool enabled);
    std::vector<uint8_t> readFlash(int address, int length);
    void writeFlash(int address, const std::vector<uint8_t>& data);
    int currentStage();

    template <typename F>
    auto withDeviceControl(F&& operation) -> decltype(operation());

    std::shared_ptr<HidDevice> hid_;
    int cid_, mid_, type_;
};

void detectPulsarFlash(std::vector<std::unique_ptr<IMouseBackend>>& out);

// Encodage du DPI sur 4 octets : [valeur, valeur, drapeaux, checksum].
std::vector<uint8_t> pulsarEncodeDpi(int dpi);
std::optional<int> pulsarDecodeDpi(const std::vector<uint8_t>& d);
std::vector<uint8_t> pulsarVgnEncodeDpi(int dpi);
std::optional<int> pulsarVgnDecodeDpi(const std::vector<uint8_t>& d);
