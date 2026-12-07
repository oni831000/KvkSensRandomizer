#include "PulsarFlashBackend.h"

#include "../../core/Verbose.h"
#include "PulsarModelNames.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>  // Sleep, GetTickCount64

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

constexpr uint16_t VID_PULSAR = 0x3710;
constexpr uint16_t VID_VGN = 0x3554;  // récepteur Pulsar 4K "Nordic" (partagé avec VGN)
constexpr uint8_t REPORT_ID = 0x08;
constexpr size_t PACKET_LENGTH = 16;
constexpr size_t REPORT_LENGTH = PACKET_LENGTH + 1;  // + Report ID

// Commandes
constexpr uint8_t CMD_IDENTIFY = 0x01;   // "encryptionData" : renvoie CID / MID / type
constexpr uint8_t CMD_ONLINE = 0x03;     // prise de contrôle par le PC
constexpr uint8_t CMD_BATTERY = 0x04;
constexpr uint8_t CMD_WRITE_FLASH = 0x07;
constexpr uint8_t CMD_READ_FLASH = 0x08;

// Adresses dans la mémoire de configuration
constexpr int FLASH_CURRENT_DPI = 4;   // numéro du palier actif
constexpr int FLASH_DPI_VALUES = 12;   // 8 paliers de 4 octets

bool isNordicPid(uint16_t pid) { return pid == 0xF507 || pid == 0xF508 || pid == 0xF509; }

uint8_t checksum(const std::vector<uint8_t>& p) {
    unsigned sum = REPORT_ID;
    for (size_t i = 0; i + 1 < p.size(); ++i) sum += p[i];
    return static_cast<uint8_t>((0x55 - (sum & 0xFF)) & 0xFF);
}

std::vector<uint8_t> newPacket(uint8_t command) {
    std::vector<uint8_t> p(PACKET_LENGTH, 0);
    p[0] = command;
    return p;
}

void checkStatus(const std::vector<uint8_t>& r, const char* what) {
    if (r.size() < 2 || r[1] != 0) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "the mouse refused: %s (status %d)", what, r.size() > 1 ? r[1] : -1);
        throw std::runtime_error(buf);
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// Encodage du DPI (cf. src/pulsar/index.ts)
// ---------------------------------------------------------------------------
static uint8_t dataChecksum(const std::vector<uint8_t>& d, size_t n) {
    unsigned sum = 0;
    for (size_t i = 0; i < n; ++i) sum += d[i];
    return static_cast<uint8_t>((0x55 - (sum & 0xFF)) & 0xFF);
}

// Souris VID 0x3710 : pas de 10 jusqu'à 10 000, puis plages "étendues" signalées par des drapeaux.
std::vector<uint8_t> pulsarEncodeDpi(int dpi) {
    int raw, ex;
    if (dpi >= 30100) { raw = (dpi / 2 - 10050) / 50; ex = 0x33; }
    else if (dpi >= 10050) { raw = (dpi - 10050) / 50; ex = 0x22; }
    else { raw = dpi / 10 - 1; ex = 0; }
    int high = raw >> 8;
    std::vector<uint8_t> r(4);
    r[0] = static_cast<uint8_t>(raw & 0xFF);
    r[1] = r[0];
    r[2] = static_cast<uint8_t>(((high << 2) | (high << 6) | ex | (ex << 4)) & 0xFF);
    r[3] = dataChecksum(r, 3);
    return r;
}

std::optional<int> pulsarDecodeDpi(const std::vector<uint8_t>& d) {
    if (d.size() < 4) return std::nullopt;
    if (d[0] != d[1] || ((d[0] + d[1] + d[2] + d[3]) & 0xFF) != 0x55) return std::nullopt;
    int raw = d[0] + (((d[2] & 0x0C) >> 2) << 8);
    int dpi = (raw + 1) * 10;
    if (d[2] & 0x02) dpi = dpi * 5 + 10000;
    if (d[2] & 0x01) dpi *= 2;
    return dpi;
}

// Récepteurs VID 0x3554 : pas de 50 de 50 à 26 000, sans drapeaux.
std::vector<uint8_t> pulsarVgnEncodeDpi(int dpi) {
    int e = dpi / 50 - 1;
    uint8_t low = static_cast<uint8_t>(e & 0xFF);
    int high = (e >> 8) & 0x03;
    uint8_t flags = static_cast<uint8_t>((high << 2) | (high << 6));
    return {low, low, flags, static_cast<uint8_t>((0x55 - low - low - flags) & 0xFF)};
}

