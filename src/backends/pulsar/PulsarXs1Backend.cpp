#include "PulsarXs1Backend.h"

#include "../../core/Verbose.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>  // Sleep

#include <cstdio>
#include <stdexcept>

namespace {

constexpr uint16_t VID_PULSAR = 0x3710;
constexpr size_t PACKET_LENGTH = 64;
constexpr int ATTEMPTS = 5;
constexpr int DELAY_MS = 25;

// Offsets dans la réponse (Report ID 0 compris à l'index 0)
constexpr size_t DPI_X_OFFSET = 7;   // uint16 little-endian
constexpr size_t BATTERY_OFFSET = 6;

// Commandes (cf. pulsar-xs1-hid.ts)
const std::vector<uint8_t> Q_DPI = {0x05, 0x82, 0x05};
const std::vector<uint8_t> Q_BATTERY = {0x08, 0x81, 0x01};

std::vector<uint8_t> writeDpiCommand(int dpi) {
    uint8_t lo = static_cast<uint8_t>(dpi & 0xFF), hi = static_cast<uint8_t>(dpi >> 8);
    //        groupe sous-cmd longueur ?     ?     ?     X lo X hi Y lo Y hi
    return {0x05, 0x02, 0x05, 0x00, 0x00, 0x01, lo, hi, lo, hi};
}

bool isXs1Product(uint16_t pid) {
    switch (pid) {
        case 0x3404: case 0x3409: case 0x3410:   // souris en filaire
        case 0x5402: case 0x5403: case 0x5406:   // récepteurs sans fil
            return true;
        default:
            return false;
    }
}

const char* productName(uint16_t pid) {
    switch (pid) {
        case 0x3404: return "X2A v3";
        case 0x5402: return "X3 M";
        case 0x5403: return "8K Dongle";               // le nom de la souris appairée est inconnu
        case 0x5406: return "CrazyLight 8K Dongle";
        default:     return nullptr;
    }
}

bool isWireless(uint16_t pid) { return pid == 0x5402 || pid == 0x5403 || pid == 0x5406; }

uint16_t readU16LE(const std::vector<uint8_t>& d, size_t off) {
    if (off + 1 >= d.size()) return 0;
    return static_cast<uint16_t>(d[off] | (d[off + 1] << 8));
}

}  // namespace

PulsarXs1Backend::PulsarXs1Backend(std::shared_ptr<HidDevice> hid) : hid_(std::move(hid)) {}

std::string PulsarXs1Backend::name() const {
    const char* n = productName(hid_->info().productId);
    if (n) return n;
    std::string p = narrow(hid_->info().product);
    return p.empty() ? "XS-1 mouse" : p;
}

std::string PulsarXs1Backend::description() const {
    char buf[160];
    const auto& i = hid_->info();
    std::snprintf(buf, sizeof(buf), "XS-1 protocol (%u-byte feature reports), %s (VID %04X PID %04X)",
                  i.featureReportLength, isWireless(i.productId) ? "wireless" : "wired",
                  i.vendorId, i.productId);
    return buf;
}

// Paquet de 64 octets : [00][commande...][...0...][checksum lo][checksum hi]
std::vector<uint8_t> PulsarXs1Backend::buildPacket(const std::vector<uint8_t>& command) const {
    std::vector<uint8_t> p(PACKET_LENGTH, 0);
    for (size_t i = 0; i < command.size() && i + 1 < PACKET_LENGTH - 2; ++i) p[i + 1] = command[i];
    uint32_t sum = 0;
    for (size_t i = 0; i < PACKET_LENGTH - 2; ++i) sum += p[i];
    p[62] = static_cast<uint8_t>(sum & 0xFF);
    p[63] = static_cast<uint8_t>((sum >> 8) & 0xFF);
    return p;
}

