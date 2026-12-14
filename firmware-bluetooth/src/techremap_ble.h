#ifndef _TECHREMAP_BLE_H_
#define _TECHREMAP_BLE_H_

// TechRemap extensions for the Bluetooth (nRF52840) firmware.
//
// The config commands are the same as on the RP2040 build (see
// ../firmware/src/techremap_ext.h); on top of those this build answers
// TR_BT_GET_DEVICE and TR_BT_FORGET so the app can list the paired devices.

#include <zephyr/bluetooth/conn.h>

// Called from main.cc.
void techremap_ble_init();                            // after settings_subsys_init(), before settings_load()
void techremap_ble_connected(struct bt_conn* conn);   // HID service ready: fetch the device's name
void techremap_ble_bonds_cleared();
void techremap_ble_advertised(const bt_addr_le_t* addr, const struct net_buf_simple* ad);  // while pairing
void techremap_ble_start();                           // after settings_load(): starts the LED
void techremap_ble_persist();                         // when the config is saved
bool techremap_ble_rgb_led();
// GPIO switches and outputs (where the board offers pins)
void techremap_ble_gpio_masks(uint32_t in_mask, uint32_t out_mask);
void techremap_ble_gpio_read();                       // every tick, before process_mapping()
void techremap_ble_gpio_write();                      // every tick, after process_mapping()                         // true: the LED pins belong to us, not to main.cc

// Provided by main.cc.
bool techremap_ble_hid_ready(struct bt_conn* conn);
void techremap_ble_rescan();  // after a device was forgotten
bool techremap_ble_pairing();  // looking for new devices

#endif
