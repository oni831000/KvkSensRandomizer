#include "LogitechBackend.h"

#include <cstdio>
#include <stdexcept>

using hidpp::Params;

// ---------------------------------------------------------------------------
// Décodage d'une liste de DPI
// ---------------------------------------------------------------------------
std::vector<DpiRange> parseDpiList(const std::vector<uint8_t>& bytes) {
    std::vector<DpiRange> ranges;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        int v = (bytes[i] << 8) | bytes[i + 1];  // big-endian
        if (v == 0) break;                       // fin de liste

        if ((v >> 13) == 0b111) {
            // Jeton "pas" : 0xE000 | step, suivi de la borne haute.
            int step = v & 0x1FFF;
            if (i + 3 >= bytes.size() || ranges.empty() || step == 0) break;
            int last = (bytes[i + 2] << 8) | bytes[i + 3];
            DpiRange& prev = ranges.back();
            if (prev.min == prev.max) {
                prev.max = last;  // la valeur isolée précédente devient le début de la plage
                prev.step = step;
            } else {
                ranges.push_back({prev.max + step, last, step});
            }
            i += 2;  // on a consommé la borne haute en plus
        } else {
            ranges.push_back({v, v, 1});
        }
    }
    return ranges;
}

// ---------------------------------------------------------------------------
// LogitechBackend
// ---------------------------------------------------------------------------
LogitechBackend::LogitechBackend(std::unique_ptr<hidpp::Device> dev, std::string name,
                                 uint16_t dpiFeature, int protoMajor, int protoMinor)
    : dev_(std::move(dev)), name_(std::move(name)), dpiFeature_(dpiFeature),
      protoMajor_(protoMajor), protoMinor_(protoMinor) {}

std::string LogitechBackend::description() const {
    char buf[160];
    const auto& hi = dev_->hid().info();
    std::snprintf(buf, sizeof(buf), "HID++ %d.%d, feature 0x%04X, %s (VID %04X PID %04X, index 0x%02X)",
                  protoMajor_, protoMinor_, dpiFeature_,
                  dev_->index() == hidpp::DEVICE_DIRECT ? "direct connection" : "via receiver",
                  hi.vendorId, hi.productId, dev_->index());
    return buf;
}

uint8_t LogitechBackend::dpiIndex() {
    auto idx = dev_->featureIndex(dpiFeature_);
    if (!idx) throw std::runtime_error("DPI feature not found");
    return *idx;
}

void LogitechBackend::readCapabilities() {
    if (capsRead_) return;
    capsRead_ = true;
    if (dpiFeature_ != hidpp::FEAT_EXTENDED_DPI) return;
    // 0x2202 fn 1 = getSensorCapabilities(sensor) -> [sensor, ?, flags]
    //   flags bit0 = DPI Y séparé, bit1 = Lift-Off Distance réglable
    auto r = dev_->call(dpiIndex(), 0x01, {0x00});
    if (r) {
        hasY_ = ((*r)[2] & 0x01) != 0;
        hasLod_ = ((*r)[2] & 0x02) != 0;
    }
}

bool LogitechBackend::supportsSeparateY() {
    readCapabilities();
    return hasY_;
}

std::vector<uint8_t> LogitechBackend::readDpiListBytes() {
    std::vector<uint8_t> bytes;
    uint8_t idx = dpiIndex();

    if (dpiFeature_ == hidpp::FEAT_ADJUSTABLE_DPI) {
        // 0x2201 fn 1 = getSensorDpiList(sensor) -> [sensor, liste...]
        auto r = dev_->call(idx, 0x01, {0x00});
        if (r) bytes.assign(r->begin() + 1, r->end());
        return bytes;
    }

    // 0x2202 fn 2 = getSensorDpiRanges(sensor, direction, page) -> [sensor, dir, page, liste...]
    // La liste peut s'étaler sur plusieurs pages : on concatène jusqu'au 00 00 final.
    for (uint8_t page = 0; page < 32; ++page) {
        auto r = dev_->call(idx, 0x02, {0x00, 0x00 /*axe X*/, page});
        if (!r) break;
        bytes.insert(bytes.end(), r->begin() + 3, r->end());
        if (bytes.size() >= 2 && bytes[bytes.size() - 1] == 0 && bytes[bytes.size() - 2] == 0) break;
    }
    return bytes;
}

std::vector<DpiRange> LogitechBackend::supportedDpi() {
    return parseDpiList(readDpiListBytes());
}

DpiState LogitechBackend::getDpi() {
    DpiState s;
    uint8_t idx = dpiIndex();

    if (dpiFeature_ == hidpp::FEAT_ADJUSTABLE_DPI) {
        // 0x2201 fn 2 = getSensorDpi(sensor) -> [sensor, dpiH, dpiL, defH, defL]
        auto r = dev_->call(idx, 0x02, {0x00});
        if (!r) throw std::runtime_error("no answer from the mouse");
        const Params& p = *r;
        s.x = (p[1] << 8) | p[2];
        s.defaultDpi = (p[3] << 8) | p[4];
        if (s.x == 0) s.x = s.defaultDpi;  // 0 = "valeur par défaut"
        return s;
    }

    // 0x2202 fn 5 = getSensorDpiParameters(sensor)
    //   -> [sensor, xH, xL, defXH, defXL, yH, yL, defYH, defYL, lod]
    readCapabilities();
    auto r = dev_->call(idx, 0x05, {0x00});
    if (!r) throw std::runtime_error("no answer from the mouse");
    const Params& p = *r;
    s.x = (p[1] << 8) | p[2];
    s.defaultDpi = (p[3] << 8) | p[4];
    if (s.x == 0) s.x = s.defaultDpi;
    if (hasY_) {
        int y = (p[5] << 8) | p[6];
        int defY = (p[7] << 8) | p[8];
        s.y = y ? y : defY;
    }
    return s;
}