std::optional<int> pulsarVgnDecodeDpi(const std::vector<uint8_t>& d) {
    if (d.size() < 4) return std::nullopt;
    if (d[0] != d[1] || ((d[0] + d[1] + d[2] + d[3]) & 0xFF) != 0x55) return std::nullopt;
    return ((((d[2] >> 2) & 0x03) << 8) + d[0] + 1) * 50;
}

// ---------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------
std::vector<uint8_t> PulsarFlashBackend::exchange(HidDevice& hid, std::vector<uint8_t> packet) {
    packet[15] = checksum(packet);
    std::vector<uint8_t> report;
    report.push_back(REPORT_ID);
    report.insert(report.end(), packet.begin(), packet.end());

    hid.flush();
    if (g_verbose) logMsg("  -> %s\n", toHex(report.data(), report.size()).c_str());
    if (!hid.write(report)) throw std::runtime_error("could not write report 0x08");

    // On attend la réponse : rapport 0x08 dont le 1er octet = notre commande.
    ULONGLONG deadline = GetTickCount64() + 1200;
    std::vector<uint8_t> in;
    while (GetTickCount64() < deadline) {
        int n = hid.read(in, static_cast<int>(deadline - GetTickCount64()));
        if (n <= 0) continue;
        if (g_verbose) logMsg("  <- %s\n", toHex(in.data(), in.size()).c_str());
        if (n >= 2 && in[0] == REPORT_ID && in[1] == packet[0])
            return std::vector<uint8_t>(in.begin() + 1, in.end());  // on retire le Report ID
    }
    char buf[96];
    std::snprintf(buf, sizeof(buf), "no answer to command 0x%02X", packet[0]);
    throw std::runtime_error(buf);
}

PulsarFlashBackend::PulsarFlashBackend(std::shared_ptr<HidDevice> hid, int cid, int mid, int type)
    : hid_(std::move(hid)), cid_(cid), mid_(mid), type_(type) {}

bool PulsarFlashBackend::usesVgnEncoding() const { return hid_->info().vendorId == VID_VGN; }

std::string PulsarFlashBackend::name() const {
    if (!usesVgnEncoding()) {
        uint16_t key = static_cast<uint16_t>((cid_ << 8) | mid_);
        for (const auto& m : PULSAR_MODEL_NAMES)
            if (m.key == key) return m.name;
    } else if (cid_ == 6) {
        for (const auto& m : PULSAR_NORDIC_MODEL_NAMES)
            if (m.key == mid_) return m.name;
    }
    std::string p = narrow(hid_->info().product);
    return p.empty() ? "Pulsar mouse" : p;
}

std::string PulsarFlashBackend::description() const {
    char buf[200];
    const auto& i = hid_->info();
    bool wired = type_ == 2 || type_ == 3;
    std::snprintf(buf, sizeof(buf), "report 8 protocol, %s, CID 0x%02X MID 0x%02X (VID %04X PID %04X)",
                  wired ? "wired" : "wireless", cid_, mid_, i.vendorId, i.productId);
    return buf;
}

void PulsarFlashBackend::setDeviceOnline(bool enabled) {
    std::vector<uint8_t> r;
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto p = newPacket(CMD_ONLINE);
        p[5] = enabled ? 1 : 0;
        r = exchange(*hid_, p);
        checkStatus(r, enabled ? "host control start" : "host control end");
        if (r[9] != 1) break;  // 1 = récepteur occupé, on réessaie
        Sleep(10);
    }
    if (r.size() > 9 && r[9] == 1) throw std::runtime_error("the receiver stays busy");
    if (enabled && r[5] != 1)
        throw std::runtime_error("the mouse is offline: move it or click, then retry");
}

template <typename F>
auto PulsarFlashBackend::withDeviceControl(F&& operation) -> decltype(operation()) {
    setDeviceOnline(true);
    try {
        auto result = operation();
        try { setDeviceOnline(false); } catch (...) {}
        return result;
    } catch (...) {
        try { setDeviceOnline(false); } catch (...) {}
        throw;
    }
}

std::vector<uint8_t> PulsarFlashBackend::readFlash(int address, int length) {
    std::vector<uint8_t> result;
    for (int offset = 0; offset < length; offset += 10) {
        int count = std::min(10, length - offset);
        auto p = newPacket(CMD_READ_FLASH);
        int a = address + offset;
        p[2] = static_cast<uint8_t>(a >> 8);
        p[3] = static_cast<uint8_t>(a & 0xFF);
        p[4] = static_cast<uint8_t>(count);
        auto r = exchange(*hid_, p);
        checkStatus(r, "configuration read");
        result.insert(result.end(), r.begin() + 5, r.begin() + 5 + count);
    }
    return result;
}

