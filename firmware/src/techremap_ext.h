#ifndef _TECHREMAP_EXT_H_
#define _TECHREMAP_EXT_H_

// TechRemap extensions on top of HID Remapper.
//
// Everything here lives next to the upstream configuration instead of inside
// it: the settings are stored in their own flash sector and are read and
// written with their own config commands (numbered from 64). The upstream
// config format and commands are untouched, so the upstream config tool keeps
// working with this firmware.

#include <stdint.h>

#include "types.h"

#define TECHREMAP_EXT_VERSION 1
#define TECHREMAP_NPINS 30
#define TECHREMAP_PIN_NAME_LEN 16
#define TECHREMAP_MAX_STRIP_LEDS 64
#define TECHREMAP_NO_PIN 0xFF

#define TECHREMAP_BOARD_UNKNOWN 0
#define TECHREMAP_BOARD_RP2040_ZERO 1
#define TECHREMAP_BOARD_RP2350_USB_A 2
// 3-7 are the HID Remapper boards (see src/boards); 8 and up are Bluetooth boards
#define TECHREMAP_BOARD_XIAO_NRF52840 8
#define TECHREMAP_BOARD_MDK_DONGLE 9
#define TECHREMAP_BOARD_PRO_MICRO_NRF52840 10
#define TECHREMAP_BOARD_PICO2W 11
#define TECHREMAP_BOARD_PICOW 12

// Reply to TR_GET_INFO: what this board can do.
struct __attribute__((packed)) tr_info_t {
    uint8_t ext_version;
    uint8_t board;
    uint8_t nlayers;
    uint8_t onboard_led_pin;      // TECHREMAP_NO_PIN if the board has no WS2812
    uint32_t board_pins_mask;     // every pin the board offers as GPIO
    uint32_t usable_pins_mask;    // the same minus the pin the LED strip took at boot
    uint8_t max_strip_leds;       // 0 if this build cannot drive a strip
    uint8_t pin_name_len;
    uint8_t active_strip_pin;     // pin the strip is driven on since boot, or TECHREMAP_NO_PIN
};

// TR_SET_LED / TR_GET_LED. Colours are full-scale 0x00RRGGBB; brightness scales them.
struct __attribute__((packed)) tr_led_t {
    uint8_t brightness;
    uint8_t strip_pin;            // takes effect after a restart
    uint8_t strip_count;
    uint8_t strip_order;          // 0 = GRB (most strips and rings), 1 = RGB
    uint32_t layer_colors[4];
};

// TR_SET_PIN_NAME and the reply to TR_GET_PIN_NAME.
struct __attribute__((packed)) tr_pin_name_t {
    uint8_t pin;
    char name[TECHREMAP_PIN_NAME_LEN];  // UTF-8, zero padded, not necessarily terminated
};

// Bluetooth build: TR_BT_GET_DEVICE takes a uint32 index and replies with this.
// The list holds the paired devices, plus any device that is connected but not
// paired (yet). Ask for index 0 first; count says how many there are.
#define TECHREMAP_BT_NAME_LEN 18
#define TECHREMAP_BT_CONNECTED 0x01  // a Bluetooth connection is up
#define TECHREMAP_BT_PAIRED 0x02     // remembered; reconnects by itself
#define TECHREMAP_BT_READY 0x04      // its inputs are coming in
#define TECHREMAP_BT_PORT_SHIFT 4    // flags bits 4-7: the device's fixed number (hub port), 0 = none yet
struct __attribute__((packed)) tr_bt_device_t {
    uint8_t index;
    uint8_t count;
    uint8_t flags;
    uint8_t addr_type;
    uint8_t addr[6];                     // least significant byte first, as Zephyr keeps it
    char name[TECHREMAP_BT_NAME_LEN];    // UTF-8, zero padded; empty until it was read once
};

// Bluetooth build: TR_BT_FORGET unpairs (and disconnects) one device.
struct __attribute__((packed)) tr_bt_forget_t {
    uint8_t addr_type;
    uint8_t addr[6];
};

// Bluetooth build: TR_BT_SET_NAME gives a device a name of your own (shown in
// the list instead of the name the device reports). An empty name undoes that.
struct __attribute__((packed)) tr_bt_set_name_t {
    uint8_t addr_type;
    uint8_t addr[6];
    char name[TECHREMAP_BT_NAME_LEN];
};

// Bluetooth build: TR_SET_ANALOG chooses which pins are read as analog inputs
// (a joystick or potentiometer) instead of as switches; TR_GET_ANALOG replies
// with the current choice and the pins that can do it. Bits are pin numbers,
// as in board_pins_mask. An analog pin reports usage 0xFFF8xxxx (xxxx = pin
// number) with a raw 12-bit value, 0 at GND and 4095 at 3.3 V.
struct __attribute__((packed)) tr_analog_t {
    uint32_t analog_mask;         // TR_SET_ANALOG only looks at this field
    uint32_t capable_mask;
};

// Read the stored settings. Must run before the GPIO pins are set up,
// because the LED strip takes its pin away from the GPIO pool.
void techremap_ext_load(const uint8_t* flash_sector, uint32_t board_pins_mask);

// Pins that must not be used as GPIO (the LED strip pin, if any).
uint32_t techremap_ext_reserved_pins();

// Pin the LED strip is driven on, or TECHREMAP_NO_PIN.
uint8_t techremap_ext_strip_pin();

// Write the settings to flash if they differ from what is stored.
void techremap_ext_persist();

// Config command hooks. Both return true if the command was one of ours.
bool techremap_ext_handle_set(const set_feature_t* request);
bool techremap_ext_handle_get(ConfigCommand command, uint8_t* reply);

// Provided by the platform (main.cc).
void techremap_ext_write_flash(const uint8_t* sector);
const uint8_t* techremap_ext_flash();

#endif
