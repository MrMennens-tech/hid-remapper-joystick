# Handoff: TechRemap for Raspberry Pi Pico 2 W (classic Bluetooth)

> **Voor Mark:** geef dit bestand (of de link ernaar) aan de andere AI-tool. Het
> staat in het Engels omdat AI-tools daar het best mee werken; de app blijft
> Nederlands/Engels.

This document briefs an AI coding agent (or a developer) who has to write a
**Raspberry Pi Pico 2 W** version of TechRemap: a USB dongle that receives
**classic Bluetooth (BR/EDR) HID** controllers and remaps them, the same way the
existing nRF52840 version does for Bluetooth Low Energy devices.

Repository: https://github.com/MrMennens-tech/hid-remapper-joystick
Working branch: [`claude/simplify-hid-ui-yNeiI`](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI)
(all links below point at that branch).

---

## 1. Why this version is needed

The nRF52840 can only do Bluetooth Low Energy. Many game controllers are
**classic Bluetooth only**. The case that started this: the
**abxylute M4 Snap-On** controller. Windows shows it under `BTHENUM` with
service class `1124` (HID over classic BT) in all three of its modes:

| Mode | VID:PID | Shows up as |
|---|---|---|
| GamePad mode | `1949:0402` | generic HID gamepad |
| "Pro controller" mode | `057E:2009` | Nintendo Switch Pro Controller |
| PS mode | `054C:09CC` | Sony DualShock 4 (v2) |

An Ipega PG-9023 is another test device the user owns. Their own BLE devices
(an nRF52832 "BLE Button" and an Adaptive Switch) already work on the
nRF52840 version.

The Pico 2 W has a CYW43439 radio that does classic Bluetooth + BLE, driven by
**BTstack** (bundled in pico-sdk). So the plan is:
**controllers -> classic BT (BTstack HID host) -> remapper core -> USB device (TinyUSB) -> PC**.

## 2. Ground rules (from the project owner)

- Built on **jfedor2's HID Remapper** (MIT). Keep the copyright and credit:
  [LICENSE](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/LICENSE).
  The product is **TechRemap by Mennens.Tech**.
- **Check the BTstack licence before shipping.** BTstack is free for
  non-commercial use; Raspberry Pi has a licence that covers BTstack on RP2
  chips with the CYW43 radio. Read
  `pico-sdk/lib/btstack/LICENSE` and the Raspberry Pi note in pico-sdk, and
  write the result down in the repo. Do not assume.
- **Do not change the upstream config format or commands.** `CONFIG_VERSION`
  stays 18 so jfedor2's own config tool keeps working. TechRemap features
  go through the extension commands (numbered 64 and up), see section 5.
- Put the word **"Bluetooth"** in the USB product name (the nRF52840 build
  is "MT Bluetooth Hub", manufacturer "Mennens.Tech"). jfedor2's tool and the
  TechRemap app both detect the Bluetooth variant from that word. Suggestion:
  "MT Bluetooth Hub" as well, or "MT Bluetooth Classic Hub".
- Say honestly what is untested on hardware.
- No secrets in the repo. No AI model names in commits.
- The audience is therapists and accessibility users: things must "just work"
  and pairing must be doable from the app.

## 3. Repository map (what to read first)

