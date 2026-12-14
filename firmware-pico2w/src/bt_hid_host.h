#ifndef _BT_HID_HOST_H_
#define _BT_HID_HOST_H_

// Classic HID host (BTstack). Kept out of main.cc so TinyUSB's hid.h and
// BTstack's hid_report_type_t never share a translation unit.

#include <stdbool.h>
#include <stdint.h>

#include "techremap_bt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BT_HID_MAX_SLOTS 4

void bt_hid_host_init(void);  // after cyw43_arch_init(); powers HCI on

// Drain queues filled from BTstack callbacks; call from the main loop.
// Sets *got_report if any HID input was handed to the remapper.
void bt_hid_host_poll(bool* got_report);

void bt_hid_host_pair_new_device(void);
void bt_hid_host_clear_bonds(void);

bool bt_hid_host_pairing(void);
bool bt_hid_host_hid_ready_for_addr(const bd_addr_t addr);
void bt_hid_host_disconnect_addr(const bd_addr_t addr);
void bt_hid_host_foreach_connected(techremap_bt_conn_cb_t cb, void* ctx);
void bt_hid_host_rescan(void);

#ifdef __cplusplus
}
#endif

#endif
