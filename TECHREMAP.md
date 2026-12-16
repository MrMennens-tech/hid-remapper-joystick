# TechRemap firmware extensions

TechRemap by Mennens.Tech is built on [HID Remapper](https://github.com/jfedor2/hid-remapper)
by Jacek Fedoryński (jfedor2), who wrote the firmware this all runs on. It is
released under the MIT license (see `LICENSE`); keep that notice and credit
with any board or copy you hand out.

This fork adds a few things on top of HID Remapper. The upstream configuration
format (version 18) and its commands are unchanged, so the upstream config tool
still works with this firmware; it just does not know about the extras below.

## Boards

| Board | `PICO_BOARD` | Host USB | Onboard LED | GPIO |
|---|---|---|---|---|
| Waveshare RP2040-Zero | `waveshare_rp2040_zero` | D+ GP0, D- GP1 (soldered on) | GP16 | GP2-15, GP17-25, GP26-29 |
| Waveshare RP2350-USB-A | `waveshare_rp2350_usb_a` | USB-A port (GP12/13) | GP16 | GP0-10, GP26-29 |

Set `REMAPPER_DEBUG_UART=1` in the environment when running `cmake` to get
debug logs on a UART; on the RP2350-USB-A that takes GP0/GP1 away from GPIO.

## Go to layer

Target usage `0xFFFC000N` (N = 0..3) means "go to layer N". Pressing the source
makes N the layer that is active when no other layer is held or toggled on, and
it stays that way after release. The tap and hold flags work as usual. The
mapping's own layer mask decides on which layers the button does this, so one
button can mean "go to layer 2" on layer 1 and "go to layer 1" on layer 2.
After power-up the device is always on layer 1 (index 0).

The existing layer usages (`0xFFF1000N`, active while held, or toggled with
"sticky") are unchanged.

## LED and pin names

Stored in their own flash sector, read and written with these config commands
(same 32-byte feature report as upstream; `PERSIST_CONFIG` saves them too):

| Command | No. | Payload |
|---|---|---|
| `TR_GET_INFO` | 64 | reply: `tr_info_t` (board, pins, limits) |
| `TR_SET_LED` | 65 | `tr_led_t` |
| `TR_GET_LED` | 66 | reply: `tr_led_t` |
| `TR_SET_PIN_NAME` | 67 | `tr_pin_name_t` |
| `TR_GET_PIN_NAME` | 68 | `uint32 pin`; reply: `tr_pin_name_t` |

The structs are in `firmware/src/techremap_ext.h`.

- Layer colours are full-scale `0x00RRGGBB`; `brightness` (0-255, default 64)
  scales them for both the onboard LED and the strip.
- An external WS2812 strip or ring (up to 64 LEDs) shows the active layer's
  colour on every LED. Colour, brightness, count and colour order apply
  immediately; a new strip pin applies after a restart, and that pin is then no
  longer available as GPIO.
- Each GPIO pin can carry a 16-byte UTF-8 name (for example "Input Jack 1").
  The firmware only stores it.

## Bluetooth version (nRF52840, BLE)

`firmware-bluetooth/` builds with the same extensions switched on
(`TECHREMAP_EXT`), implemented in `firmware-bluetooth/src/techremap_ble.cc`.
Boards:

| Board | `west build -b` | ID | GPIO numbers (as printed) | Notes |
|---|---|---|---|---|
| Seeed XIAO nRF52840 | `seeed_xiao_nrf52840` | 8 | D1-D5, D8-D10 | D0 = pairing button, D6/D7 = serial console; I2C and SPI are disabled so D4/D5/D8-D10 are free |
| makerdiary nRF52840 MDK USB Dongle | `techremap_mdk_dongle` | 9 | P0.2-P0.10, P0.19-P0.21 | UF2 bootloader 0.7.1 without SoftDevice: app at 0x1000; the button is RESET, so pair from the app; no serial console |

## Bluetooth dual-mode version (Pico W / Pico 2 W)

`firmware-pico2w/` is a **classic (BR/EDR) + BLE HOGP** HID host for the
**Raspberry Pi Pico 2 W** and **Pico W** (CYW43439 via BTstack). One dongle
can pair both kinds of controllers. Upstream HID Remapper ships Classic-only
on Pico; TechRemap adds BLE on the same radio.

| Board | `PICO_BOARD` | ID | GPIO | Notes |
|---|---|---|---|---|
| Raspberry Pi Pico 2 W | `pico2_w` | 11 | `GP`n | Pairing button **GP15** (active low); UART GP0/GP1; analog GP26–28; CYW43 status LED; optional WS2812 strip; flash drive `RP2350` |
| Raspberry Pi Pico W | `pico_w` | 12 | `GP`n | Same dual-mode firmware path (RP2040). Flash drive `RPI-RP2` |

Build (pick one board):

```bash
cd firmware-pico2w && mkdir build && cd build
cmake -DPICO_BOARD=pico_w ..    # or pico2_w
make                            # produces techremap_picow.uf2 or techremap_pico2w.uf2
```

USB product name is **MT Bluetooth Hub** (manufacturer Mennens.Tech). Classic
devices use `addr_type` `0x10` in `TR_BT_GET_DEVICE`; BLE uses `0`/`1`
(public/random). Analog usages use pin number N (`0xFFF8000N`), same
convention as the nRF Bluetooth boards.

**Device numbers:** every device gets a fixed number (the hub port the remapper
sees, 1-15) on its first connection: the lowest free one. It is stored with
the device's name in the TechRemap flash sector and used on every later
connection, whatever order the devices connect in, so mappings for "device 2"
stay with that device. Forgetting the device frees its number. The number is
reported in `tr_bt_device_t.flags` bits 4-7 (`TECHREMAP_BT_PORT_SHIFT`); the
app shows it in the Bluetooth tab and as "Left stick · 2" in assignments.

**Pairing:** app button / GP15 starts classic inquiry **and** BLE scan (~60 s).
Bonded classic devices reconnect as the host (dongle stays connectable). BLE
LE scan runs only during an explicit “pair new device” window (app button /
GP15); there is no background LE scan (keeps HID latency usable on CYW43439).

**Hardware status:** classic name + bond-after-reboot validated on Pico W.
BLE HOGP pairing/reconnect still needs on-device validation.

BTstack licence: see [docs/BTSTACK-LICENSE.md](docs/BTSTACK-LICENSE.md).

| Command | No. | Payload |
|---|---|---|
| `TR_BT_GET_DEVICE` | 69 | `uint32 index`; reply: `tr_bt_device_t` |
| `TR_BT_FORGET` | 70 | `tr_bt_forget_t` (address type + address) |
| `TR_BT_SET_NAME` | 71 | `tr_bt_set_name_t` (address + a name of your own; empty undoes it) |
| `TR_SET_ANALOG` | 72 | `tr_analog_t` (only `analog_mask` is used: pins read as analog) |
| `TR_GET_ANALOG` | 73 | reply: `tr_analog_t` (`analog_mask`, `capable_mask`) |

- The list holds every paired device plus any device that is connected but
  not paired yet, with flags for connected / paired / inputs coming in.
  Asking for index 0 takes a fresh snapshot; `count` says how many follow.
- After a device's HID service is ready, the firmware reads its GAP Device
  Name (retrying a few times; while pairing it also takes the name from the
  advertisement) and remembers it per address in the settings store (`trname/...`), so
  the name also shows while the device is off. A name typed in the app is
  kept instead of the device's own. Forgetting a device (or
  clearing all bonds) removes its name.
