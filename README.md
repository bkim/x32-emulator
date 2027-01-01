# X32 Emulator

Full-system hardware emulator for the Behringer X32 / Midas M32 digital mixing console (patched QEMU i.MX25 ARM926 + Dual-SHARC ADSP-21371 DSP engine + native control surface panel).

> **No firmware or SD card images are distributed in this repository or its releases.**
> You supply your own legally obtained official Behringer X32 firmware file (`X32_Firmware_4.13.update`), and the emulator tools build the SD card image and ARM ELF locally on your machine.

---

> **On an Apple Silicon Mac?** This fork adds a double-clickable app, multitrack input from Reaper or another DAW, and remote control with M32-Edit / X32-Edit. Start with the [Apple Silicon quick start](#apple-silicon-mac-quick-start-with-reaper-and-m32-edit).

## Apple Silicon Mac: Quick Start with Reaper and M32-Edit

Play a multitrack recording through the emulated console and mix it, with no hardware. You build the app once with a script and then start it with a double click. You need to paste a few commands into Terminal. If you would rather not use an app, see [Without the app](#without-the-app-start-it-from-terminal).

**1. Install the tools.** If you don't have [Homebrew](https://brew.sh), install it first. Then:

```sh
xcode-select --install     # Apple's command line tools; skip if already installed
brew install cmake ninja pkgconf glib pixman libslirp
brew install --cask blackhole-16ch     # carries audio from Reaper to the emulator
```

Restart the Mac if the BlackHole installer asks for it.

BlackHole 16ch carries up to 16 tracks. For up to 32, install `blackhole-64ch` instead and choose **BlackHole 64ch** wherever the steps below say BlackHole 16ch.

**2. Build the app.** The first build also downloads and builds QEMU, which takes several minutes.

```sh
git clone --branch mac https://github.com/bkim/x32-emulator.git
cd x32-emulator
sh emulator/tools/build_mac_app.sh
open emulator/build-app
```

Drag **X32 Emulator** from the folder that opens to Applications.

**3. Get the firmware.** It is not included. Download the X32 or M32 firmware from [Behringer](https://www.behringer.com/en/support) or Midas and unzip it. This fork is tested with 4.13 and 4.15; you need the `.update` file.

**4. Start the console.** Open X32 Emulator, click **Choose…** and pick the `.update` file. Set **Card inputs from** to **BlackHole 16ch** and press **Start**. Allow microphone access when macOS asks, because it counts BlackHole as a microphone. The console takes about 45 seconds to start, and its main fader starts all the way down.

**5. Send Reaper's tracks to it.**

- In Audio MIDI Setup, set BlackHole 16ch to 48,000 Hz. Leave the Mac's own sound output on your speakers or headphones.
- In Reaper's audio device settings, choose BlackHole 16ch as the output device, but not as the input device, at 48000 Hz.
- In each track's routing window, turn off the master send and add a hardware output: BlackHole channel 1 for the first track, 2 for the second, up to 16 (or 32 with BlackHole 64ch).

**6. Route and mix.** On the console, open **Routing > Inputs** and set 1-8 to **Card 1-8** and 9-16 to **Card 9-16** (with BlackHole 64ch, also 17-24 and 25-32). Press play in Reaper, raise the main fader, and you should hear the mix.

**7. Optional: use M32-Edit or X32-Edit.** Install the editor from Midas or Behringer on the same Mac and connect it to the IP address `127.0.0.1`. If it asks which way to synchronize, take the settings from the console. You can do step 6 from there, and hide the emulator's own console window in the app.

Quit the app to stop; it saves the console's settings first.

### Without the app: start it from Terminal

Do step 1 above, then build the emulator without the app:

```sh
git clone --branch mac https://github.com/bkim/x32-emulator.git
cd x32-emulator
sh emulator/tools/build_mac.sh
mkdir -p firmware     # put the .update file in this folder
```

Start the console with BlackHole as its input:

```sh
CARD="BlackHole 16ch" sh emulator/tools/run_x32_mac.sh
```

macOS asks for microphone access for Terminal instead of the app. Steps 5 to 7 are the same. Press Ctrl-C in that window to stop; the script saves the console's settings first, so wait for "Stopped".

Some variations:

```sh
sh emulator/tools/run_x32_mac.sh                                        # no card input
CARD="BlackHole 16ch" sh emulator/tools/run_x32_mac.sh --no-panel       # no console window, for M32-Edit
FIRMWARE=~/Downloads/my.update SD=emulator/run/my.img sh emulator/tools/run_x32_mac.sh   # another firmware version
MODEL=X32 sh emulator/tools/run_x32_mac.sh                              # X32 instead of M32
```

The SD card image, which holds the console's settings, is `emulator/run/sd_mac.img`. The app keeps its own, so the two do not share settings. They cannot run at the same time.

More help: [full guide for Reaper and other DAWs, with troubleshooting](emulator/docs/daw_input_mac.md), and [settings, buffers and how it works](emulator/README.md#macos-run-script-multichannel-input-and-remote-editors).

---

## Easy Start (For Everyone — No Terminal Needed!)

1. **Open `x32launcher`** (native desktop app — no browser needed):
   - **Linux:** `./emulator/build/x32launcher` (or `bin/x32launcher` from a release)
   - **macOS:** double-click **`X32 Emulator Launcher.app`**
   - **Windows:** double-click **`x32launcher.exe`**
2. **Step 1 — Get the firmware:** Click **Download from Behringer** (opens [Behringer Support](https://www.behringer.com/en/support)), search for **X32**, open **Firmware**, download & unzip the archive, then click **Pick Firmware File (.update)** and select `X32_Firmware_4.13.update`.
3. **Step 2 — Pick audio (optional):** Click **Speakers** or **Mic / Input** to pick your device, or leave them on **Default**.
4. **Step 3 — Click `START X32 EMULATOR`!** Everything else (building the virtual SD card and preparing the console software) happens automatically on first launch.

> **No firmware or SD card images are included with this repository or its releases.** You supply your own free official Behringer firmware file from [Behringer Support](https://www.behringer.com/en/support).

---

## Supported Firmware Versions

| Firmware | Status | Notes |
| --- | --- | --- |
| **X32 Firmware 4.15** (`dcp_corefs_release-4.15-*.update`) | **Supported (Boots OK)** | Verified 197/197 members (`4.15-0-g01d3ed4f`); boots through `Board #0..#13`. Note: Behringer renamed the 4.15 file to `dcp_corefs_release-4.15-<date>.update`. |
| **X32 Firmware 4.13** (`X32_Firmware_4.13.update`) | **Supported (Recommended)** | Full 197-member package (`dcpapp.bin`, Mix & FX SHARC DSP images, Xilinx + Lattice FPGA bitstreams, all 8 surface MCUs). |
| **M32 Firmware 4.13** (`M32_Firmware_4.13.update`) | **Supported** | Same 197-member `4.13-0-g2e3bea4e` container format and contents. |
| **X32 2.x / early 4.x** | Partial / Untested | Container parses with `x32emu inspect`, but emulation is tuned and tested against **4.13**. |
| **X32 1.03 / 1.15** | Inspect/Extract only | Missing `mixdsp_image_48k_2`, `fxdsp_image_48k_2`, and `styles/ablesque.rsrc.z` (1.03 also lacks `core_A.bin` and `prefs/X32.init`). |
| **X Air / XR18** | Not compatible | Different container header format (`directory MD5 mismatch`, 0 members). |

*(Note: All three platforms share the same `launcher_core` engine with automatic first-time SD + ELF setup. Linux currently has the tabbed 3-step `Easy Start` UI; macOS and Windows use native single-window Cocoa / Win32 layouts.)*

---

## Quick Start (Technical / Full Details)

### 1. Download the official firmware

1. Go to the official [Behringer Support page](https://www.behringer.com/en/support) and search for **X32**.
2. Open **Firmware** and download the X32 firmware update archive (**4.13** is the version tested with this emulator).
3. Extract the ZIP archive to obtain **`X32_Firmware_4.13.update`** and place it somewhere convenient (for example, `firmware/X32_Firmware_4.13.update` — that folder is gitignored so it will never be committed).

> Tip: You can check that your download is intact and unmodified at any time with:
> ```sh
> ./emulator/build/x32emu verify firmware/X32_Firmware_4.13.update
> ```

*(If Behringer's product page only hosts a newer version and you specifically need 4.13, check official Behringer/Music Tribe support archives or back it up from your own X32 firmware archive.)*

---

### 2. Prepare & launch with `x32launcher` (Easiest — Linux / macOS / Windows)

`x32launcher` is a standalone **native desktop app** (SDL2 on Linux, Cocoa `.app` on macOS, Win32 `.exe` on Windows — no browser or web server required) that builds next to `x32emu` and `x32panel`.

1. Run **`x32launcher`** (Linux/macOS: `./bin/x32launcher` or `./emulator/build/x32launcher`; Windows: `bin\x32launcher.exe`; macOS bundle: open **`X32 Emulator Launcher.app`**).
2. In **Emulator Paths**, confirm or browse to:
   - `x32emu`
   - `x32panel` *(optional — native console UI)*
   - `qemu-system-arm` *(patched build from `emulator/qemu/`)*
3. In **Firmware & SD Card Files**:
   - Click **Browse** next to **Firmware (.update)** and select `X32_Firmware_4.13.update`.
   - Click **Verify .update** (optional) to verify all header & member MD5 checksums.
   - Click **Prepare SD + ELF** — this runs `x32emu mk-sd` and `x32emu mk-elf` locally to create `sd_core.img` (128 MB bootable corefs SD image) and `dcpapp.elf` (ARM926 executable).
4. In **Inputs & Audio Routing** *(optional)*:
   - Click **Scan Devices** to populate your host input/output audio devices.
   - Pick an input device and choose which X32 channel pair (**Ch 1–2**, **Ch 3–4**, …, **Ch 31–32**) it routes into.
   - Optionally route a **WAV input file**, configure the built-in **test tone generator**, pick **Main L/R** vs **Monitor / Phones** output tap, or configure **X-USB**, **PCM Bridge**, or **AES50-A / AES50-B** endpoints.
5. Click **Launch X32 Emulator**.
   - VNC screen defaults to `127.0.0.1:32` (port `5932`).
   - OSC control defaults to UDP port `10023`.

All paths and routing settings are saved locally in your OS config folder (`~/.config/x32launcher/config.json`, `~/Library/Application Support/x32launcher/config.json`, or `%APPDATA%\x32launcher\config.json`).

---

### 3. Command-line alternative (without the launcher)

If you prefer the CLI, generate the SD card image and ELF directly from your downloaded `.update` file:

```sh
# 1. Verify the official firmware container
./emulator/build/x32emu verify firmware/X32_Firmware_4.13.update

# 2. Generate the bootable 128 MB SD card image (corefs partition)
./emulator/build/x32emu mk-sd firmware/X32_Firmware_4.13.update emulator/run/sd_core.img

# 3. Generate the ARM926 ELF binary (dcpapp.elf) with bootloader hand-off config
./emulator/build/x32emu mk-elf firmware/X32_Firmware_4.13.update emulator/run4/dcpapp.elf
```

The emulator formats the second (`userfs`) partition automatically on first boot.

Then launch the full stack:

- **Linux:**
  ```sh
  ./boot_x32_linux.sh
  ```
- **Linux / macOS (direct script, supports env overrides):**
  ```sh
  ELF=emulator/run4/dcpapp.elf \
  SD=emulator/run/sd_core.img \
  sh emulator/tools/run_x32_console.sh --panel
  ```
- **Direct QEMU via `x32emu run`:**
  ```sh
  ./emulator/build/x32emu run firmware/X32_Firmware_4.13.update \
      --workdir emulator/run --sd emulator/run/sd_core.img --gui --timeout 0
  ```

---

## Building from Source

```sh
# Build x32emu, x32panel, and x32launcher
cmake -S emulator -B emulator/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build emulator/build -j --target x32emu x32panel x32launcher

# Build the patched QEMU (required — stock QEMU cannot boot X32 firmware)
# Linux / macOS:
QEMU_DIR="$HOME/qemu" sh emulator/qemu/build_qemu.sh
# Windows (MSYS2 MINGW64):
QEMU_DIR="$PWD/.qemu-win64" bash emulator/qemu/build_qemu_msys2.sh
```

See [emulator/README.md](emulator/README.md) for detailed architecture, DSP engine commands, and regression tests.

## What is excluded from Git

To respect Behringer / Music Tribe intellectual property, `.gitignore` excludes:

- `firmware/` and `firmware_extract/`
- All `*.update`, `*.img`, and `*.elf` files
- Extracted firmware trees (`emulator/run/corefs_tree/`, `analysis/decrypted_*/`, `analysis/update_*/`, `analysis/zip_*/`)
- Firmware RAM dumps (`emulator/run4/ram.bin`) and derived cipher/padding blobs