// Windows : le buffer d'un feature report commence toujours par le Report ID.
//  - si FeatureReportByteLength == 64, le 0x00 du paquet sert de Report ID ;
//  - si c'est 65, on ajoute un 0x00 devant.
// À vérifier avec 'mousedpi dump' sur ta souris (colonne "feat").
void PulsarXs1Backend::send(const std::vector<uint8_t>& command) {
    std::vector<uint8_t> packet = buildPacket(command);
    if (hid_->info().featureReportLength > PACKET_LENGTH) packet.insert(packet.begin(), 0x00);
    if (g_verbose) logMsg("  -> %s\n", toHex(packet.data(), packet.size()).c_str());
    if (!hid_->setFeature(packet)) throw std::runtime_error("HidD_SetFeature failed");
}

std::vector<uint8_t> PulsarXs1Backend::query(const std::vector<uint8_t>& command) {
    for (int attempt = 0; attempt < ATTEMPTS; ++attempt) {
        try {
            send(command);
            Sleep(DELAY_MS);
            std::vector<uint8_t> reply{0x00};  // Report ID 0
            if (!hid_->getFeature(reply)) throw std::runtime_error("HidD_GetFeature failed");
            if (reply.size() > PACKET_LENGTH) reply.erase(reply.begin());  // retire le 0x00 ajouté
            if (g_verbose) logMsg("  <- %s\n", toHex(reply.data(), reply.size()).c_str());
            if (reply.size() == PACKET_LENGTH) return reply;
        } catch (const std::exception& e) {
            if (g_verbose) logMsg("  attempt %d: %s\n", attempt + 1, e.what());
        }
        Sleep(DELAY_MS);
    }
    throw std::runtime_error("no answer from the Pulsar mouse after 5 attempts");
}

DpiState PulsarXs1Backend::getDpi() {
    DpiState s;
    s.x = readU16LE(query(Q_DPI), DPI_X_OFFSET);
    return s;
}

std::vector<DpiRange> PulsarXs1Backend::supportedDpi() {
    return {{50, 26000, 50}};  // capteur XS-1 : 50 à 26 000 par pas de 50
}

void PulsarXs1Backend::setDpi(int x, std::optional<int> /*y*/) {
    send(writeDpiCommand(x));
    // Relecture : X (offset 7) et Y (offset 9) doivent valoir la nouvelle valeur.
    auto r = query(Q_DPI);
    int cx = readU16LE(r, DPI_X_OFFSET), cy = readU16LE(r, DPI_X_OFFSET + 2);
    if (cx != x || cy != x) throw std::runtime_error("the mouse kept its previous DPI");
}

std::optional<int> PulsarXs1Backend::batteryPercent() {
    try {
        auto r = query(Q_BATTERY);
        int v = r[BATTERY_OFFSET];
        if (v <= 100) return v;
    } catch (const std::exception&) {}
    return std::nullopt;
}

void detectPulsar(std::vector<std::unique_ptr<IMouseBackend>>& out) {
    auto all = enumerateHidDevices();
    // Un même PID (ex. dongle CrazyLight 8K 0x5406) peut parler l'autre protocole
    // Pulsar ("report 8") : dans ce cas, c'est PulsarFlashBackend qui s'en occupe.
    auto hasReport8 = [&](uint16_t pid) {
        for (const auto& i : all)
            if (i.vendorId == VID_PULSAR && i.productId == pid && i.inputReportLength == 17 && i.outputReportLength == 17)
                return true;
        return false;
    };
    for (const auto& info : all) {
        if (info.vendorId != VID_PULSAR || !isXs1Product(info.productId)) continue;
        if (hasReport8(info.productId)) continue;
        // Collection de configuration XS-1 : Usage Page 0xFFFF / Usage 0x01, avec feature reports.
        if (info.usagePage != 0xFFFF || info.usage != 0x0001 || info.featureReportLength < PACKET_LENGTH)
            continue;

        auto hid = std::make_shared<HidDevice>(info);
        if (!hid->open()) {
            if (g_verbose) logMsg("[pulsar] cannot open %s\n", narrow(info.path).c_str());
            continue;
        }
        auto mouse = std::make_unique<PulsarXs1Backend>(hid);
        try {
            mouse->getDpi();  // vérifie que la souris répond (souris sans fil endormie -> échec)
            out.push_back(std::move(mouse));
        } catch (const std::exception& e) {
            if (g_verbose) logMsg("[pulsar] %s: %s\n", narrow(info.path).c_str(), e.what());
        }
    }
}
