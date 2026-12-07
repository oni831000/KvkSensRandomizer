# KvkSensRandomizer

Randomizes your **KovaaK's sensitivity (cm/360)** at a set interval by changing your **mouse DPI directly in the mouse firmware**. Your in-game settings never change.

- Reads your base sensitivity straight from KovaaK's and follows it when you change it in game.
- Picks a new sensitivity every N minutes, within ± X cm/360 or ± X % of your base.
- Optional **in-game overlay** showing the time until the next change, the current cm/360 and the DPI.
- Global hotkeys: **Ctrl+Shift+F9** to start/stop, **Ctrl+Shift+O** to show/hide the overlay.
- Native Windows app (C++17, Win32). No driver to install, no admin rights needed.

> Unofficial community tool, not affiliated with or endorsed by KovaaK's / The Meta.

---

## Supported mice

There is no universal protocol: every brand talks to its mice in its own way. Supported so far:

| Brand | Protocol | Models |
|---|---|---|
| **Logitech** | HID++ 2.0, features `0x2201` / `0x2202` | Most G mice since ~2015 (G Pro, G Pro X Superlight 1/2, G502, G403, G703, G903, G305...), wired or through a Lightspeed/Unifying receiver |
| **Pulsar** | "report 8" (config memory) | CrazyLight range: X2N, X2, X2H, Xlite, X3 CrazyLight, plus mice on the 4K "Nordic" receiver |
| **Pulsar** | XS-1 (64-byte feature reports) | X2A v3, X3, X2H mini, 8K dongles |

Not supported: Bluetooth connections, old Logitech HID++ 1.0 mice (G500, G700...), mice without adjustable DPI.

Tested on hardware: Pulsar X2N CrazyLight Mini (8K dongle). Other models follow the same protocols but have not been tested yet.

---

## How it works

With a fixed in-game sensitivity, cm/360 is inversely proportional to the mouse DPI:

```
DPI = base DPI × base cm/360 ÷ target cm/360
```

Example: 40 cm/360 at 1600 DPI. To get 45 cm/360, the mouse is set to 1600 × 40 ÷ 45 ≈ 1422 DPI, rounded to the nearest value the mouse accepts (1420 on a Pulsar, i.e. 45.07 cm/360).

KovaaK's keeps using the DPI you entered in its settings, so the in-game cm/360 display no longer matches during a session. That is expected.

---

## Usage

Close **G HUB** and the **Pulsar software** first, otherwise they push their own settings over ours.

1. **Mouse**: detected at startup (*Search* to retry). The selected mouse is read automatically: DPI, battery, supported DPI values.
2. **Base**: your KovaaK's sensitivity, e.g. 40 cm/360 at 1600 DPI.
   - **Sync base with KovaaK's settings** (on by default): the app finds `PrimaryUserSettings.json` in your Steam libraries and reads your sensitivity, DPI and sensitivity scale from it. Use **Browse...** if it is not found.
   - Every sensitivity scale works (cm/360, Valorant, CS...): the app uses the scale's `IncrementFormula` from `FovSensConfig.json`.
   - The settings folder is watched for changes (`ReadDirectoryChangesW`, no polling), so changing your sensitivity in game updates the base without alt-tabbing. During a session, a new pick is made right away from the new base.
3. **Variation**:
   - **Variation**: ± X cm/360 around the base (base 40, ±5 → 35 to 45 cm/360).
   - **Percent**: ± X % around the base (base 40, ±10 % → 36 to 44 cm/360).
   - **Min. change**: minimum gap between two consecutive picks (1 cm/360 by default, 0 to disable), so every change is noticeable.
4. **Every N minutes**: interval between changes (10 by default).
5. **Start / Stop** (or **Ctrl+Shift+F9**, works in game): the first change is applied immediately, then one per interval. **Stop** sets the mouse back to the base DPI. Closing the window during a session does the same.
6. **Only while KovaaK's is running** (on by default): the session only runs while KovaaK's is open. When the game closes, the mouse goes back to the base DPI and the app waits for the next launch.
7. **Change now**: forces a change immediately and restarts the countdown.

Every change is written to the log with the time, the target, the applied DPI and the actual cm/360 after rounding.

### In-game overlay

- **Show in KovaaK's** turns it on, **Ctrl+Shift+O** shows/hides it at any time.
- Choose what to display (next change, cm/360, DPI, base), the screen corner and the text size. Settings are saved.
- A few seconds after KovaaK's starts, the app loads `KvkSensRandomizer_overlay.dll` into the game. The DLL hooks `IDXGISwapChain::Present` (MinHook) and draws a small Dear ImGui window on each frame. Values come from shared memory updated once per second.
- Works in exclusive fullscreen and windowed modes, as long as KovaaK's runs on DirectX 11 (its default).
- Nothing is drawn while the overlay is hidden or no session is running, and the overlay never captures mouse or keyboard input.
- Keep the DLL next to `KvkSensRandomizer.exe`. It stays loaded until the game closes: close KovaaK's before rebuilding it.