void PulsarFlashBackend::writeFlash(int address, const std::vector<uint8_t>& data) {
    for (size_t offset = 0; offset < data.size(); offset += 10) {
        size_t count = std::min<size_t>(10, data.size() - offset);
        auto p = newPacket(CMD_WRITE_FLASH);
        int a = address + static_cast<int>(offset);
        p[2] = static_cast<uint8_t>(a >> 8);
        p[3] = static_cast<uint8_t>(a & 0xFF);
        p[4] = static_cast<uint8_t>(count);
        for (size_t i = 0; i < count; ++i) p[5 + i] = data[offset + i];
        checkStatus(exchange(*hid_, p), "configuration write");
    }
}

int PulsarFlashBackend::currentStage() {
    int stage = readFlash(FLASH_CURRENT_DPI, 2)[0];
    return stage > 7 ? 7 : stage;
}

DpiState PulsarFlashBackend::getDpi() {
    return withDeviceControl([&] {
        int address = FLASH_DPI_VALUES + currentStage() * 4;
        auto raw = readFlash(address, 4);
        auto dpi = usesVgnEncoding() ? pulsarVgnDecodeDpi(raw) : pulsarDecodeDpi(raw);
        if (!dpi) throw std::runtime_error("unreadable DPI value (" + toHex(raw.data(), raw.size()) + ")");
        DpiState s;
        s.x = *dpi;
        return s;
    });
}

std::vector<DpiRange> PulsarFlashBackend::supportedDpi() {
    if (usesVgnEncoding()) return {{50, 26000, 50}};
    return {{10, 10000, 10}, {10050, 30000, 50}, {30100, 32000, 100}};
}

void PulsarFlashBackend::setDpi(int x, std::optional<int> /*y*/) {
    withDeviceControl([&] {
        int address = FLASH_DPI_VALUES + currentStage() * 4;
        writeFlash(address, usesVgnEncoding() ? pulsarVgnEncodeDpi(x) : pulsarEncodeDpi(x));
        auto raw = readFlash(address, 4);
        auto confirmed = usesVgnEncoding() ? pulsarVgnDecodeDpi(raw) : pulsarDecodeDpi(raw);
        if (!confirmed || *confirmed != x) throw std::runtime_error("the mouse kept its previous DPI");
        return 0;
    });
}

std::optional<int> PulsarFlashBackend::batteryPercent() {
    try {
        return withDeviceControl([&]() -> std::optional<int> {
            auto r = exchange(*hid_, newPacket(CMD_BATTERY));
            if (r[1] == 0 && r[5] <= 100) return r[5];
            return std::nullopt;
        });
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// ---------------------------------------------------------------------------
// Détection
// ---------------------------------------------------------------------------
void detectPulsarFlash(std::vector<std::unique_ptr<IMouseBackend>>& out) {
    for (const auto& info : enumerateHidDevices()) {
        bool vendorOk = info.vendorId == VID_PULSAR || (info.vendorId == VID_VGN && isNordicPid(info.productId));
        if (!vendorOk) continue;
        // Collection de configuration : rapports d'entrée et de sortie de 17 octets (ID 0x08 + 16).
        if (info.inputReportLength != REPORT_LENGTH || info.outputReportLength != REPORT_LENGTH) continue;

        auto hid = std::make_shared<HidDevice>(info);
        if (!hid->open()) {
            if (g_verbose) logMsg("[pulsar] cannot open %s\n", narrow(info.path).c_str());
            continue;
        }
        try {
            // Identification : défi de 8 octets (les 4 derniers à 0) -> CID, MID, type de connexion.
            auto p = newPacket(CMD_IDENTIFY);
            p[4] = 8;
            for (int i = 0; i < 4; ++i) p[5 + i] = static_cast<uint8_t>(std::rand() & 0xFF);
            auto r = PulsarFlashBackend::exchange(*hid, p);
            checkStatus(r, "identification");
            out.push_back(std::make_unique<PulsarFlashBackend>(hid, r[9], r[10], r[11]));
        } catch (const std::exception& e) {
            if (g_verbose) logMsg("[pulsar] %s: %s\n", narrow(info.path).c_str(), e.what());
        }
    }
}
