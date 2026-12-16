#ifndef _TECHREMAP_BT_H_
#define _TECHREMAP_BT_H_

// TechRemap extensions for the Pico W / Pico 2 W dual-mode Bluetooth HID host
// (classic BR/EDR + BLE HOGP). Config commands match the nRF BLE build
// (see firmware/src/techremap_ext.h).
//
// Intentionally does not include btstack.h — TinyUSB and BTstack both define
// hid_report_type_t and cannot share a translation unit.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Same layout as BTstack's bd_addr_t (MSB first on the wire / in the stack).
#ifndef BD_ADDR_LEN
#define BD_ADDR_LEN 6
typedef uint8_t bd_addr_t[BD_ADDR_LEN];
#endif

// Classic BR/EDR address type as reported to the app (tr_bt_device_t.addr_type).
// BLE uses 0 (public) / 1 (random), same as Zephyr / nRF build.
#define TECHREMAP_BT_ADDR_TYPE_BREDR 0x10

#define TECHREMAP_BT_MAX_NAMES 16
#define TECHREMAP_BT_MAX_PORT 15   // hub ports the remapper keeps apart
#define TECHREMAP_BT_PAIRING_BUTTON_GPIO 15

// Called from main.cc.
void techremap_bt_init(void);     // load TechRemap flash sector (LED, pins, names)
void techremap_bt_start(void);    // after cyw43/BT up: apply LED strip if configured
void techremap_bt_persist(void);  // when the remapper config is saved
bool techremap_bt_persist_pending(void);  // true after a name/LED/analog change
// Fixed device number (hub port 1-15) for this device, given on its first
// connection and kept; `fallback` if the table is full.
uint8_t techremap_bt_device_port(const bd_addr_t addr, uint8_t addr_type, uint8_t fallback);
void techremap_bt_bonds_cleared(void);
void techremap_bt_device_named(const bd_addr_t addr, uint8_t addr_type, const char* name, size_t len);

void techremap_bt_gpio_masks(uint32_t in_mask, uint32_t out_mask);
void techremap_bt_gpio_read(void);
void techremap_bt_gpio_write(void);

// Provided by bt_hid_host.cc (HID connection table).
bool techremap_bt_pairing(void);
void techremap_bt_rescan(void);
bool techremap_bt_hid_ready_for_addr(const bd_addr_t addr);
void techremap_bt_disconnect_addr(const bd_addr_t addr);

typedef void (*techremap_bt_conn_cb_t)(const bd_addr_t addr, uint8_t addr_type, bool hid_ready, void* ctx);
void techremap_bt_foreach_connected(techremap_bt_conn_cb_t cb, void* ctx);

#ifdef __cplusplus
}
#endif

#endif
