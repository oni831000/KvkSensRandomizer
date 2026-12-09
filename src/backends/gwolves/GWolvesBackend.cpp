#include "GWolvesBackend.h"

#include "../../core/Verbose.h"
#include "../pulsar/PulsarFlashBackend.h"  // même transport "report 8" et même encodage du DPI que XVI:0

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>  // Sleep

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>

namespace {

constexpr uint16_t VID_GWOLVES = 0x33E4;

const GWolvesProduct* findProduct(uint16_t pid) {
    for (const auto& p : GWOLVES_PRODUCTS)
        if (p.pid == pid) return &p;
    return nullptr;
}

const char* protocolName(GWolvesProtocol p) {
    switch (p) {
        case GWolvesProtocol::Xvi0: return "XVI:0";
        case GWolvesProtocol::Xvi1: return "XVI:1";
        default: return "XVI:1 new";
    }
}

std::string describe(const HidDeviceInfo& i, const GWolvesProduct& p) {
    char buf[200];
    std::snprintf(buf, sizeof(buf), "%s protocol, %s%s (VID %04X PID %04X)", protocolName(p.protocol),
                  p.wireless ? "wireless" : "wired", p.verified ? "" : ", untested model", i.vendorId, i.productId);
    return buf;
}

// ---------------------------------------------------------------------------
// XVI:0 : paquets "report 8" (voir PulsarFlashBackend pour le format)
// ---------------------------------------------------------------------------
constexpr uint8_t CMD_HANDSHAKE = 0x01;
constexpr uint8_t CMD_BATTERY = 0x04;
constexpr uint8_t CMD_WRITE = 0x07;
constexpr uint8_t CMD_READ = 0x08;
constexpr int ADDR_STAGE_COUNT = 0x02;   // [valeur, 0x55 - valeur]
constexpr int ADDR_ACTIVE_STAGE = 0x04;  // [valeur, 0x55 - valeur]
constexpr int ADDR_DPI_STAGES = 0x0C;    // 4 octets par palier

std::vector<uint8_t> newPacket(uint8_t command) {
    std::vector<uint8_t> p(16, 0);
    p[0] = command;
    return p;
}

void checkOk(const std::vector<uint8_t>& r, const char* what) {
    if (r.size() < 2 || r[1] != 0) throw std::runtime_error(std::string("the mouse refused: ") + what);
}

// Valeur stockée avec son complément : [v, 0x55 - v]. nullopt si incohérente.
std::optional<int> scalar(const std::vector<uint8_t>& pair) {
    if (pair.size() < 2 || ((pair[0] + pair[1]) & 0xFF) != 0x55) return std::nullopt;
    return pair[0];
}

// ---------------------------------------------------------------------------
// XVI:1 : trames de 64 octets
// ---------------------------------------------------------------------------
constexpr size_t XVI_PACKET = 64;
constexpr uint8_t XVI_STATUS_OK = 0xA1;
constexpr uint8_t XVI_STATUS_ASLEEP = 0x02;
constexpr uint8_t XVI_STATUS_RECEIVER_ONLY = 0xA0;
constexpr uint8_t XVI_PROFILE = 1;  // le pilote officiel n'utilise que le profil 1
constexpr int XVI_MAX_STAGES = 7;

// Trame : [0, 0, 2, longueur, classe, commande, données...]
std::vector<uint8_t> xviFrame(uint8_t length, uint8_t commandClass, uint8_t command,
                              const std::vector<uint8_t>& data = {}) {
    std::vector<uint8_t> p(XVI_PACKET, 0);
    p[2] = 2;
    p[3] = length;
    p[4] = commandClass;
    p[5] = command;
    for (size_t i = 0; i < data.size() && 6 + i < XVI_PACKET; ++i) p[6 + i] = data[i];
    return p;
}

// Ancien format, encore utilisé pour la batterie des XVI:1 : [0, longueur, commande, sans fil, données...]
std::vector<uint8_t> xviLegacy(uint8_t length, uint8_t command, bool wireless) {
    std::vector<uint8_t> p(XVI_PACKET, 0);
    p[1] = length;
    p[2] = command;
    p[3] = wireless ? 1 : 0;
    return p;
}

int word(const std::vector<uint8_t>& r, size_t i) {
    return i + 1 < r.size() ? (r[i] << 8) | r[i + 1] : 0;
}

}  // namespace

// ===========================================================================
// XVI:0
// ===========================================================================
GWolvesXvi0Backend::GWolvesXvi0Backend(std::shared_ptr<HidDevice> hid, const GWolvesProduct& product, std::string model)
    : hid_(std::move(hid)), product_(product), model_(std::move(model)) {}

std::string GWolvesXvi0Backend::description() const { return describe(hid_->info(), product_); }

std::vector<uint8_t> GWolvesXvi0Backend::readFlash(int address, int length) {
    std::vector<uint8_t> result;
    for (int offset = 0; offset < length; offset += 10) {
        int count = std::min(10, length - offset);
        auto p = newPacket(CMD_READ);
        p[2] = static_cast<uint8_t>((address + offset) >> 8);
        p[3] = static_cast<uint8_t>((address + offset) & 0xFF);
        p[4] = static_cast<uint8_t>(count);
        auto r = PulsarFlashBackend::exchange(*hid_, p);
        checkOk(r, "configuration read");
        result.insert(result.end(), r.begin() + 5, r.begin() + 5 + count);
    }
    return result;
}

