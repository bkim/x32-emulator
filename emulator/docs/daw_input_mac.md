# Feeding the emulator from Reaper or another DAW (macOS)

Play a multitrack recording into the console's inputs, as in a virtual
soundcheck, without a mixer at hand:

```
DAW tracks -> BlackHole 16ch -> emulated expansion card (Card 1-16) -> console channels -> your speakers
```

BlackHole is a free virtual audio device: whatever one program plays to it,
another can record. (Older guides use Soundflower for this. It is no longer
maintained and does not support Apple Silicon Macs, so use BlackHole.)

## 1. Install BlackHole

Get the **16ch** version for up to 16 tracks (for up to 32, see
[More than 16 channels](#more-than-16-channels)), either with [Homebrew](https://brew.sh):

```sh
brew install --cask blackhole-16ch
```

or from [existential.audio/blackhole](https://existential.audio/blackhole/).
Restart the Mac if the installer asks, or if the device does not show up in the
next step.

## 2. Set it to 48 kHz

Open **Audio MIDI Setup** (in Applications > Utilities), select **BlackHole
16ch** and set the format to **48,000 Hz**. The emulator refuses other rates.

Leave your speakers or headphones as the Mac's sound output. The emulator plays
to that device, so choosing BlackHole there would feed its output back into
its inputs.

## 3. Set up the DAW

In any DAW:

- Use BlackHole 16ch as the **output** device, at 48 kHz.
- Do not use BlackHole as the **input** device with monitoring on. The DAW would
  hear itself, and the level jumps up and stays there.
- Send each track to its own output, 1 to 16, and not to the master mix.

In Reaper:

1. **Settings > Audio > Device**: allow different input and output devices,
   choose **BlackHole 16ch** as the output device and something else as the
   input device, and request a sample rate of 48000.
2. On each track, open the routing window (**Route**), turn off **Master
   send** and add a hardware output: BlackHole channel 1 for the first track, 2
   for the second, and so on. Choose a mono output for a mono track.
3. Turn off record monitoring on all tracks.
4. Leave the track faders at 0 dB and bypass effects, so that the console gets
   what was recorded.

You will not hear the DAW itself, only the console.

## 4. Start the emulator with BlackHole as its card

- In the app: choose **BlackHole 16ch** under **Card inputs from**, then press
  **Start**. macOS asks for microphone access the first time, because it
  counts every audio input as a microphone.
- Or from `emulator/`:

  ```sh
  CARD="BlackHole 16ch" sh tools/run_x32_mac.sh
  ```

  Here the microphone request names your terminal program.

## 5. Route the card to the channels

On the console or in M32-Edit / X32-Edit, open **Routing > Inputs** and set
**1-8** to **Card 1-8** and **9-16** to **Card 9-16**.

If a track belongs on another channel, for example BlackHole channel 8 on
console channel 17, set that block of inputs to **User In** and choose **Card
8** for input 17 on the **User In** page.

Raise the main fader: it is down after each start.

### Keeping your real mixer's routing

Input routing is saved in scenes. Before you change it, save the original scene
under another name. When you are done, put the original routing back before
saving the scene that goes to the real mixer.

## If something is wrong

| What happens | What to check |
| --- | --- |
| No level on any channel | Is the DAW playing to BlackHole at 48 kHz? Are the inputs set to Card? Is microphone access allowed (System Settings > Privacy & Security > Microphone)? |
| Levels but no sound | The main fader, and the Mac's sound output. |
| "set it to 48000 Hz" | Step 2. Some programs change the rate when they open a project. |
| One sound, then the level stays high | The DAW is monitoring BlackHole as its input. See step 3. |
| Tracks on the wrong channels | The output number of each DAW track, then the console's input routing. |
| A gap of a few seconds | The Mac switched its sound output, for example to AirPods. The emulator follows it. |

To test without a DAW, choose **Test tones** in the app or start with
`CARD=tones`: channels 1 to 16 get a 1 kHz tone, each 3 dB quieter than the one
before.

## More than 16 channels

The emulated card has 32 channels. To use them all, install the **64ch** version
of BlackHole (Homebrew has no 32ch version):

```sh
brew install --cask blackhole-64ch
```

It can be installed next to BlackHole 16ch. Then follow the steps above with
these differences:

- Use **BlackHole 64ch** wherever they say BlackHole 16ch: the 48 kHz setting, the
  DAW's output device, and **Card inputs from** in the app or
  `CARD="BlackHole 64ch"` in Terminal.
- Send the tracks to outputs 1 to 32. Channels 33 to 64 are ignored.
- Under **Routing > Inputs**, also set **17-24** to **Card 17-24** and **25-32** to
  **Card 25-32**.

All 32 card channels have been checked with test tones sent straight to the card,
but not yet with BlackHole 64ch itself.

The buffer settings are described in the [README](../README.md#buffers).
