// main.cpp — outil en ligne de commande "kvksens" (KvkSensRandomizer) : tester le DPI des souris.
//
//   kvksens list                       souris détectées
//   kvksens get   [-d N]               DPI actuel + DPI supportés
//   kvksens set <dpi> [--y <dpi>] [-d N]
//   kvksens mode  [onboard|host] [-d N]   profils embarqués ou contrôle par le PC
//   kvksens measure [cm]               mesure le DPI réel (toutes souris)
//   kvksens dump                       toutes les collections HID (debug)
//   option --verbose / -v               affiche les trames échangées

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/Verbose.h"
#include "core/BackendRegistry.h"
#include "hid/HidDevice.h"
#include "measure/RawInputMeter.h"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace {

void usage() {
    std::printf(
        "Usage: kvksens <command> [options]\n"
        "\n"
        "  list                        list detected configurable mice\n"
        "  get                         show current and supported DPI\n"
        "  set <dpi> [--y <dpi>]       set the DPI (separate Y axis if supported)\n"
        "  mode [onboard|host]         read or change the onboard profile mode\n"
        "  measure [cm]                measure the real DPI by moving the mouse (default 10 cm)\n"
        "  dump                        list every HID collection (debug)\n"
        "\n"
        "Options: -d <n> selects the mouse (number from 'list', default 0)\n"
        "         -v, --verbose shows the packets sent/received\n");
}

int cmdDump() {
    for (const auto& d : enumerateHidDevices()) {
        std::printf("VID %04X PID %04X  UsagePage %04X Usage %04X  in %2u out %2u feat %2u  %s\n",
                    d.vendorId, d.productId, d.usagePage, d.usage, d.inputReportLength,
                    d.outputReportLength, d.featureReportLength, narrow(d.product).c_str());
        std::printf("    %s\n", narrow(d.path).c_str());
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);  // accents corrects dans la console

    // --- Analyse des arguments -------------------------------------------------
    std::vector<std::string> args;
    int deviceNum = 0;
    std::optional<int> yDpi;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-v" || a == "--verbose") g_verbose = true;
        else if (a == "-d" && i + 1 < argc) deviceNum = std::atoi(argv[++i]);
        else if (a == "--y" && i + 1 < argc) yDpi = std::atoi(argv[++i]);
        else args.push_back(a);
    }
    if (args.empty()) {
        usage();
        return 1;
    }
    const std::string cmd = args[0];

    if (cmd == "dump") return cmdDump();
    if (cmd == "measure") {
        double cm = args.size() > 1 ? std::atof(args[1].c_str()) : 10.0;
        if (cm <= 0) cm = 10.0;
        return measureDpiInteractive(cm) > 0 ? 0 : 1;
    }

    // --- Commandes qui ont besoin d'une souris compatible ----------------------
    std::printf("Searching for mice...\n");
    auto mice = detectAllMice();
    if (mice.empty()) {
        std::printf("No compatible mouse found.\n"
                    "- Close G HUB / the vendor software\n"
                    "- Move the mouse to wake it up (wireless)\n"
                    "- Run 'kvksens dump' to see the HID collections\n");
        return 1;
    }

    if (cmd == "list") {
        for (size_t i = 0; i < mice.size(); ++i)
            std::printf("[%zu] %s %s\n    %s\n", i, mice[i]->brand().c_str(), mice[i]->name().c_str(),
                        mice[i]->description().c_str());
        return 0;
    }

    if (deviceNum < 0 || deviceNum >= (int)mice.size()) {
        std::printf("Invalid mouse number (see 'kvksens list').\n");
        return 1;
    }
    IMouseBackend& mouse = *mice[deviceNum];
    std::printf("Mouse: %s %s\n", mouse.brand().c_str(), mouse.name().c_str());

    try {
        if (cmd == "get") {
            DpiState s = mouse.getDpi();
            if (s.y) std::printf("Current DPI: X %d / Y %d\n", s.x, *s.y);
            else std::printf("Current DPI: %d\n", s.x);
            if (s.defaultDpi) std::printf("Default DPI: %d\n", s.defaultDpi);
            std::printf("Supported DPI: %s\n", formatRanges(mouse.supportedDpi()).c_str());
            if (auto battery = mouse.batteryPercent())
                std::printf("Battery: %d %%\n", *battery);
            if (auto onboard = mouse.isOnboardMode())
                std::printf("Mode: %s\n", *onboard ? "onboard profiles" : "host (controlled by the PC)");
            return 0;
        }

        if (cmd == "set") {
            if (args.size() < 2) {
                usage();
                return 1;
            }
            int x = std::atoi(args[1].c_str());
            auto ranges = mouse.supportedDpi();
            if (!isDpiSupported(ranges, x) || (yDpi && !isDpiSupported(ranges, *yDpi))) {
                std::printf("Unsupported DPI. Possible values: %s\n", formatRanges(ranges).c_str());
                return 1;
            }
            if (yDpi && !mouse.supportsSeparateY())
                std::printf("Warning: this mouse has no separate Y DPI, --y is ignored.\n");

            mouse.setDpi(x, yDpi);
            DpiState s = mouse.getDpi();
            if (s.y) std::printf("DPI now: X %d / Y %d\n", s.x, *s.y);
            else std::printf("DPI now: %d\n", s.x);
            return 0;
        }

        if (cmd == "mode") {
            if (args.size() >= 2) {
                if (args[1] != "onboard" && args[1] != "host") {
                    usage();
                    return 1;
                }
                mouse.setOnboardMode(args[1] == "onboard");
            }
            auto onboard = mouse.isOnboardMode();
            if (!onboard) std::printf("This mouse has no onboard profiles.\n");
            else std::printf("Mode: %s\n", *onboard ? "onboard profiles" : "host (controlled by the PC)");
            return 0;
        }
    } catch (const std::exception& e) {
        std::printf("Error: %s\n", e.what());
        return 1;
    }

    usage();
    return 1;
}