void GWolvesXvi0Backend::writeFlash(int address, const std::vector<uint8_t>& data) {
    auto p = newPacket(CMD_WRITE);
    p[2] = static_cast<uint8_t>(address >> 8);
    p[3] = static_cast<uint8_t>(address & 0xFF);
    p[4] = static_cast<uint8_t>(data.size());
    for (size_t i = 0; i < data.size() && i < 10; ++i) p[5 + i] = data[i];
    checkOk(PulsarFlashBackend::exchange(*hid_, p), "configuration write");
}

int GWolvesXvi0Backend::activeStageAddress() {
    int count = scalar(readFlash(ADDR_STAGE_COUNT, 2)).value_or(1);
    count = std::clamp(count, 1, 8);
    int active = scalar(readFlash(ADDR_ACTIVE_STAGE, 2)).value_or(0);
    active = std::clamp(active, 0, count - 1);
    return ADDR_DPI_STAGES + active * 4;
}

DpiState GWolvesXvi0Backend::getDpi() {
    auto raw = readFlash(activeStageAddress(), 4);
    auto dpi = pulsarVgnDecodeDpi(raw);  // [v, v, drapeaux, checksum], pas de 50
    if (!dpi) throw std::runtime_error("unreadable DPI value (" + toHex(raw.data(), raw.size()) + ")");
    DpiState s;
    s.x = *dpi;
    return s;
}

void GWolvesXvi0Backend::setDpi(int x, std::optional<int> /*y*/) {
    int address = activeStageAddress();
    writeFlash(address, pulsarVgnEncodeDpi(x));
    auto confirmed = pulsarVgnDecodeDpi(readFlash(address, 4));
    if (!confirmed || *confirmed != x) throw std::runtime_error("the mouse kept its previous DPI");
}

std::optional<int> GWolvesXvi0Backend::batteryPercent() {
    try {
        auto r = PulsarFlashBackend::exchange(*hid_, newPacket(CMD_BATTERY));
        if (r.size() > 5 && r[1] == 0 && r[5] <= 100) return r[5];
    } catch (const std::exception&) {}
    return std::nullopt;
}

// ===========================================================================
// XVI:1 (ancien et nouveau protocole)
// ===========================================================================
GWolvesXviBackend::GWolvesXviBackend(std::shared_ptr<HidDevice> hid, const GWolvesProduct& product)
    : hid_(std::move(hid)), product_(product) {}

std::string GWolvesXviBackend::description() const { return describe(hid_->info(), product_); }

std::vector<DpiRange> GWolvesXviBackend::supportedDpi() {
    // Limites du pilote OpenMouse : 26 000 sur l'ancien protocole, 30 000 sur le nouveau.
    return {{50, product_.protocol == GWolvesProtocol::Xvi1New ? 30000 : 26000, 50}};
}

std::vector<uint8_t> GWolvesXviBackend::transact(const std::vector<uint8_t>& request) {
    // Trame : commande à l'octet 5. Ancien format : longueur à l'octet 1, commande à l'octet 2.
    const size_t echoAt = request[1] == 0 ? 5 : 2;
    std::vector<uint8_t> report;
    report.push_back(0x00);  // Report ID 0 (feature report "sans numéro")
    report.insert(report.end(), request.begin(), request.end());

    bool receiverOnly = false;
    for (int send = 0; send < 5; ++send) {
        if (g_verbose) logMsg("  -> %s\n", toHex(request.data(), 16).c_str());
        if (!hid_->setFeature(report)) throw std::runtime_error("HidD_SetFeature failed");
        for (int poll = 0; poll < 30; ++poll) {
            Sleep(20);
            std::vector<uint8_t> reply{0x00};
            if (!hid_->getFeature(reply)) continue;
            // On retire l'octet de Report ID pour que reply[k] corresponde à request[k].
            reply.erase(reply.begin());
            if (reply.size() <= echoAt || reply[echoAt] != request[echoAt]) continue;
            if (g_verbose) logMsg("  <- %s\n", toHex(reply.data(), 16).c_str());
            receiverOnly = reply[0] == XVI_STATUS_RECEIVER_ONLY;
            if (reply[0] == XVI_STATUS_OK) return reply;
            if (reply[0] == XVI_STATUS_ASLEEP)
                throw std::runtime_error("the mouse is asleep or out of range: move it, then retry");
            if (reply[0] > XVI_STATUS_OK) break;
        }
    }
    if (receiverOnly) throw std::runtime_error("the mouse is asleep or out of range: move it, then retry");
    char buf[64];
    std::snprintf(buf, sizeof(buf), "no answer to command 0x%02X", request[echoAt]);
    throw std::runtime_error(buf);
}