| What | Path | Why it matters |
|---|---|---|
| Project guide | [CLAUDE.md](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/CLAUDE.md) | layout, build commands, data model |
| TechRemap extensions spec | [TECHREMAP.md](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/TECHREMAP.md) | every extension command, incl. the Bluetooth ones |
| Upstream Bluetooth docs | [BLUETOOTH.md](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/BLUETOOTH.md) | how the BLE variant behaves for users |
| **Remapper core (shared)** | [firmware/src/](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI/firmware/src) | platform-independent; reuse as-is |
| Core API | [firmware/src/remapper.h](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/remapper.h) | `parse_descriptor`, `handle_received_report`, `device_connected_callback`, `set_input_state`, `process_mapping`, `monitor_usage`… |
| Platform hooks to implement | [firmware/src/platform.h](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/platform.h) | persist config, reset to bootloader, **`pair_new_device()`**, **`clear_bonds()`**, mutexes, time, unique id, GPIO masks |
| Config protocol | [firmware/src/config.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/config.cc), [firmware/src/types.h](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/types.h) | feature report 100, `ConfigCommand` enum (64-73 are TechRemap) |
| Extension structs | [firmware/src/techremap_ext.h](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/techremap_ext.h) | `tr_info_t`, `tr_led_t`, `tr_bt_device_t`, `tr_analog_t`, board IDs |
| Extensions, RP2040 version | [firmware/src/techremap_ext.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/techremap_ext.cc) | flash-sector storage, WS2812, pin names |
| RP2040 main loop | [firmware/src/main.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/main.cc) | GPIO/ADC reading, flash persist, TinyUSB device task: **the base for the Pico 2 W main** |
| USB device side | [firmware/src/tinyusb_stuff.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/tinyusb_stuff.cc), [firmware/src/our_descriptor.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/our_descriptor.cc) | descriptors of the emulated devices, USB strings |
| RP2040 build | [firmware/CMakeLists.txt](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/CMakeLists.txt) | targets, `PICO_BOARD` variants, `TECHREMAP_BOARD_ID` |
| Board headers | [firmware/src/boards/](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI/firmware/src/boards) | pins, `NADCS`, LED per board |
| **BLE version main (template!)** | [firmware-bluetooth/src/main.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware-bluetooth/src/main.cc) | how a wireless host feeds the core: connect → descriptor → `parse_descriptor(...)` → reports → `handle_received_report(...)`; interface number = `conn_idx << 8`; bonds; scanning; pairing mode |
| BLE TechRemap layer (template!) | [firmware-bluetooth/src/techremap_ble.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware-bluetooth/src/techremap_ble.cc), [.h](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware-bluetooth/src/techremap_ble.h) | device list (cmd 69), forget (70), rename (71), analog (72/73), RGB LED, GPIO with printed pin numbers, settings persistence |
| BLE build | [firmware-bluetooth/CMakeLists.txt](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware-bluetooth/CMakeLists.txt) | shows which core files are shared (`../firmware/src/...`) |
| CI | [.github/workflows/](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI/.github/workflows) | `build-rp2040.yml`, `build-nrf52.yml`: add a job/matrix entry for Pico 2 W |
| **Web app (TechRemap)** | [techremap/](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI/techremap) | no build step, ES modules |
| App: WebHID + commands | [techremap/device.js](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/techremap/device.js) | `loadExt`, `loadBtDevices`, `forgetBtDevice`, `setBtName`, `pairNewBtDevice`, `previewAnalog`, `isBluetoothVariant` |
| App: UI | [techremap/app.js](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/techremap/app.js) | `BOARD_NAMES`, `isBtBoard()`, `pinLabel()`, `renderBt()`, `FIRMWARE` list |
| App: translations | [techremap/i18n.js](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/techremap/i18n.js) | Dutch is the source text; every new string needs an English entry |
| App: logic tests | [techremap/model.test.js](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/techremap/model.test.js) | `node --test techremap/model.test.js` |
| Firmware downloads | [techremap/firmware/](https://github.com/MrMennens-tech/hid-remapper-joystick/tree/claude/simplify-hid-ui-yNeiI/techremap/firmware) | ready `.uf2` files the app offers |

Do **not** modify `config-tool-web/` (upstream reference).

## 4. Architecture to build

```
 classic BT controller ──(BR/EDR, L2CAP PSM 0x11/0x13)──► BTstack hid_host
                                                            │ descriptor, input reports
                                                            ▼
                         remapper core (firmware/src: remapper.cc, config.cc, …)
                                                            │ process_mapping()
                                                            ▼
                               TinyUSB device (our_descriptor.cc) ──USB──► PC
```

Suggested layout: a new directory `firmware-pico2w/` (or a new target in
`firmware/CMakeLists.txt` with `PICO_BOARD=pico2_w`) with its own `main.cc`
and `techremap_bt.cc`, compiling the shared core files from `firmware/src`
exactly like `firmware-bluetooth/CMakeLists.txt` does.

Key pieces:

1. **Build**: pico-sdk 2.x, `PICO_BOARD=pico2_w` (RP2350 + CYW43439). Link
   `pico_cyw43_arch_none` (or `_threadsafe_background`), `pico_btstack_classic`
   (and `pico_btstack_ble` if BLE devices should work too, which would make
   this a superset of the nRF52840 version), `pico_btstack_cyw43`,
   `tinyusb_device`. Needs a `btstack_config.h` with HID host enabled
   (`ENABLE_CLASSIC`, `ENABLE_L2CAP_ENHANCED_RETRANSMISSION_MODE` is not
   needed for HID, `MAX_NR_HID_HOST_CONNECTIONS`, `NVM_NUM_LINK_KEYS`, …).
2. **HID host**: BTstack's `hid_host` API (see BTstack example
   `hid_host_demo.c`): `hid_host_init`, `hid_host_connect`,
   `HID_SUBEVENT_DESCRIPTOR_AVAILABLE` → `hid_descriptor_storage_get_descriptor_data`
   → call `parse_descriptor(vid, pid, desc, len, interface, 0)`;
   `HID_SUBEVENT_REPORT` → `handle_received_report(report, len, interface)`.
   Get VID/PID via the Device ID (PnP) SDP record if possible; the core uses
   them for quirks.
