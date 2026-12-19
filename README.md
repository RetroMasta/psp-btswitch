# btswitch: audio output switch for PSP Bluetooth mods (ARK-4)

btswitch is a kernel plugin for ARK-4 that makes an internal Bluetooth audio mod on the PSP 3000 easy to use. The Wi-Fi switch picks the output (speakers or Bluetooth), and a small badge on screen shows which one is active.

> **Note:** this plugin does not add Bluetooth to the PSP. It needs a hardware mod: a Bluetooth transmitter soldered inside the console (see [Requirements](#requirements)).

![btswitch settings menu on a PSP 3000 (R + START in the XMB)](images/menu.jpg)

## Features

- **Wi-Fi switch picks the output**: ON = Bluetooth only, OFF = speakers. Applied from boot.
- **Double press on ♪ (note)**: toggles the output, keeps the equalizer setting.
- **Speakers mode**: the headphone output (to the module) is muted.
- **Badge** in the top-left corner on every switch, in the XMB and optionally in games.
- **Power-off warning**: PSP turned off with POWER while the module is still powered = on-screen warning + blinking Wi-Fi LED, as a reminder to switch the module off (otherwise it drains the battery).
- **English or French** badges.
- **Customisation**: modern or classic theme, icon colours, background opacity, icon-only badges.
- **Settings menu in the XMB**: press **R + START**. Up/down to pick, left/right to change, ○ to save and close.

![Badges](images/badges.png)

![Badge in the XMB](images/badge.jpg)

## Requirements

- PSP 3000 with ARK-4 (tested on firmware 6.61, TA-095 motherboard).
- An internal Bluetooth transmitter wired to the headphone jack, with a switch that grounds the headphone-detect line when the module is on. The hardware mod is described in [this Reddit post](https://www.reddit.com/r/PSP/comments/1yoatrw/psp_3000_with_internal_bluetooth_switched_by_the/).

Other PSP models and setups are untested.

## Install

1. Copy `plugin/btswitch.prx` to `ms0:/SEPLUGINS/`.
2. Add this line to `ms0:/SEPLUGINS/PLUGINS.TXT`:
   `always, ms0:/SEPLUGINS/btswitch.prx, on`
3. Fully power off the PSP and turn it back on (ARK only reads the list at boot).

## Settings

`ms0:/SEPLUGINS/btswitch.ini` is created on first boot (1 = on, 0 = off). A missing key keeps its default.

| Key | Role | Default |
| --- | --- | --- |
| langue | Badge language: `en` or `fr` | en |
| wlan | Wi-Fi switch picks the output | 1 |
| double | Double press ♪ to toggle | 1 |
| icone | Badge on every switch | 1 |
| icone_jeux | Badge in games too | 0 |
| alerte | Warning at power-off if the module is powered | 1 |
| couleur | Coloured icon | 1 |
| led | Wi-Fi LED blinks during the warning | 1 |
| theme | `moderne` (rounded translucent badge) or `classique` (opaque, pixel font) | moderne |
| texte | 1 = icon + text, 0 = icon only | 1 |
| couleur_bt / couleur_hp / couleur_alerte | Icon colours: blue, green, orange, red, purple, cyan, pink, white | blue / green / orange |
| fond | Badge background opacity, 50 to 100 (moderne theme) | 90 |

## Troubleshooting

The log `ms0:/SEPLUGINS/btswitch.log` starts with a line such as `start v7.17 (en, moderne): XMB, mode BT, icone ok, alerte ok, ..., menu ok`. It confirms the version loaded and shows each feature as `ok`, `off` or `INTROUVABLE` (not found).

The ARK recovery menu, auto sleep and reboots are never blocked by the plugin.

## Build

Requires the [pspdev toolchain](https://github.com/pspdev/pspdev). In `plugin/src/`, run `make`.

The badge graphics are pre-rendered in `badges.h` by `gen-badges.py`, the menu font in `menufont.h` by `gen-menu.py` (Python + Pillow, [Inter](https://rsms.me/inter/) and DejaVu Sans fonts).

## Credits

- Plugin by RetroMasta, developed with Claude (Anthropic).
- Hardware mod based on the wiring by [Mundo Yakara](https://www.mundoyakara.com/2022/08/mod-audio-bluetooth-en-psp-3000.html).
- Uses the ARK-4 SystemControl API.

## License

MIT, see `LICENSE`.
