// Hidpp20.h — transport du protocole Logitech HID++ 2.0.
//
// Format d'un message "long" (20 octets) :
//
//   [0]  Report ID      0x11 (long) — 0x10 = court (7 octets), 0x12 = très long
//   [1]  Device index   0xFF = périphérique direct (USB filaire)
//                       0x01..0x06 = périphérique appairé au récepteur sans fil
//   [2]  Feature index  index de la "feature" SUR CETTE SOURIS (varie selon le modèle)
//   [3]  (fonction << 4) | software ID
//   [4..19] paramètres (16 octets)
//
// Réponse d'erreur HID++ 2.0 :  [2]=0xFF  [3]=feature index  [4]=fn|swid  [5]=code d'erreur
//
// La feature 0x0000 (IRoot) est TOUJOURS à l'index 0. Sa fonction getFeature
// permet de trouver l'index des autres features à partir de leur ID (ex : 0x2201).
//
// Références : Solaar (logitech_receiver/base.py), noyau Linux
// (drivers/hid/hid-logitech-hidpp.c), libratbag (src/hidpp20.c).
#pragma once

#include "../../core/Verbose.h"
#include "../../hid/HidDevice.h"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

namespace hidpp {

constexpr uint8_t REPORT_SHORT = 0x10;
constexpr uint8_t REPORT_LONG = 0x11;
constexpr uint8_t DEVICE_DIRECT = 0xFF;
constexpr uint8_t SOFTWARE_ID = 0x0B;  // 4 bits, au choix (bit 3 à 1 pour se distinguer des notifications)

// IDs des features utilisées ici
constexpr uint16_t FEAT_ROOT = 0x0000;
constexpr uint16_t FEAT_DEVICE_NAME = 0x0005;
constexpr uint16_t FEAT_ADJUSTABLE_DPI = 0x2201;
constexpr uint16_t FEAT_EXTENDED_DPI = 0x2202;
constexpr uint16_t FEAT_ONBOARD_PROFILES = 0x8100;

using Params = std::array<uint8_t, 16>;

struct Error : std::runtime_error {
    uint8_t code;
    Error(uint8_t c, const std::string& msg) : std::runtime_error(msg), code(c) {}
};

// Option --verbose (définie dans core/Verbose.h).
using ::g_verbose;

class Device {
public:
    Device(std::shared_ptr<HidDevice> hid, uint8_t deviceIndex);

    // Appelle la fonction `function` de la feature située à `featureIndex`.
    // Retourne les 16 octets de paramètres de la réponse, ou nullopt si timeout.
    // Lève hidpp::Error si la souris répond par une erreur.
    std::optional<Params> call(uint8_t featureIndex, uint8_t function,
                               const std::vector<uint8_t>& params = {}, int timeoutMs = 2000);

    // IRoot.getProtocolVersion : sert aussi de "ping". Retourne {major, minor}.
    std::optional<std::pair<int, int>> ping(int timeoutMs = 500);

    // IRoot.getFeature : index de la feature, ou nullopt si la souris ne l'a pas.
    std::optional<uint8_t> featureIndex(uint16_t featureId);

    std::string deviceName();  // via la feature 0x0005, chaîne vide si indisponible

    uint8_t index() const { return index_; }
    HidDevice& hid() { return *hid_; }

private:
    std::shared_ptr<HidDevice> hid_;
    uint8_t index_;
    std::map<uint16_t, std::optional<uint8_t>> featureCache_;
};

const char* errorName(uint8_t code);

}  // namespace hidpp