3. **Discovery and pairing**: inquiry for Class of Device "peripheral"
   (major class 0x05), connect, Secure Simple Pairing with
   "just works" (`gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT)`),
   legacy PIN fallback "0000". Store link keys (BTstack TLV in flash: give it
   its own flash area, away from the config sector and the TechRemap sector).
   Also accept incoming connections from bonded devices (most controllers
   reconnect to the host themselves; set the dongle connectable and
   `hid_host` to accept).
4. **Pairing UX**: `pair_new_device()` (upstream command 12, the app's
   "Koppel een nieuw apparaat" button) starts inquiry + auto-connect to the
   first HID device found for ~60 s; `clear_bonds()` (command 13) removes all
   link keys. A button on a GPIO (BOOTSEL cannot be read easily while running
   on the W; pick a GPIO) can do the same as on the nRF52840 boards.
5. **Interface numbers**: like the BLE build, use `conn_idx << 8` so each
   connected device gets its own interface in the core.
6. **Main loop**: copy the structure of `firmware/src/main.cc` (tud_task,
   GPIO/ADC reads, `process_mapping`, `send_report`, persist) and add the
   BTstack run loop (`cyw43_arch_poll()` or the background variant). Mind the
   threading: the core is not thread-safe; feed it from one context or use
   the `my_mutex_*` hooks.
7. **LED**: the Pico 2 W's onboard LED is on the CYW43 (`cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, …)`),
   so no PWM colours. Use it for status (blink = pairing, steady = connected),
   and offer the WS2812 strip for layer colours via the existing RP2040
   `ws2812_led.cc` (PIO).

### Controller specifics (known pitfalls)

- **Generic HID gamepad (1949:0402)**: should work with the standard descriptor.
- **Switch Pro Controller (057E:2009)**: by default sends simple reports
  (ID `0x3F`) that the descriptor describes; the full mode (`0x30`) needs
  subcommands. Start with `0x3F`. Note that `firmware/src/switch_pro.cc`
  exists (that is for emulating one, not for reading one).
- **DualShock 4 (054C:09CC)**: over BT it first sends short reports (ID
  `0x01`); full reports (`0x11`) only after reading feature report `0x02`
  (or `0x05`). The `0x11` report is not described by the BT descriptor in a
  way the parser handles well: may need a quirk / special case. Start with
  the short report.
- The nRF52840 build had a bug where report ID 0 got an extra byte
  prepended (one-byte shift): check that reports without IDs reach
  `handle_received_report` unchanged.

## 5. Extension commands the app expects

All over feature report 100 (32 bytes: `[version=18, command, payload…, crc32]`,
max 26 payload bytes on set, 28 on get). Full spec in TECHREMAP.md and
`techremap_ext.h`.