### Other tools in the app

- **DPI**: *Read* shows the DPI, battery, mode and supported values. *Apply* sets an exact DPI.
- **Profiles (Logitech)**: switch between onboard profiles and host mode (see below).
- **Show packets**: logs every packet exchanged with the mouse.
- **Dump HID**: lists every HID collection on the system.

Settings are stored in `%APPDATA%\KvkSensRandomizer\settings.ini`.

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

### Tools (once)

**Option A — MSVC (recommended)**
1. Install **Build Tools for Visual Studio 2022** (not the full IDE) from https://visualstudio.microsoft.com/downloads/ (*Tools for Visual Studio*).
2. Select the **Desktop development with C++** workload, with MSVC v143, a Windows 10/11 SDK and **C++ CMake tools for Windows**.

**Option B — MinGW-w64 (MSYS2)**
```
pacman -S mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-gdb
```
Then add `C:\msys64\ucrt64\bin` to your `PATH`.

Git and an internet connection are needed at configure time: CMake downloads MinHook and Dear ImGui.

### VS Code

1. Install the **C/C++** and **CMake Tools** extensions (suggested automatically when opening the folder).
2. `Ctrl+Shift+P` → **CMake: Select Configure Preset** → `MSVC` (or `MinGW`).
3. `Ctrl+Shift+P` → **CMake: Select Build Preset** → `msvc-debug` / `msvc-release` (or `mingw-debug`).
4. **F7** to build. Output (MSVC): `build/msvc/<Config>/KvkSensRandomizer.exe`, `KvkSensRandomizer_overlay.dll` and `kvksens.exe`.
5. Pick the launch target in the CMake Tools status bar, then **F5** to debug.

### Command line

```
cmake --preset msvc
cmake --build --preset msvc-release
```

Release builds use the static C++ runtime: the exe and the DLL run without the Visual C++ Redistributable.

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

### Adding a brand

1. Run `kvksens dump` and find your mouse's vendor collection (usage page ≥ `0xFF00`).
2. Find the protocol: first in [OpenMouse mouse-protocol](https://github.com/OpenMouse-Project/mouse-protocol) (codecs in `src/<brand>/`, drivers in `src/drivers/<brand>/`, notes in `docs/`), then OpenRGB, libratbag or rivalcfg, or capture the vendor software with USBPcap + Wireshark.
3. Add `src/backends/<brand>/` with a class implementing `IMouseBackend` and a `detect<Brand>(out)` function.
4. Register it in `src/core/BackendRegistry.cpp` and add the `.cpp` to `CMakeLists.txt`.

---

## Antivirus and false positives

The overlay is loaded into KovaaK's with DLL injection (`VirtualAllocEx`, `WriteProcessMemory`, `CreateRemoteThread`). Game overlays use this legitimate technique, but so does malware, so an antivirus may distrust an unknown exe that uses it.

Already in place: full version information on the exe and the DLL, a manifest declaring `asInvoker` (never asks for admin rights), no packer or obfuscation, and open source code.

If Windows Defender flags a build, submit it as a false positive at https://www.microsoft.com/wdsi/filesubmission (as a *software developer*), or add a Defender exclusion for the build folder. Code signing is the real long-term fix.

---

## Troubleshooting

- **No compatible mouse**: close G HUB / the Pulsar software, move the mouse to wake it up, click *Search*, enable *Show packets* to see what happens.
- **Timeouts with a Logitech receiver**: normal for receiver slots with no paired mouse; detection takes 1–2 seconds.
- **`InvalidArgument` / `OutOfRange` errors**: the mouse refused the value; check the supported DPI values.
- **Overlay status line**: tells you whether the overlay is active, waiting for a session, or why it failed (e.g. *KovaaK's runs in DX12?*).

---

## Credits

- Pulsar protocols and part of the Logitech logic are adapted from [OpenMouse](https://github.com/OpenMouse-Project/mouse-protocol) (AGPL-3.0).
- HID++ references: [Solaar](https://github.com/pwr-Solaar/Solaar), the Linux kernel (`drivers/hid/hid-logitech-hidpp.c`), [libratbag](https://github.com/libratbag/libratbag).
- Overlay: [MinHook](https://github.com/TsudaKageyu/minhook) and [Dear ImGui](https://github.com/ocornut/imgui).

## License

AGPL-3.0, see `LICENSE`.
