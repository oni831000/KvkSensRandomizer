#include "Hidpp20.h"

#include <chrono>
#include <cstdio>

namespace hidpp {

const char* errorName(uint8_t code) {
    switch (code) {
        case 0x01: return "Unknown";
        case 0x02: return "InvalidArgument";
        case 0x03: return "OutOfRange";
        case 0x04: return "HardwareError";
        case 0x05: return "LogitechInternal";
        case 0x06: return "InvalidFeatureIndex";
        case 0x07: return "InvalidFunctionId";
        case 0x08: return "Busy";
        case 0x09: return "Unsupported";
        default:   return "?";
    }
}

Device::Device(std::shared_ptr<HidDevice> hid, uint8_t deviceIndex)
    : hid_(std::move(hid)), index_(deviceIndex) {}

std::optional<Params> Device::call(uint8_t featureIndex, uint8_t function,
                                   const std::vector<uint8_t>& params, int timeoutMs) {
    // 1) Construction de la trame
    std::vector<uint8_t> msg(20, 0);
    msg[0] = REPORT_LONG;
    msg[1] = index_;
    msg[2] = featureIndex;
    msg[3] = static_cast<uint8_t>((function << 4) | SOFTWARE_ID);
    for (size_t i = 0; i < params.size() && i < 16; ++i) msg[4 + i] = params[i];

    hid_->flush();  // on jette les vieilles réponses/notifications
    if (g_verbose) logMsg("  -> %s\n", toHex(msg.data(), msg.size()).c_str());
    if (!hid_->write(msg)) return std::nullopt;

    // 2) Attente de LA réponse qui correspond à notre requête.
    //    On peut recevoir d'autres messages entre-temps (notifications de batterie...).
    using clock = std::chrono::steady_clock;
    auto deadline = clock::now() + std::chrono::milliseconds(timeoutMs);
    std::vector<uint8_t> rep;

    while (clock::now() < deadline) {
        auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - clock::now()).count();
        int n = hid_->read(rep, (int)(left > 0 ? left : 1));
        if (n <= 0) continue;
        if (g_verbose) logMsg("  <- %s\n", toHex(rep.data(), rep.size()).c_str());
        if (n < 7) continue;
        if (rep[0] != REPORT_LONG && rep[0] != REPORT_SHORT) continue;
        if (rep[1] != index_) continue;

        // Erreur HID++ 2.0 : FF <featIdx> <fn|swid> <code>
        if (rep[2] == 0xFF && rep[3] == msg[2] && rep[4] == msg[3]) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "HID++ error 0x%02X (%s)", rep[5], errorName(rep[5]));
            throw Error(rep[5], buf);
        }
        // Erreur HID++ 1.0 (renvoyée par le récepteur) : 8F <featIdx> <fn|swid> <code>
        if (rep[2] == 0x8F && rep[3] == msg[2] && rep[4] == msg[3]) {
            throw Error(rep[5], "HID++ 1.0 error (device missing or asleep?)");
        }
        // Réponse normale : mêmes octets 2 et 3 que la requête
        if (rep[2] == msg[2] && rep[3] == msg[3]) {
            Params p{};
            for (size_t i = 0; i < 16 && 4 + i < rep.size(); ++i) p[i] = rep[4 + i];
            return p;
        }
    }
    return std::nullopt;  // timeout
}

std::optional<std::pair<int, int>> Device::ping(int timeoutMs) {
    // IRoot (index 0), fonction 1 = getProtocolVersion(0, 0, pingData)
    try {
        auto r = call(0x00, 0x01, {0x00, 0x00, 0x5A}, timeoutMs);
        if (!r) return std::nullopt;
        return std::make_pair((int)(*r)[0], (int)(*r)[1]);
    } catch (const Error&) {
        return std::nullopt;
    }
}

std::optional<uint8_t> Device::featureIndex(uint16_t featureId) {
    if (featureId == FEAT_ROOT) return uint8_t{0};  // IRoot est toujours à l'index 0
    auto it = featureCache_.find(featureId);
    if (it != featureCache_.end()) return it->second;

    // IRoot (index 0), fonction 0 = getFeature(idHaut, idBas) -> [index, type, version]
    std::optional<uint8_t> result;
    auto r = call(0x00, 0x00, {static_cast<uint8_t>(featureId >> 8), static_cast<uint8_t>(featureId & 0xFF)});
    if (r && (*r)[0] != 0) result = (*r)[0];  // index 0 = feature absente
    featureCache_[featureId] = result;
    return result;
}

std::string Device::deviceName() {
    try {
        auto idx = featureIndex(FEAT_DEVICE_NAME);
        if (!idx) return {};
        // fn 0 = getDeviceNameCount -> [longueur]
        auto c = call(*idx, 0x00);
        if (!c) return {};
        int len = (*c)[0];
        std::string name;
        // fn 1 = getDeviceName(offset) -> jusqu'à 16 caractères
        while ((int)name.size() < len) {
            auto part = call(*idx, 0x01, {static_cast<uint8_t>(name.size())});
            if (!part) break;
            for (uint8_t ch : *part) {
                if ((int)name.size() >= len || ch == 0) break;
                name += static_cast<char>(ch);
            }
        }
        return name;
    } catch (const Error&) {
        return {};
    }
}

}  // namespace hidpp