GWolvesXviBackend::Stages GWolvesXviBackend::readStages() {
    Stages s;
    auto table = transact(xviFrame(10, 1, 0x81, {XVI_PROFILE, XVI_MAX_STAGES}));
    int count = std::min<int>(table.size() > 7 ? table[7] : 0, XVI_MAX_STAGES);
    for (int i = 0; i < count; ++i) s.xy.emplace_back(word(table, 8 + i * 4), word(table, 10 + i * 4));
    auto active = transact(xviFrame(2, 1, 0x82, {XVI_PROFILE}));
    s.active = std::clamp<int>(active.size() > 7 ? active[7] : 1, 1, std::max(count, 1));
    return s;
}

DpiState GWolvesXviBackend::getDpi() {
    Stages s = readStages();
    if (s.xy.empty()) throw std::runtime_error("the mouse reported no DPI stages");
    DpiState d;
    d.x = s.xy[s.active - 1].first;
    return d;
}

void GWolvesXviBackend::setDpi(int x, std::optional<int> /*y*/) {
    Stages s = readStages();
    if (s.xy.empty()) throw std::runtime_error("the mouse reported no DPI stages");
    s.xy[s.active - 1] = {x, x};  // on ne change que le palier actif, X et Y identiques

    std::vector<uint8_t> data{XVI_PROFILE, static_cast<uint8_t>(s.xy.size())};
    for (auto [sx, sy] : s.xy) {
        data.push_back(static_cast<uint8_t>(sx >> 8));
        data.push_back(static_cast<uint8_t>(sx & 0xFF));
        data.push_back(static_cast<uint8_t>(sy >> 8));
        data.push_back(static_cast<uint8_t>(sy & 0xFF));
    }
    transact(xviFrame(30, 1, 0x01, data));

    Stages after = readStages();
    if (after.xy.size() < s.xy.size() || after.xy[s.active - 1].first != x)
        throw std::runtime_error("the mouse kept its previous DPI");
}

std::optional<int> GWolvesXviBackend::batteryPercent() {
    try {
        if (product_.protocol == GWolvesProtocol::Xvi1New) {
            // [0, 0, 2, 2, 0, 131] -> [6] en charge, [7] pourcentage
            auto r = transact(xviFrame(2, 0, 131));
            if (r.size() > 7 && r[7] <= 100) return r[7];
        } else {
            // [0, 2, 0x8F, sans fil] -> [4] en charge, [5] pourcentage
            auto r = transact(xviLegacy(2, 0x8F, product_.wireless));
            if (r.size() > 5 && r[5] <= 100) return r[5];
        }
    } catch (const std::exception&) {}
    return std::nullopt;
}

// ===========================================================================
// Détection
// ===========================================================================
void detectGWolves(std::vector<std::unique_ptr<IMouseBackend>>& out) {
    std::set<std::wstring> claimed;  // un seul backend par collection ouverte
    std::set<uint16_t> xviDone;      // XVI:1 : une seule collection par souris

    for (const auto& info : enumerateHidDevices()) {
        if (info.vendorId != VID_GWOLVES) continue;
        const GWolvesProduct* product = findProduct(info.productId);
        if (!product) continue;

        if (product->protocol == GWolvesProtocol::Xvi0) {
            // Collection de configuration : rapports 0x08 de 16 octets (+ Report ID)
            if (info.usagePage != 0xFF02 || info.inputReportLength != 17 || info.outputReportLength != 17) continue;
            auto hid = std::make_shared<HidDevice>(info);
            if (!hid->open()) continue;
            try {
                std::string model = product->model;
                if (product->wireless) {
                    // Récepteur partagé : la poignée de main dit quelle souris est derrière.
                    auto p = newPacket(CMD_HANDSHAKE);
                    p[4] = 8;
                    for (int i = 0; i < 4; ++i) p[5 + i] = static_cast<uint8_t>(std::rand() & 0xFF);
                    auto r = PulsarFlashBackend::exchange(*hid, p);
                    int mid = r.size() > 10 ? (r[10] == 0 ? 2 : r[10]) : -1;
                    model = "8K receiver";
                    for (const auto& m : GWOLVES_RECEIVER_MODELS)
                        if (m.mid == mid) model = m.model;
                }
                auto mouse = std::make_unique<GWolvesXvi0Backend>(hid, *product, model);
                mouse->getDpi();  // vérifie que la souris répond
                out.push_back(std::move(mouse));
            } catch (const std::exception& e) {
                if (g_verbose) logMsg("[gwolves] %s: %s\n", narrow(info.path).c_str(), e.what());
            }
        } else {
            // XVI:1 : collection vendeur (0xFF00 ou 0xFFFF selon le modèle) avec des feature reports de 64 octets
            if (info.usagePage < 0xFF00 || info.featureReportLength < XVI_PACKET + 1 || xviDone.count(info.productId)) continue;
            auto hid = std::make_shared<HidDevice>(info);
            if (!hid->open()) continue;
            try {
                auto mouse = std::make_unique<GWolvesXviBackend>(hid, *product);
                mouse->getDpi();
                xviDone.insert(info.productId);
                out.push_back(std::move(mouse));
            } catch (const std::exception& e) {
                if (g_verbose) logMsg("[gwolves] %s: %s\n", narrow(info.path).c_str(), e.what());
            }
        }
    }
}