- Pairing a new device and forgetting all of them use upstream's
  `PAIR_NEW_DEVICE` (12) and `CLEAR_BONDS` (13).
- LED: on the XIAO the onboard RGB LED is driven by PWM (`pwmleds` in the
  board's dts, aliases `techremap-led-red/green/blue`) and shows the active
  layer's colour, scaled by `brightness`. Steady = a device is connected; one
  short flash a second = nothing connected yet; fast white blinking = looking
  for a new device to pair. The upstream red activity / blue status LEDs are
  off on boards with these aliases. No LED strip yet.
- `TR_SET_LED` applies at once; the LED settings and pin names are stored in
  the settings store (`trext/led`, `trext/pins`) when the config is saved.
- GPIO: the pin number in the config (usage `0xFFF4000N`) is the number
  printed on the board; `techremap_ble.cc` maps it to the real port/pin.
  Inputs have a pull-up and are active low (switch between pin and GND),
  debounced with the config's debounce time; outputs follow
  `gpio_output_mode` like on the RP2040.
- Analog inputs (joystick, potentiometer): pins with an AIN can be switched
  from switch to analog with `TR_SET_ANALOG` (applies at once, stored as
  `trext/analog` when the config is saved). XIAO: D1-D5; MDK dongle:
  P0.2-P0.5. The SAADC reads them at 12 bits, gain 1/4 against VDD/4, so the
  range is 0 (GND) to 4095 (3V3) whatever the supply; lightly smoothed. Each
  one reports usage `0xFFF8000N`, N = the printed pin number (on the RP2040
  boards N is the ADC channel instead), with the same raw value as on the
  RP2040, so the app's ADC expressions work unchanged. In the app the analog
  pins pair up in order as joystick X / Y.
- The Bluetooth firmware reports itself as "MT Bluetooth Hub" (USB product
  and Bluetooth name); the word Bluetooth lets jfedor2's own config tool
  recognise it as the Bluetooth variant.
