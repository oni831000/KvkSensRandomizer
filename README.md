# KvkSensRandomizer

Randomizes your **KovaaK's sensitivity (cm/360)** at a set interval by changing your **mouse DPI directly in the mouse firmware**. Your in-game settings never change.

- Reads your base sensitivity straight from KovaaK's and follows it when you change it in game.
- Picks a new sensitivity every N minutes, within ± X cm/360 or ± X % of your base.
- Optional **in-game overlay** showing the time until the next change, the current cm/360 and the DPI.
- Global hotkeys: **Ctrl+Shift+F9** to start/stop, **Ctrl+Shift+O** to show/hide the overlay.
- Native Windows app (C++17, Win32). No driver to install, no admin rights needed.

> Unofficial community tool, not affiliated with or endorsed by KovaaK's.

---

## Requirements

- Windows 10 or 11, x64
- A supported Logitech, Pulsar or G-Wolves mouse (see below), connected by cable or through its receiver
- KovaaK's running on DirectX 11 (default) for the in-game overlay
- G HUB / Pulsar / G-Wolves software closed while the app is running

No installation, driver or administrator rights required.

## Installation

Download the latest archive from [Releases](../../releases), extract it and run `KvkSensRandomizer.exe`. The overlay DLL must stay in the same folder. The executable is not code-signed, so SmartScreen may show a warning on first launch (see [Antivirus and false positives](#antivirus-and-false-positives)).

---

## Supported mice

There is no universal protocol: every brand talks to its mice in its own way. Supported so far:

| Brand | Protocol | Models |
|---|---|---|
| **Logitech** | HID++ 2.0, features `0x2201` / `0x2202` | Most G mice since ~2015 (G Pro, G Pro X Superlight 1/2, G502, G403, G703, G903, G305...), wired or through a Lightspeed/Unifying receiver |
| **Pulsar** | "report 8" (config memory) | CrazyLight range: X2N, X2, X2H, Xlite, X3 CrazyLight, plus mice on the 4K "Nordic" receiver |
| **Pulsar** | XS-1 (64-byte feature reports) | X2A v3, X3, X2H mini, 8K dongles |
| **G-Wolves** | XVI:0 (config memory, report 8) | HTX Ultra, HTX Mini / Asym, HTS Plus / Plus Pro, Lycan, Fenrir Pro / Asym, WARG, and mice on the shared 8K receiver |
| **G-Wolves** | XVI:1, old and new (64-byte feature reports) | HTS Ultra, HTS Plus / ACE, HTX / ACE, HTXU, HTR / Pro, HT-S2 / Pro, HSK Lite / Plus / Pro (incl. 2.0, ACE), HTM Plus, VUK, Fenrir / Max |

The full list of G-Wolves product IDs is in `src/backends/gwolves/GWolvesProducts.h`. Several models exist under both protocols depending on revision; the app picks the right one from the USB product ID.

Not supported: Bluetooth connections, old Logitech HID++ 1.0 mice (G500, G700...), mice without adjustable DPI.

Tested on hardware: Pulsar X2N CrazyLight Mini (8K dongle), Logitech G Pro X Superlight (1st gen) and G-Wolves HTS Ultra 8K (XVI:1). Other models use the same protocols but have not been tested yet.

---

## How it works

With a fixed in-game sensitivity, cm/360 is inversely proportional to the mouse DPI:

```
DPI = base DPI × base cm/360 ÷ target cm/360
```

Example: 40 cm/360 at 1600 DPI. To get 45 cm/360, the mouse is set to 1600 × 40 ÷ 45 ≈ 1422 DPI, rounded to the nearest value the mouse accepts (1420 on a Pulsar, i.e. 45.07 cm/360; 1400 on a G-Wolves, which uses steps of 50, i.e. 45.71 cm/360).

KovaaK's keeps using the DPI you entered in its settings, so the in-game cm/360 display no longer matches during a session. That is expected.

---

## Usage

Set your base sensitivity (or let the app read it from KovaaK's), choose a variation and an interval, then start a session. Close G HUB and the Pulsar or G-Wolves software beforehand, as they overwrite the mouse settings.

### Settings

| Setting | Default | Description |
|---|---|---|
| Sync base with KovaaK's settings | on | Reads the sensitivity, DPI and sensitivity scale from `PrimaryUserSettings.json`, located automatically through the Steam libraries (*Browse...* otherwise). Any KovaaK's scale is supported through its `IncrementFormula` in `FovSensConfig.json`. The folder is watched for changes, so in-game edits are picked up immediately. |
| Game / Sens / DPI | cm/360, 1600 DPI | Used when sync is off: pick your game from KovaaK's sensitivity scale list and enter your in-game sensitivity and DPI. The base cm/360 is computed with the same formula as KovaaK's (FOV-dependent scales use the FOV set in KovaaK's, or 103). If KovaaK's is not found, a built-in list (Counter-Strike/Source/Apex, Valorant, Overwatch, cm/360, in/360) is used. |
| Variation | ±5 cm/360 | Range of the random picks around the base. |
| Percent | ±10 % | Alternative to *Variation*, relative to the base. |
| Min. change | 1 cm/360 | Minimum gap between two consecutive picks (0 disables it). |
| Every | 10 min | Interval between changes. |
| Only while KovaaK's is running | on | Runs the session only while the game is open; the base DPI is restored when it closes. |

The range always follows the base: if the base changes during a session, a new pick is made immediately.

### Controls

| Control | Hotkey | Action |
|---|---|---|
| Start / Stop | Ctrl+Shift+F9 | Starts the session (first change applied immediately) or stops it and restores the base DPI. Closing the window also restores it. |
| Change now | — | Forces a new pick and restarts the countdown. |
| Show in KovaaK's | Ctrl+Shift+O | Shows or hides the in-game overlay. |

Every change is logged with the target, the applied DPI and the resulting cm/360 after rounding to the mouse's DPI step. Settings are saved to `%APPDATA%\KvkSensRandomizer\settings.ini`.

### In-game overlay

Displays the time until the next change, the current cm/360 and DPI, and optionally the base, in a configurable corner and size. The app loads `KvkSensRandomizer_overlay.dll` into KovaaK's a few seconds after the game starts; the DLL hooks `IDXGISwapChain::Present` with MinHook and renders with Dear ImGui, reading its values from shared memory. It works in exclusive fullscreen and windowed modes on DirectX 11, draws nothing while hidden or idle, and never captures input. The DLL stays loaded until the game exits.

### Diagnostics

The *DPI* panel reads and sets the DPI directly and shows the battery level and supported values. *Show packets* logs every packet exchanged with the mouse, and *Dump HID* lists all HID collections.

### Logitech: onboard vs host mode

Without G HUB, Logitech mice use the profiles stored in their memory.
- **Wired (USB)**: the DPI is written live without changing mode.
- **Through the wireless receiver**: the mouse refuses live writes in onboard mode, so the app first switches it to **host mode**. This is **persistent**: the mouse ignores its profiles until you click *Onboard mode* (or `kvksens mode onboard`), or G HUB takes over again. Stored profiles are not modified.

---

## Command-line tool (`kvksens.exe`)

A small tool to test DPI control without the GUI:

```
kvksens list                     detected mice
kvksens get                      current DPI, supported DPI, mode
kvksens set 1600                 set 1600 DPI
kvksens set 800 --y 900          separate X/Y (if the mouse supports it)
kvksens mode [onboard|host]      read or change the Logitech profile mode
kvksens measure 10               measure the real DPI over 10 cm (any mouse, Raw Input)
kvksens dump                     list every HID collection
```

Options: `-d <n>` selects the mouse (number from `list`), `-v` / `--verbose` prints every packet.

---

## Building

**Requirements**
- Windows 10/11, x64
- CMake ≥ 3.21 and Git (MinHook and Dear ImGui are fetched at configure time)
- MSVC (Visual Studio 2022 or Build Tools, *Desktop development with C++*) or MinGW-w64

**Build**

```
cmake --preset msvc
cmake --build --preset msvc-release
```

Available presets: `msvc` (Visual Studio 2022 generator) with build presets `msvc-debug` and `msvc-release`, and `mingw` (Ninja) with build preset `mingw-debug`. The project also works with VS Code + CMake Tools, which picks up the presets.

**Output** (`build/msvc/Release/`)

| File | Description |
|---|---|
| `KvkSensRandomizer.exe` | main application |
| `KvkSensRandomizer_overlay.dll` | in-game overlay, must stay next to the exe |
| `kvksens.exe` | command-line DPI tool |

MSVC builds link the C++ runtime statically: no Visual C++ Redistributable is required.

---

## Project layout

```
src/
  gui/GuiMain.cpp                    the app (Win32 GUI, worker thread, session logic)
  gui/app.rc, app.manifest, app.ico  resources: manifest, icon, version info
  main.cpp                           kvksens.exe command-line tool
  hid/HidDevice.*                    Windows HID API wrapper (enumeration, reports, timeouts)
  core/IMouseBackend.h               common interface for all brands
  core/BackendRegistry.cpp           brand detection, DPI rounding
  core/Verbose.h                     logging (console or GUI)
  backends/logitech/Hidpp20.*        HID++ 2.0 transport (packets, IRoot, errors)
  backends/logitech/LogitechBackend.*  DPI features 0x2201 / 0x2202, onboard profiles 0x8100
  backends/pulsar/PulsarFlashBackend.* Pulsar CrazyLight / Nordic (config memory, report 0x08)
  backends/pulsar/PulsarModelNames.h   Pulsar model names (CID/MID)
  backends/pulsar/PulsarXs1Backend.*   Pulsar XS-1 (64-byte feature reports)
  backends/gwolves/GWolvesBackend.*    G-Wolves XVI:0 (report 0x08) and XVI:1 (64-byte feature reports)
  backends/gwolves/GWolvesProducts.h   G-Wolves model list (PID, protocol family)
  kovaaks/KovaaksConfig.*            Steam/KovaaK's detection, sensitivity reading (JSON + scale formulas)
  overlay/OverlayShared.h            shared memory layout between the app and the DLL
  overlay/OverlayDll.cpp             overlay DLL: Present hook (MinHook) + Dear ImGui
  overlay/Injector.*                 DLL injection (LoadLibraryW + CreateRemoteThread)
  measure/RawInputMeter.*            real DPI measurement (WM_INPUT)
```

### Protocol notes

**Logitech HID++ 2.0** — long reports are 20 bytes: `11 <device index> <feature index> <function<<4 | sw id> <16 parameter bytes>`. Device index is `0xFF` for a wired mouse, `1..6` through a receiver. Feature indexes differ per mouse: `IRoot.getFeature(id)` (feature 0, function 0) returns them.

| Feature | Function | Role |
|---|---|---|
| 0x2201 | 1 / 2 / 3 | DPI list / read / write |
| 0x2202 | 1 | capabilities (separate Y, lift-off distance) |
| 0x2202 | 2 | DPI ranges (paged) |
| 0x2202 | 5 / 6 | read / write X, Y, LOD |
| 0x8100 | 1 / 2 | write / read mode (1 = onboard, 2 = host) |

**Pulsar "report 8"** — output report `0x08`, 16 bytes: `[cmd] [status] [addr hi] [addr lo] [length] [10 data bytes] [checksum]`, checksum = `0x55 - (0x08 + sum of bytes 0..14)`. Commands: `01` identify (CID/MID), `03` host control on/off, `04` battery, `07` write memory, `08` read memory. Address `0x04` holds the active DPI stage, `0x0C + stage × 4` its 4-byte value `[v, v, flags, checksum]`.

**Pulsar XS-1** — unnumbered 64-byte feature reports on usage page `0xFFFF`/usage `0x01`: `[00] [command...] [zeros] [checksum lo] [checksum hi]` (16-bit sum of bytes 0..61). `05 82 05` reads the DPI (X at bytes 7-8, Y at 9-10, little-endian), `05 02 05 00 00 01 Xlo Xhi Ylo Yhi` writes it, `08 81 01` reads the battery.

**G-Wolves XVI:0** — same "report 8" packets as Pulsar CrazyLight on usage page `0xFF02`, without the host control command. Command `01` (with 4 random bytes) returns the model ID behind the shared receiver at byte 10. DPI values use the `[v, v, flags, checksum]` encoding with a step of 50, up to 26000.

**G-Wolves XVI:1** — unnumbered 64-byte feature reports on a vendor usage page (`0xFF00`, or `0xFFFF` on the HTS Ultra): `[00] [00] [02] [length] [class] [command] [profile] [data...]`. The reply has a status at byte 0 (`A1` OK, `02` mouse asleep, `A0` receiver only) and echoes the command at byte 5; the host polls `GetFeature` every 20 ms until it does. `01 81 01 07` reads the DPI stage table (X/Y big-endian, 4 bytes per stage from byte 8), `01 82 01` the active stage, `01 01 01 <count> <stages>` writes the table. The old and new firmwares share these frames; only the battery command and the DPI limit (26000 vs 30000) differ.

### Adding a brand

Each brand is a backend implementing `IMouseBackend` (`src/backends/<brand>/`) with a `detect<Brand>()` function registered in `src/core/BackendRegistry.cpp`. `kvksens dump` lists the HID collections to locate the vendor interface (usage page ≥ `0xFF00`). Protocol references: [OpenMouse mouse-protocol](https://github.com/OpenMouse-Project/mouse-protocol), OpenRGB, libratbag, rivalcfg, or a USBPcap capture of the vendor software.

---

## Antivirus and false positives

The overlay is loaded into KovaaK's with DLL injection (`VirtualAllocEx`, `WriteProcessMemory`, `CreateRemoteThread`). Game overlays use this legitimate technique, but so does malware, so an antivirus may distrust an unknown exe that uses it.

Already in place: full version information on the exe and the DLL, a manifest declaring `asInvoker` (never asks for admin rights), no packer or obfuscation, and open source code.

If Windows Defender flags a build, submit it as a false positive at https://www.microsoft.com/wdsi/filesubmission (as a *software developer*), or add a Defender exclusion for the build folder. Code signing is the real long-term fix.

---

## Troubleshooting

- **No compatible mouse**: close G HUB / the Pulsar or G-Wolves software, move the mouse to wake it up, click *Search*, enable *Show packets* to see what happens.
- **G-Wolves "mouse is asleep or out of range"**: the receiver answered but the wireless mouse did not. Move it and retry.
- **Timeouts with a Logitech receiver**: normal for receiver slots with no paired mouse; detection takes 1–2 seconds.
- **`InvalidArgument` / `OutOfRange` errors**: the mouse refused the value; check the supported DPI values.
- **Overlay status line**: tells you whether the overlay is active, waiting for a session, or why it failed (e.g. *KovaaK's runs in DX12?*).

---

## Credits

- Pulsar and G-Wolves protocols and part of the Logitech logic are adapted from [OpenMouse](https://github.com/OpenMouse-Project/mouse-protocol) (AGPL-3.0).
- HID++ references: [Solaar](https://github.com/pwr-Solaar/Solaar), the Linux kernel (`drivers/hid/hid-logitech-hidpp.c`), [libratbag](https://github.com/libratbag/libratbag).
- Overlay: [MinHook](https://github.com/TsudaKageyu/minhook) and [Dear ImGui](https://github.com/ocornut/imgui).

## License

AGPL-3.0, see `LICENSE`.
