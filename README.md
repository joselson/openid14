# openid14

An unofficial mixer for the **Audient iD14 MKII** on Linux. Audient's own app only runs on Windows and macOS; this one talks to the interface directly over USB while sound keeps playing.

![The openid14 window: a headphone dial beside the channel list](docs/screenshot.png)

- Level, balance and mute for the mics and the computer's sound, and for the digital inputs and cue mixes under **All channels**.
- **S** on a channel plays it on its own, even while it is muted. Solo ends when Openid14 closes.
- **+10** on a mic boosts it by 10 dB before anything else, so recordings and calls get louder too.
- **Presets** keep whole setups: every channel in all three mixes and the mics' boost, but not the headphone or speaker level.
- A dial for the headphones or the speakers, each with a mute, plus Dim, Mono, Phase, Alt and Talk.
- **Hear my mic** turns hearing yourself through the interface on or off. Recordings and calls are not affected.
- Levels are remembered, and given back to the interface after a replug or reboot the next time Openid14 is open. The mics and talkback always start off.

## Status

This is a young project, written with a lot of help from an AI assistant (Claude) and tested on one iD14 MKII. **Use it at your own risk, and keep your headphones off your ears the first time you try each control.** It never asks the interface for more than 0 dB on a fader.

The tests run against a simulated interface. On real hardware, these haven't been confirmed yet: Computer 5/6, solo, presets, the +10 dB boost, and restoring levels after a replug. Reports are welcome in the issues.

Only the iD14 **MKII** (USB `2708:0008`) is supported. Other iD interfaces use other addresses, so it doesn't connect to them.

## Install

It is made for [Omarchy](https://omarchy.org), whose theme and language it follows. It should work on other Linux desktops with Qt 6, but that is untested.

On Arch and Omarchy:

```
sudo pacman -S --needed base-devel cmake libusb qt6-base qt6-declarative qt6-svg qt6-wayland
git clone https://github.com/joselson/openid14.git
cd openid14
bin/build
cmake --install build --prefix ~/.local
```

Then allow yourself to control the interface, as below, and start **Openid14** from the app launcher.

To remove it, run `xargs rm < build/install_manifest.txt` in the same folder.

### Permission

The logged-in user needs access to the interface. Put this in `/etc/udev/rules.d/70-audient-id14.rules`, then plug the interface in again:

```
SUBSYSTEM=="usb", ENV{DEVTYPE}=="usb_device", ATTR{idVendor}=="2708", ATTR{idProduct}=="0008", TAG+="uaccess"
```

Only one program can control the interface at a time, so disconnect others, such as MixiD, first.

## Open it from Omarchy's sound button

Optional, and only for Omarchy. In the folder you cloned:

```
omarchy/audio-panel install
```

The panel behind the bar's sound button then gets an **iD14 mixer** row while an iD14 is plugged in, and a middle-click on the button opens the mixer directly. `omarchy/audio-panel remove` goes back to Omarchy's own panel; do that before uninstalling openid14.

Omarchy's files aren't changed. The bar uses a copy of its audio panel with [a small patch](omarchy/panel.patch), and a hook rebuilds that copy after each `omarchy update`, so you keep getting Omarchy's improvements. If the patch stops fitting, the working copy stays and a notification says so. If you already use your own customized audio panel, the installer stops rather than replace it.

## Shortcuts

| Key | Action |
| --- | --- |
| Space | Hear my mic, on or off |
| M | Mute the headphones |
| Shift+M | Mute the speakers |
| D | Dim the sound |
| Left, Right | Choose a fader |
| Up, Down | Move it by 1 dB |
| S | Hear only the chosen channel |
| B | Boost the chosen mic by 10 dB |
| P | Presets |
| A | Show or hide all channels |
| ? | Show or hide the shortcuts |
| Q | Quit |

Turn the dial, or drag up or down on its middle. Drag a fader from anywhere on it. Hold Shift for small steps. The mouse wheel moves a level by 1 dB. Double-click a balance slider to center it.

## What it can't know

- **The headphone level can't be read.** After the knob is turned, Openid14 shows "Set by knob" and forgets its own value. If the knob is turned while Openid14 is closed and the interface is then unplugged, Openid14 can't tell, and restores the last level it knew.
- **Mixer levels can't be read either.** They show "Not set" until moved, and changes made by another program don't appear here.
- **Output routing isn't included.** Cue A and Cue B are only heard where something else has routed them.

## Development

`bin/test` builds everything and runs the tests, which need no interface. `omarchy/test` checks the audio panel's patch against the installed Omarchy; it was made on Omarchy 4.6.3.

Some reads, such as of the output routing, hang the iD14's firmware until it is power-cycled. Reads are therefore limited to a short list in `src/id14.cpp`; please don't add to it without a good reason to think the read is safe.

Settings are kept in `~/.local/state/openid14/state.json`, and presets in `~/.local/share/openid14/presets.json`.

## Credits

- The USB protocol comes from [MixiD](https://github.com/TheOnlyJoey/MixiD) (MIT License) and its contributors. It also covers other iD interfaces.
- The notes in [monix](https://github.com/sKuhLight/monix) helped confirm the order of the mixer's channels.
- The project started from the [Omarchy](https://omarchy.org) app templates by David Heinemeier Hansson (MIT License).

Not affiliated with, or endorsed by, Audient. "Audient" and "iD14" are used only to say which hardware this is for.

[MIT License](LICENSE)
