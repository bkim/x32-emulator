# x32emu

Emulator project for the Behringer X32 / Midas M32 digital mixing console.
The real firmware (`dcpapp.bin`, SHARC DSP images, surface MCUs, FPGA bitstreams)
is the software; this project provides the hardware and a native physical console.

The emulator boots the real 4.13 firmware end to end: GUI rendering (VNC),
OSC control (UDP 10023), SD-backed persistence. No Python is used at runtime;
the tool is C++20 + CMake, the machine is a patched QEMU.

## Getting Firmware (User-Supplied)

No Behringer firmware, extracted binaries, or SD card images are included in this
repository or its releases. See the root [README](../README.md) for the full
quick-start guide.

1. Download the official X32 firmware (**4.13** recommended) from the
   [Behringer Support page](https://www.behringer.com/en/support)
   (search for **X32 → Firmware**) and unzip `X32_Firmware_4.13.update`.
2. Either open **`x32launcher`** (home page GUI for Linux, macOS, and Windows)
   and click **Prepare SD + ELF**, or run the CLI commands below:

```sh
x32emu verify  X32_Firmware_4.13.update                          # verify header + member MD5s
x32emu mk-sd   X32_Firmware_4.13.update run/sd_core.img          # build 128 MB bootable SD image
x32emu mk-elf  X32_Firmware_4.13.update run4/dcpapp.elf          # build ARM926 ELF + boot config
```

## macOS: run script, multichannel input, and remote editors

These additions are specific to this fork.

### Quick start

From `emulator/`, with the firmware update file in `firmware/` at the top of the
repository (that folder is git-ignored):

```sh
sh tools/build_mac.sh                # the emulator, and QEMU the first time
sh tools/run_x32_mac.sh              # Ctrl-C to stop; --no-panel for no window
```

On macOS `build_qemu.sh` puts the Python modules that QEMU's configure needs
(`distlib`, `tomli`) in a private environment in `QEMU_DIR`; set `PYTHON` to use
a Python of your own.

The script keeps an SD card image in `run/sd_mac.img`, so console settings
persist. The console itself saves only about every 100 seconds, and only if
something changed (an old image date is normal), so on exit the
script sends its shutdown command (`/-stat/lock 2`), which saves at once; killing
QEMU directly can lose recent changes. The main fader starts at -oo after each
boot while the console's Safe Main Levels preference is on. It boots as an M32; set `MODEL=X32` for an X32. Other settings are
environment variables, listed at the top of the script.

### Mac app

For all the steps from nothing to a running mix, see the
[quick start](../README.md#apple-silicon-mac-quick-start-with-reaper-and-m32-edit).

`tools/build_mac_app.sh` builds **X32 Emulator.app**, which starts the emulator
with a double click:

```sh
sh tools/build_mac_app.sh
```

It needs Apple's command line tools (`xcode-select --install`) and CMake, and for
the patched QEMU also Ninja, pkg-config, GLib, pixman and libslirp; it prints the
Homebrew command for whatever is missing. QEMU is downloaded and built the first
time, which takes several minutes. The app ends up in `build-app/`; drag it to
Applications.

On first use, choose the firmware file. After that the app starts the console as
soon as it opens. Stop, or quitting the app, saves the console's settings first.
The firmware copy, an SD card image per firmware version and the logs are in
`~/Library/Application Support/X32 Emulator`. **File > Import SD Card** copies
in a card made by `run_x32_mac.sh`, such as `run/sd_mac.img`; use one made with
the same firmware version.

The app runs the same `run_x32_mac.sh`. Settings without a control in the
window can be set with, for example:

```sh
defaults write org.x32emu.console Environment -dict CARD_BUFFER 1024
```

The app is built for the kind of Mac it is built on, and it still needs Apple's
command line tools there, because the engine compiles the console's DSP code.
It is not signed with an Apple developer identity (`SIGN_ID` sets one), so
macOS blocks a copy downloaded by someone else. Share the script instead. If you
do pass the app on, note that it contains QEMU (GPLv2) and other open source
libraries, whose licences then apply.

### 16- or 32-channel input from a DAW

**[Step-by-step guide for Reaper and other DAWs](docs/daw_input_mac.md).** In
short: install BlackHole 16ch, set it to 48 kHz, send your DAW's tracks to it,
then:

```sh
CARD="BlackHole 16ch" sh tools/run_x32_mac.sh
```

Channels 1-16 of the device appear as Card 1-16; select them on the console
under Routing > Inputs (or User In). For up to 32 channels, install BlackHole
64ch and use `CARD="BlackHole 64ch"`; its first 32 channels are Card 1-32.
Use a different device for the DAW's own input, or it will feed back.
`CARD=tones` sends a test tone on each of channels 1-16.

`tools/card_bridge_mac.cpp` connects the device to the engine's
`--card-bridge` TCP port, sending audio in blocks. Every 10 seconds it logs dropped frames and
underruns; frames dropped while the console boots are expected.

### What you hear

The script sends the console's monitor bus to your audio device, so solo works;
with nothing soloed it plays the console's monitor source. `OUT_TAP=main` sends
the main mix instead. In the app, choose either one under **Listen to** before
pressing Start.

### Buffers

All sizes are sample frames at 48 kHz (48 = 1 ms).

| Variable | Default | What it does |
| --- | --- | --- |
| `CARD_BUFFER` | 2048 | Input buffer before the console (holds at most 4x). `1024` gives less delay with less margin. |
| `CARD_BLOCK` | 64 | Frames per packet between engine and bridge. `1` is the original protocol. |
| `OUT_BUFFER` | 1024 | Output audio queued after the console (512 to 12288). |
| `OUT_DEVICE_BUFFER` | 256 | Each of CoreAudio's three buffers after that (128 to 1024). |

Together the output buffers queue `OUT_BUFFER` + 3 x `OUT_DEVICE_BUFFER` frames:
1792 (37 ms) by default, before the audio device's own delay. On an M3 Max the
defaults, and also 512 with 128 (19 ms), had no output dropouts after boot in a
30-second test. If you hear dropouts, raise them; `OUT_BUFFER=4096
OUT_DEVICE_BUFFER=1024` (149 ms) is the most cautious setting tested.
`STATS=file` writes the engine's counters, including
`out_underruns` (which also counts the silent boot period).

The bridge packet is `u32 magic 'CRD2', seq, frames, channels=32`, then
`frames * 32` floats, in both directions; the bridge answers each packet with
one of the same size (`src/dsp/card_link.h`).

### X32-Edit / M32-Edit

Point the editor at `127.0.0.1`. `tools/osc_relay.py` sits between it and QEMU
and does two things: it replaces the console's private address in replies, and
it renews the editor's subscriptions every 8 seconds. M32-Edit was seen to send
no `/renew` to the emulator, which froze its meters after about 25 seconds.
It also sends `/xremote` for subscribed editors, so they are told about changes
made on the console, such as the other fader of a linked pair.

### Timing fixes

- `qemu/patch_clock.py`: QEMU's i.MX25 clock reset value gave half the timer
  rate the real bootloader leaves, so the firmware ran its timers at half speed.
- `qemu/patch_poll.py`: without `ppoll` (macOS), QEMU rounded microsecond
  timers up to 1 ms, so meter levels refreshed only about once a second.
- The DSP server answers QEMU's reads every 16 sample frames instead of up to
  every 256 (`src/dsp/serve_slices.h`).
- Each control word from the console advances the DSPs only 512 cycles. The
  engine now runs steps that short on one thread instead of waking the second
  DSP's thread. On an M3 Max this cut the audio loop's load from 88% to 61% of
  real time and its longest stall from about 16 ms to 5 ms, which is what makes
  the small output buffers possible.
- The DSP a control word goes to also gets 512 cycles that do not count as
  audio time. The Mix DSP needs almost its whole 8-sample slot for audio, so
  bursts of words (meter reads, fader moves) made it finish late, and the
  output repeated 8 old samples: about one to two clicks a second. With the
  extra cycles a 3-minute test recording had none.

- The audio no longer stops while DSP code is compiled. The engine translates DSP
  code to native code with the C++ compiler, and used to do that on the audio
  thread whenever the firmware reached code it had not seen, such as a new
  effect type: a pause of 2 to 4 seconds each time. The FX DSP's effects are
  reached only through jump tables, so the engine now also compiles what lies
  between the parts it can reach, once, at boot (`jit_fill_gaps`). Anything
  still missed is compiled on another thread (`jit_background`) and interpreted
  meanwhile, which can stutter but does not stop. The first start after a
  firmware or engine change takes a few seconds longer; results are kept in
  `x32_jit_cache` in the temporary directory, or in `X32_JIT_CACHE`.
- The engine no longer keeps every word the DSPs send to the console. That list
  grew by about 0.6 GB an hour, and each time it had to move, the audio could
  drop out.
- The statistics file (`STATS` / `--stats`) is written on a thread of its own,
  so a slow disk cannot hold up the audio.
- On macOS the threads that compute the audio (both DSPs and the card bridge)
  run at a fixed priority of 47 instead of the default 31, so that other work on
  the Mac is less likely to hold them up. `ps -M -p PID` shows it.

Rebuild QEMU after pulling changes to `qemu/`.

### Float rounding

The firmware sets the DSPs' truncate bit (`MODE1` bit 15), and the engine now
follows it for float results (`FloatRounding` in `src/dsp/sharc_core.cpp`).
With round-to-nearest, a slow envelope's step could be smaller than half a unit
in the last place and get lost: a Precision Limiter with a release of about
400 ms or more never let go of its gain reduction. The hardware computes in
40 bits and drops the extra bits on a 32-bit store; the engine keeps 32 bits
throughout, so results can still differ from hardware in the lowest bits.

### Tests

```sh
python3 tools/test_osc_relay.py
c++ -std=c++17 tools/test_card_link.cpp -o /tmp/t_link && /tmp/t_link
c++ -std=c++17 tools/test_serve_slices.cpp -o /tmp/t_slices && /tmp/t_slices
c++ -std=c++17 -Itools tools/test_card_bridge.cpp -o /tmp/t_ring && /tmp/t_ring
c++ -std=c++17 -O2 tools/card_bridge_mac.cpp -framework CoreAudio -framework CoreFoundation -o /tmp/card_bridge
python3 tools/test_card_bridge.py /tmp/card_bridge
# after tools/build_mac.sh, which generates a header these two need
c++ -std=c++20 -O2 -fno-math-errno -fno-trapping-math -Isrc -Ibuild-mac/generated \
  tools/test_fp_rounding.cpp src/dsp/sharc_core.cpp src/dsp/sharc_jit.cpp \
  src/ldr/*.cpp -o /tmp/t_fp && /tmp/t_fp
c++ -std=c++20 -O2 -fno-math-errno -fno-trapping-math -Isrc -Ibuild-mac/generated \
  tools/test_jit_background.cpp src/dsp/sharc_core.cpp src/dsp/sharc_jit.cpp \
  src/ldr/*.cpp -o /tmp/t_jit && /tmp/t_jit
c++ -std=c++20 -O2 -Isrc tools/test_stats_writer.cpp -o /tmp/t_stats && /tmp/t_stats
```

With an emulator running as `CARD=tones` on a throwaway SD image (it changes
input routing), `python3 tools/card_input_check.py` checks all 16 levels.
`python3 tools/tone_click_check.py REC.wav` counts clicks in a recording of
channel 1's 1 kHz tone; its header says how to make one.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target x32emu x32panel x32launcher
```

## Usage

### Home page launcher (`x32launcher`)

`x32launcher` is a cross-platform app (Linux, macOS, Windows) that lets you:

- Browse for or auto-detect `x32emu`, `x32panel`, and patched `qemu-system-arm`
- Select `X32_Firmware_4.13.update`, verify it, and generate `sd_core.img` and `dcpapp.elf`
- Scan host audio devices and route host input L/R or a WAV file to any X32 channel pair
- Configure the tone generator, output tap (`main`/`monitor`), WAV recording, X-USB, PCM bridge, and AES50 endpoints
- Launch and stop the full emulator stack with live status and logs

### Native macOS & Windows panels

On macOS, CMake builds the native Cocoa/QuartzCore virtual X32 console (`x32panel` from `src/panel/macos_panel.mm`, `surface_proto.cpp`, `vnc_client.cpp`), launched automatically by `tools/run_x32_console.sh --panel` (default on macOS). It displays QEMU's live 800×480 TFT VNC screen alongside 25 motorized faders, colored scribble strips (`'D'`), `SEL`/`SOLO`/`MUTE` LEDs (`'L'`), channel & Main L/R/Solo meters (`'M'`), bank layer switches, and screen encoders over `X32_SURFACE_SOCK`. Headless validation runs via `x32panel --self-test`.

On Windows with Visual Studio or another CMake-supported Win32 toolchain, the
build also produces `x32panel.exe`. It is a native Win32/GDI full-size-console
surface (`src/panel/win32_panel.cpp`).

The WSL build continues to produce only the headless `x32emu` target because
the panel target is guarded by `WIN32`/`APPLE`.

```sh
x32emu inspect X32_Firmware_4.13.update        # verify container, list components
x32emu verify  X32_Firmware_4.13.update        # verify header + all member MD5s
x32emu extract X32_Firmware_4.13.update out/   # decrypt all members
x32emu tamper  X32_Firmware_4.13.update prefs/sysprefs "bright 80" "bright 81" out.update
x32emu mk-sd   X32_Firmware_4.13.update sd.img # build a bootable 128 MB SD card
x32emu mk-elf  X32_Firmware_4.13.update dcpapp.elf # build ARM926 ELF + boot config
x32emu run     X32_Firmware_4.13.update        # boot dcpapp.bin on the patched QEMU
```

`mk-sd` builds the complete card natively: MBR, and a corefs partition
containing all 197 package members in the on-disk corefs format with the DCP
rolling-cipher file encryption (byte-identical to the earlier research
tooling). The firmware creates the userfs on its second partition at first
boot.

Booting needs the patched QEMU (devices `fsl_esdhc`, `fsl_cspi`, `x32-fpga`,
`x32-dsp` with `X32_DSP_SOCK` co-simulation bridge, `x32-panel`, LAN9118
vendor PHY registers, UART2/UART3 surface and expansion board responders with
`X32_SURFACE_SOCK`, VNC):

```sh
sh qemu/build_qemu.sh                                   # build patched QEMU (WSL or macOS)
x32emu mk-sd X32_Firmware_4.13.update run/sd.img
x32emu run X32_Firmware_4.13.update \
    --workdir run --sd run/sd.img
```

For the turnkey live console (native macOS `x32panel` + VNC GUI + OSC + live Dual-SHARC DSPs + dynamic FPGA routing + UART2 surface socket) run:

```sh
sh tools/run_x32_console.sh --list-audio
sh tools/run_x32_console.sh --panel --audio-out coreaudio --audio-in coreaudio --audio-in-ch 1
```

Or run QEMU + `x32emu dsp-server` + `dsp-bench` explicitly (`--gui` starts VNC on localhost:5900, HMP monitor on 127.0.0.1:4590, and OSC forwarded on UDP 10023; `--audio-in` / `--audio-in-dev` / `--audio-out` / `--audio-out-dev` / `--audio-in-ch` select macOS CoreAudio devices):

```sh
x32emu dsp-bench run4/rec_fader.txt --seconds 2.0
x32emu dsp-server --sock /tmp/x32_dsp.sock --tone-ch 1 --tone-freq 1000 --tone-amp 0.25 --audio-out coreaudio
x32emu mk-sd X32_Firmware_4.13.update run/sd.img
X32_DSP_SOCK=/tmp/x32_dsp.sock X32_SURFACE_SOCK=/tmp/x32_surf.sock x32emu run X32_Firmware_4.13.update --sd run/sd.img --gui --timeout 0
```

It requires the patched QEMU (`qemu/build_qemu.sh`); the tool prefers
`$HOME/qemu/build/qemu-system-arm` (macOS) or `/root/qemu/build/qemu-system-arm`
(WSL/Linux) and honours `X32_QEMU`.
`tools/run_gui.sh` is a headless-DSP thin script equivalent.

### SHARC DSP interpreter, live co-simulation & regressions

`x32emu` includes a high-speed cycle-driven ADSP-21371 SHARC interpreter (`src/dsp/sharc_core.cpp`)
plus a lockstep Dual-SHARC Mix+FX co-simulation server (`src/dsp/dsp_server.cpp`, `x32emu dsp-server`)
that boots real `binary/mixdsp_image_48k_2` and `binary/fxdsp_image_48k_2` images
from their SPI-slave boot kernels, runs chained ping-pong SPORT DMA & inter-DSP float SPORT fabric,
processes live ARM FIQ parameter/readback frames, and feeds live meters and CoreAudio/WAV output:

```sh
sh tools/dsp_sport_regress.sh           # chained SPORT DMA interrupt servicing (Mix & FX)
sh tools/dsp_spiboot_regress.sh         # real SHARC SPI-slave boot kernel + 0x73E handshake
sh tools/dsp_fader_regress.sh           # end-to-end OSC fader -> ARM -> Mix SHARC -> SPORT TX (-20.04 dB)
./build/x32emu dsp-bench run4/rec_fader.txt --seconds 2.0  # 2-thread Mix+FX real-time benchmark
python3 tools/fpga_bitstream_regress.py # Lattice ECP5 LFE5U-25 bitstream & 7562 frame CRC16s
python3 tools/fpga_stream_regress.py    # live CSPI2 ECP5 bitstream & configured table writes
python3 tools/fpga_route_live_regress.py # live OSC -> CSPI2 FPGA routing -> SPORT audio matrix
python3 tools/board_enum_regress.py     # UART3 & UART2 Board #0..#13 enumeration (zero n/a)
python3 tools/cosim_live_regress.py     # Live QEMU <-> Dual-SHARC co-sim, meters, WAV & fader delta
python3 tools/surface_io_regress.py     # Bidirectional UART2 TX capture + fader/mute injection
python3 tools/panel_live_regress.py     # Live QEMU + Dual-SHARC + native macOS x32panel --self-test
```

`x32emu run` builds the bootloader hand-off config blob (`:CFG...`) and loads it
at 0x78000000 before starting `dcpapp.bin` at 0x80000000. Bring-up debug switches
and findings are in `BRINGUP_NOTES.md`.

Firmware files are user-supplied; none are redistributed.

## Layout

```
src/dcp/    DCP container: MD5, rolling XTEA, parse/verify/decrypt/encrypt/reseal
src/dsp/    ADSP-21371 SHARC interpreter + LLVM/Clang JIT v2 + live Dual-SHARC co-sim server
src/emu/    ELF32 wrapper + QEMU launcher
src/launcher/ cross-platform home page launcher app (x32launcher)
src/ldr/    SHARC LDR / SPI image loader
src/model/  full-size X32 model profile (member roles, surface hw revision)
src/panel/  native macOS Cocoa/VNC + UART2 surface UI (x32panel) & Win32 panel
docs/       how-to guides
tools/      launchers (`run_x32_console.sh`), regression suite, OSC/FPGA tools
```

See also: `EMULATION_STATUS.md` (hardware audit) and `BRINGUP_NOTES.md` (stage-1 findings).