| No. | Command | Pico 2 W notes |
|---|---|---|
| 64 | `TR_GET_INFO` | reply `tr_info_t`; set `board` to a **new board ID: 11** (add `TECHREMAP_BOARD_PICO2W 11` in `techremap_ext.h`; 8-10 are the nRF52840 boards) |
| 65/66 | `TR_SET_LED` / `TR_GET_LED` | layer colours (strip) + brightness |
| 67/68 | `TR_SET_PIN_NAME` / `TR_GET_PIN_NAME` | names for GPIO pins |
| 69 | `TR_BT_GET_DEVICE` | list of bonded + connected devices with name and flags (connected / paired / inputs coming in) |
| 70 | `TR_BT_FORGET` | unpair one device (address) |
| 71 | `TR_BT_SET_NAME` | own name for a device |
| 72/73 | `TR_SET_ANALOG` / `TR_GET_ANALOG` | which pins are analog (GPIO26-28 on the Pico; usage `0xFFF8000N`, raw 0-4095). On the RP2040 boards N = ADC channel, on the Bluetooth boards N = pin number: pick one and tell the app (`sourceName()` in app.js) |
| 12/13 | upstream `PAIR_NEW_DEVICE` / `CLEAR_BONDS` | pairing buttons in the app |

Address format in `tr_bt_device_t`: `addr_type` + 6 bytes, least significant
byte first. For classic BT use a new `addr_type` value (e.g. `0x10` =
BR/EDR) so it cannot be confused with BLE types 0/1 if the dongle does both.

The monitor (command 22, input report 101) must also report **releases** of
keyboard keys: see `monitor_read_input_range` in
[firmware/src/remapper.cc](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/firmware/src/remapper.cc) (`TECHREMAP_EXT` part). Comes for free when the core is shared.

## 6. App changes needed for board 11

In [techremap/app.js](https://github.com/MrMennens-tech/hid-remapper-joystick/blob/claude/simplify-hid-ui-yNeiI/techremap/app.js):

- `BOARD_NAMES[11] = 'Raspberry Pi Pico 2 W (Bluetooth)'`.
- `isBtBoard()` is `board >= 8`, so 11 is already treated as a Bluetooth board.
- `pinLabel(n)`: `GP${n}` for board 11.
- `device.js` `loadExt()` asks `TR_GET_ANALOG` for `board >= 8`: fine for 11.
- `FIRMWARE` list: add `firmware/techremap_bt_pico2w.uf2` with flashing
  instructions (hold BOOTSEL while plugging in, drive `RP2350` appears).
- Optional: show "classic" vs "BLE" per device in the Bluetooth tab.
- Bump the cache-busting `?v=N` in `app.js` and `index.html` when files change.
- Test UI changes in the demo: open `techremap/index.html#bt`, click
  "Probeer zonder bordje".

The live site (remap.mennens.tech) is hosted by the owner; pushing to the
repo does not deploy it. Deliver a zip of `techremap/` (without `*.test.js`).

## 7. Build and test checklist

- [ ] `firmware-pico2w` builds with pico-sdk 2.x, `PICO_BOARD=pico2_w`; UF2 produced.
- [ ] USB: enumerates as "MT Bluetooth Hub" by Mennens.Tech; jfedor2's tool at
      https://www.remapper.org/config/ connects; TechRemap app connects and shows board 11.
- [ ] Pair from the app; device appears in the Bluetooth tab with its name.
- [ ] Reconnect after power cycle without re-pairing.
- [ ] abxylute M4 in all 3 modes: buttons and sticks visible in the Testen tab.
- [ ] Forget one / forget all works; rename works and survives reboot.
- [ ] GPIO switches, analog pins and the WS2812 strip work.
- [ ] CI job added; `techremap/firmware/` gets the UF2.
- [ ] README/TECHREMAP.md section written, incl. the BTstack licence finding.

## 8. Useful references

- HID Remapper upstream: https://github.com/jfedor2/hid-remapper
- pico-sdk: https://github.com/raspberrypi/pico-sdk (BTstack under `lib/btstack`)
- pico-examples Bluetooth: https://github.com/raspberrypi/pico-examples/tree/master/pico_w/bt
- BTstack: https://github.com/bluekitchen/btstack (`example/hid_host_demo.c`, `src/classic/hid_host.h`)
- BTstack manual: https://bluekitchen-gmbh.com/btstack/