void LogitechBackend::ensureHostControl() {
    if (isDirect()) return;  // en USB direct, l'écriture marche en mode embarqué
    auto onboard = isOnboardMode();
    if (!onboard || !*onboard) return;  // pas de profils, ou déjà en mode hôte

    logMsg("The mouse is in onboard profile mode: switching to host mode.\n"
                "(Persistent: use 'Onboard mode' / 'mousedpi mode onboard' to go back to the profiles.)\n");
    try {
        setOnboardMode(false);
    } catch (const hidpp::Error&) {
        // Certaines souris refusent de laisser la main au logiciel.
    }
    auto confirmed = isOnboardMode();
    if (!confirmed || *confirmed)
        throw std::runtime_error("the mouse refuses host mode: the DPI cannot be changed live");
}

void LogitechBackend::setDpi(int x, std::optional<int> y) {
    ensureHostControl();
    uint8_t idx = dpiIndex();
    auto hi = [](int v) { return static_cast<uint8_t>((v >> 8) & 0xFF); };
    auto lo = [](int v) { return static_cast<uint8_t>(v & 0xFF); };

    if (dpiFeature_ == hidpp::FEAT_ADJUSTABLE_DPI) {
        // 0x2201 fn 3 = setSensorDpi(sensor, dpiH, dpiL)
        if (!dev_->call(idx, 0x03, {0x00, hi(x), lo(x)}))
            throw std::runtime_error("no answer from the mouse");
        if (getDpi().x != x) throw std::runtime_error("the mouse kept its previous DPI");
        return;
    }

    // 0x2202 fn 6 = setSensorDpiParameters(sensor, xH, xL, yH, yL, lod)
    readCapabilities();
    int yv = 0;
    if (hasY_) yv = y.value_or(x);
    uint8_t lod = 0;
    if (hasLod_) {
        // on relit la LOD actuelle pour ne pas la modifier
        if (auto r = dev_->call(idx, 0x05, {0x00})) lod = (*r)[9];
    }
    if (!dev_->call(idx, 0x06, {0x00, hi(x), lo(x), hi(yv), lo(yv), lod}))
        throw std::runtime_error("no answer from the mouse");

    // Relecture pour vérifier que la souris a bien pris la valeur.
    DpiState s = getDpi();
    if (s.x != x || (hasY_ && s.y && *s.y != yv))
        throw std::runtime_error("the mouse kept its previous DPI");
}

std::optional<bool> LogitechBackend::isOnboardMode() {
    auto idx = dev_->featureIndex(hidpp::FEAT_ONBOARD_PROFILES);
    if (!idx) return std::nullopt;
    // 0x8100 fn 2 = getOnboardMode -> [mode]  (1 = embarqué, 2 = hôte)
    auto r = dev_->call(*idx, 0x02);
    if (!r) return std::nullopt;
    return (*r)[0] == 0x01;
}

void LogitechBackend::setOnboardMode(bool enabled) {
    auto idx = dev_->featureIndex(hidpp::FEAT_ONBOARD_PROFILES);
    if (!idx) throw std::runtime_error("this mouse has no onboard profiles (0x8100)");
    // 0x8100 fn 1 = setOnboardMode(mode)
    if (!dev_->call(*idx, 0x01, {static_cast<uint8_t>(enabled ? 0x01 : 0x02)}))
        throw std::runtime_error("no answer from the mouse");
}

// ---------------------------------------------------------------------------
// Détection
// ---------------------------------------------------------------------------
void detectLogitech(std::vector<std::unique_ptr<IMouseBackend>>& out) {
    constexpr uint16_t VID_LOGITECH = 0x046D;

    for (const auto& info : enumerateHidDevices()) {
        // On ne garde que la collection vendor des messages longs HID++.
        if (info.vendorId != VID_LOGITECH) continue;
        if (info.usagePage != 0xFF00 || info.usage != 0x0002) continue;
        if (info.outputReportLength < 20) continue;

        auto hid = std::make_shared<HidDevice>(info);
        if (!hid->open()) {
            if (hidpp::g_verbose)
                logMsg("[logitech] cannot open %s\n", narrow(info.path).c_str());
            continue;
        }

        // 0xFF = souris branchée directement. 1..6 = souris appairées à un récepteur.
        // Un récepteur ne répond pas en HID++ 2.0 sur 0xFF : on tombe en timeout et on passe à la suite.
        const uint8_t indexes[] = {hidpp::DEVICE_DIRECT, 1, 2, 3, 4, 5, 6};
        for (uint8_t index : indexes) {
            auto dev = std::make_unique<hidpp::Device>(hid, index);
            auto version = dev->ping();
            if (!version || version->first < 2) continue;

            try {
                uint16_t feature = 0;
                if (dev->featureIndex(hidpp::FEAT_EXTENDED_DPI)) feature = hidpp::FEAT_EXTENDED_DPI;
                else if (dev->featureIndex(hidpp::FEAT_ADJUSTABLE_DPI)) feature = hidpp::FEAT_ADJUSTABLE_DPI;
                if (!feature) continue;  // pas une souris réglable (clavier, casque...)

                std::string name = dev->deviceName();
                if (name.empty()) name = narrow(info.product);
                if (name.empty()) name = "Logitech mouse";

                out.push_back(std::make_unique<LogitechBackend>(std::move(dev), name, feature,
                                                                version->first, version->second));
            } catch (const std::exception& e) {
                if (hidpp::g_verbose) logMsg("[logitech] index 0x%02X: %s\n", index, e.what());
            }

            if (index == hidpp::DEVICE_DIRECT) break;  // périphérique direct : pas d'autres index
        }
    }
}
