// Dual-mode Bluetooth HID host (BTstack): classic BR/EDR + BLE HOGP.
// Separate from main.cc / TinyUSB so the two HID report-type enums never collide.

#include <cinttypes>
#include <cstring>
#include <cstdio>

#include <pico/critical_section.h>
#include <pico/cyw43_arch.h>
#include <pico/time.h>

#include "btstack.h"
#include "ad_parser.h"
#include "ble/gatt_client.h"
#include "ble/sm.h"
#include "ble/att_server.h"
#include "ble/le_device_db.h"
#include "ble/gatt-service/hids_client.h"
#include "classic/hid_host.h"

#include "hog_host.h"

#include "bt_hid_host.h"
#include "crc.h"
#include "descriptor_parser.h"
#include "globals.h"
#include "remapper.h"
#include "techremap_bt.h"

#define MAX_HID_SLOTS BT_HID_MAX_SLOTS
#define HID_DESCRIPTOR_STORAGE_SIZE 2048
#define BLE_HID_DESCRIPTOR_STORAGE_SIZE 2048
#define REPORT_QUEUE_SIZE 32
#define DESC_QUEUE_SIZE 4
#define EVENT_QUEUE_SIZE 8
#define HID_REPORT_BYTES 128

#define INQUIRY_DURATION_UNITS 47  // ~60 s (units of 1.28 s)
#define COD_MAJOR_PERIPHERAL 0x05
#define PAIRING_TIMEOUT_US (60ULL * 1000000ULL)

// Classic sniff. The Access Controller otherwise streams a 78-byte report
// hundreds of times a second and the shared radio cannot keep up.
// Interval is in units of 0.625 ms and must be even. 8 = 5.0 ms (~200 Hz).
// attempt 1: one receive slot at each anchor. The controller may refuse.
#define CLASSIC_SNIFF_MIN 8
#define CLASSIC_SNIFF_MAX 8
#define CLASSIC_SNIFF_ATTEMPT 1
#define CLASSIC_SNIFF_TIMEOUT 1
#define CLASSIC_SNIFF_MAX_TRIES 3

// HID-friendly LE link. BTstack defaults are 10–30 ms with slave latency 4.
// 7.5 ms with a 10 ms connection-event hint is longer than the interval, so the
// CYW43439 drops packets and a lone BLE controller stutters. 10–15 ms fits one
// full HID report (Sony sends up to 78 bytes) once data length is extended.
// Units: scan 0.625 ms, interval 1.25 ms, supervision 10 ms, CE length 0.625 ms.
#define BLE_CONN_SCAN_INTERVAL 96   // 60 ms
#define BLE_CONN_SCAN_WINDOW 48     // 30 ms
#define BLE_CONN_INTERVAL_MIN 8     // 10 ms
#define BLE_CONN_INTERVAL_MAX 12    // 15 ms
#define BLE_CONN_LATENCY 0
#define BLE_CONN_SUPERVISION 400    // 4 s
#define BLE_CONN_CE_MIN 0
#define BLE_CONN_CE_MAX 8           // 5 ms, must stay shorter than the interval

static uint8_t hid_descriptor_storage[HID_DESCRIPTOR_STORAGE_SIZE];
static uint8_t ble_hid_descriptor_storage[BLE_HID_DESCRIPTOR_STORAGE_SIZE];
static btstack_packet_callback_registration_t hci_event_callback_registration;
static btstack_packet_callback_registration_t sm_event_callback_registration;

enum SlotKind : uint8_t {
    SLOT_NONE = 0,
    SLOT_CLASSIC = 1,
    SLOT_BLE = 2,
};

struct hid_slot_t {
    bool used;
    bool ready;
    SlotKind kind;
    uint8_t addr_type;  // BD_ADDR_TYPE_* or TECHREMAP classic marker only in app layer
    uint16_t hid_cid;   // classic
    uint16_t hids_cid;  // BLE HOGP client
    hci_con_handle_t con_handle;
    bd_addr_t addr;
    uint16_t vid;
    uint16_t pid;
    bool sony_full;     // classic Sony: asked the pad to send the full BT report
    bool sony_pending;  // descriptor has report 0x31; enable not sent yet
    // 0 undecided, 1 parse 0x31 as-is, 2 drop the BT sequence byte and keep id 0x31,
    // 3 drop the sequence byte and present the report as 0x01, 4 do not switch.
    uint8_t sony_mode;
    volatile bool sony_seen_31;  // a full 0x31 report has actually arrived
    // Classic sniff. The controller may refuse; sniff_slots is 0 until HCI says sniff.
    uint64_t sniff_at;
    uint16_t sniff_slots;  // accepted interval, units of 0.625 ms
    uint8_t sniff_tries;
    bool in_sniff;
};

static hid_slot_t hid_slots[MAX_HID_SLOTS];

static volatile bool pairing_active = false;
static volatile bool inquiry_active = false;
static volatile bool le_scan_active = false;
static volatile bool bt_working = false;
static uint16_t pending_connect_cid = 0;
static bool ble_connect_pending = false;
static bd_addr_t ble_pending_addr;
static bd_addr_type_t ble_pending_addr_type = BD_ADDR_TYPE_LE_PUBLIC;
static hci_con_handle_t ble_pending_handle = HCI_CON_HANDLE_INVALID;
static uint64_t pairing_until = 0;
// Bonded BLE does not come back from gap_connect() alone. Devices like the
// SoulLink Glass answer an active scan (the pair button) and ignore a directed
// create-connection. A standing scan steals the CYW43439 from classic HID, so
// the reconnect scan is a short burst and stays off once the link is up.
static bool reconnect_scan = false;
static uint64_t reconnect_scan_until = 0;
static uint64_t reconnect_next_at = 0;
// Reconnecting paired BLE devices.
// 1: while a paired BLE device is missing, a light passive scan keeps running
//    (20 ms every 200 ms, so 10 % of the radio), also while other BLE devices
//    are connected. Short reconnect ads (a directed ad lasts 1.3 s) are not
//    missed. Like the nRF52840 version, which reconnects the glasses reliably.
// 0: the earlier short bursts: 6 s of full active scanning, then 15 s off.
//    Full scanning made classic controllers (PlayStation Access) unstable.
#ifndef BLE_BACKGROUND_SCAN
#define BLE_BACKGROUND_SCAN 1
#endif
#define BG_SCAN_INTERVAL 320  // 200 ms
#define BG_SCAN_WINDOW 32     // 20 ms
#define RECONNECT_SCAN_US (6ULL * 1000000ULL)
#if BLE_BACKGROUND_SCAN
#define RECONNECT_PAUSE_US (1ULL * 1000000ULL)   // only a breather after a connect attempt
#else
#define RECONNECT_PAUSE_US (15ULL * 1000000ULL)
#endif

struct inquiry_id_t {
    bool used;
    bd_addr_t addr;
    uint16_t vid;
    uint16_t pid;
};
static inquiry_id_t inquiry_ids[8];

static uint64_t pairing_led_toggle_at = 0;
static bool pairing_led_state = false;

// Classic keeps the HID report-ID byte in `data` (after the 0xa1 header).
// BLE stores payload without BTstack's prefix; `report_id` is restored at poll.
#define REPORT_ID_INLINE 0xFF

struct report_item_t {
    uint8_t slot;
    uint8_t report_id;
    uint8_t len;
    uint8_t data[HID_REPORT_BYTES];
};

struct desc_item_t {
    uint8_t slot;
    uint16_t vid;
    uint16_t pid;
    uint16_t len;
    uint8_t data[1024];
};

enum class ConnEventKind : uint8_t {
    Disconnected = 2,
};

struct conn_event_t {
    ConnEventKind kind;
    uint8_t slot;
};

static critical_section_t queue_crit;
static bool queue_crit_ready = false;
static report_item_t report_q[REPORT_QUEUE_SIZE];
static volatile uint8_t report_q_head = 0;
static volatile uint8_t report_q_tail = 0;
static desc_item_t desc_q[DESC_QUEUE_SIZE];
static volatile uint8_t desc_q_head = 0;
static volatile uint8_t desc_q_tail = 0;
static conn_event_t event_q[EVENT_QUEUE_SIZE];
static volatile uint8_t event_q_head = 0;
static volatile uint8_t event_q_tail = 0;

// 0 = queue full, 1 = new slot, 2 = replaced the previous report of this slot+id.
static int report_q_push(const report_item_t* item) {
    critical_section_enter_blocking(&queue_crit);
    // Keep the latest report per slot and report id. A stick report must not
    // erase a button report, and a flood must not fill the queue.
    for (uint8_t i = report_q_tail; i != report_q_head; i = (uint8_t) ((i + 1) % REPORT_QUEUE_SIZE)) {
        if ((report_q[i].slot == item->slot) && (report_q[i].report_id == item->report_id)) {
            // Classic stores every report under one marker and keeps the HID report
            // id in the first byte. Two ids (buttons vs sticks) must not replace each other.
            if ((item->report_id == REPORT_ID_INLINE) &&
                ((report_q[i].len == 0) || (item->len == 0) || (report_q[i].data[0] != item->data[0]))) {
                continue;
            }
            report_q[i] = *item;
            critical_section_exit(&queue_crit);
            return 2;
        }
    }
    uint8_t next = (uint8_t) ((report_q_head + 1) % REPORT_QUEUE_SIZE);
    if (next == report_q_tail) {
        critical_section_exit(&queue_crit);
        return 0;
    }
    report_q[report_q_head] = *item;
    report_q_head = next;
    critical_section_exit(&queue_crit);
    return 1;
}

// Diagnostics. Incremented from the BT callback; read from the main loop.
// No printf on the packet path — a blocking UART write drops more packets.
static uint32_t stat_notifies = 0;
static uint32_t stat_coalesced = 0;
static uint32_t stat_dropped = 0;
static uint16_t stat_truncated = 0;
static uint16_t stat_not_ready = 0;
static uint16_t stat_interval = 0;
static uint16_t stat_latency = 0;
static uint8_t stat_last_len = 0;
static uint8_t stat_last_id = 0;
static uint8_t stat_disc_reason = 0;
static uint16_t stat_disc_count = 0;

static void note_report(int pushed, uint8_t report_id, uint8_t len) {
    __atomic_fetch_add(&stat_notifies, 1, __ATOMIC_RELAXED);
    if (pushed == 2) {
        __atomic_fetch_add(&stat_coalesced, 1, __ATOMIC_RELAXED);
    } else if (pushed == 0) {
        __atomic_fetch_add(&stat_dropped, 1, __ATOMIC_RELAXED);
    }
    stat_last_id = report_id;
    stat_last_len = len;
}

static bool report_q_pop(report_item_t* item) {
    critical_section_enter_blocking(&queue_crit);
    if (report_q_tail == report_q_head) {
        critical_section_exit(&queue_crit);
        return false;
    }
    *item = report_q[report_q_tail];
    report_q_tail = (uint8_t) ((report_q_tail + 1) % REPORT_QUEUE_SIZE);
    critical_section_exit(&queue_crit);
    return true;
}

static bool desc_q_push(const desc_item_t* item) {
    critical_section_enter_blocking(&queue_crit);
    uint8_t next = (uint8_t) ((desc_q_head + 1) % DESC_QUEUE_SIZE);
    if (next == desc_q_tail) {
        critical_section_exit(&queue_crit);
        return false;
    }
    desc_q[desc_q_head] = *item;
    desc_q_head = next;
    critical_section_exit(&queue_crit);
    return true;
}

static bool desc_q_pop(desc_item_t* item) {
    critical_section_enter_blocking(&queue_crit);
    if (desc_q_tail == desc_q_head) {
        critical_section_exit(&queue_crit);
        return false;
    }
    *item = desc_q[desc_q_tail];
    desc_q_tail = (uint8_t) ((desc_q_tail + 1) % DESC_QUEUE_SIZE);
    critical_section_exit(&queue_crit);
    return true;
}

static bool event_q_push(ConnEventKind kind, uint8_t slot) {
    critical_section_enter_blocking(&queue_crit);
    uint8_t next = (uint8_t) ((event_q_head + 1) % EVENT_QUEUE_SIZE);
    if (next == event_q_tail) {
        critical_section_exit(&queue_crit);
        return false;
    }
    event_q[event_q_head].kind = kind;
    event_q[event_q_head].slot = slot;
    event_q_head = next;
    critical_section_exit(&queue_crit);
    return true;
}

static bool event_q_pop(conn_event_t* item) {
    critical_section_enter_blocking(&queue_crit);
    if (event_q_tail == event_q_head) {
        critical_section_exit(&queue_crit);
        return false;
    }
    *item = event_q[event_q_tail];
    event_q_tail = (uint8_t) ((event_q_tail + 1) % EVENT_QUEUE_SIZE);
    critical_section_exit(&queue_crit);
    return true;
}

static int slot_find_cid(uint16_t hid_cid) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].kind == SLOT_CLASSIC) && (hid_slots[i].hid_cid == hid_cid)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_hids_cid(uint16_t hids_cid) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].kind == SLOT_BLE) && (hid_slots[i].hids_cid == hids_cid)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_con_handle(hci_con_handle_t handle) {
    if (handle == HCI_CON_HANDLE_INVALID) {
        return -1;
    }
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].con_handle == handle)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_addr(const bd_addr_t addr, uint8_t addr_type) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].addr_type == addr_type) &&
            (memcmp(hid_slots[i].addr, addr, 6) == 0)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_addr_any(const bd_addr_t addr) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (memcmp(hid_slots[i].addr, addr, 6) == 0)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_le_addr(const bd_addr_t addr) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].kind == SLOT_BLE) &&
            (memcmp(hid_slots[i].addr, addr, 6) == 0)) {
            return i;
        }
    }
    return -1;
}

static int slot_alloc(SlotKind kind, const bd_addr_t addr, uint8_t addr_type) {
    int existing = slot_find_addr(addr, addr_type);
    if (existing >= 0) {
        hid_slots[existing].kind = kind;
        hid_slots[existing].ready = false;
        return existing;
    }
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used) {
            memset(&hid_slots[i], 0, sizeof(hid_slots[i]));
            hid_slots[i].used = true;
            hid_slots[i].kind = kind;
            hid_slots[i].addr_type = addr_type;
            memcpy(hid_slots[i].addr, addr, 6);
            hid_slots[i].vid = 1;
            hid_slots[i].pid = 1;
            hid_slots[i].con_handle = HCI_CON_HANDLE_INVALID;
            return i;
        }
    }
    return -1;
}

static void slot_free(int slot) {
    if ((slot < 0) || (slot >= MAX_HID_SLOTS)) {
        return;
    }
    memset(&hid_slots[slot], 0, sizeof(hid_slots[slot]));
}

static void inquiry_id_remember(const bd_addr_t addr, uint16_t vid, uint16_t pid) {
    for (auto& e : inquiry_ids) {
        if (e.used && (memcmp(e.addr, addr, 6) == 0)) {
            e.vid = vid;
            e.pid = pid;
            return;
        }
    }
    for (auto& e : inquiry_ids) {
        if (!e.used) {
            e.used = true;
            memcpy(e.addr, addr, 6);
            e.vid = vid;
            e.pid = pid;
            return;
        }
    }
}

static void inquiry_id_lookup(const bd_addr_t addr, uint16_t* vid, uint16_t* pid) {
    *vid = 1;
    *pid = 1;
    for (auto& e : inquiry_ids) {
        if (e.used && (memcmp(e.addr, addr, 6) == 0)) {
            *vid = e.vid;
            *pid = e.pid;
            return;
        }
    }
}

static uint8_t app_addr_type_for_slot(const hid_slot_t* s) {
    if (s->kind == SLOT_CLASSIC) {
        return TECHREMAP_BT_ADDR_TYPE_BREDR;
    }
    return s->addr_type;  // 0 public / 1 random — matches Zephyr BLE
}

static bool adv_contains_hid(const uint8_t* packet) {
    const uint8_t* ad = gap_event_advertising_report_get_data(packet);
    uint8_t ad_len = gap_event_advertising_report_get_data_length(packet);
    return ad_data_contains_uuid16(ad_len, ad, ORG_BLUETOOTH_SERVICE_HUMAN_INTERFACE_DEVICE);
}

static void adv_maybe_name(const uint8_t* packet, const bd_addr_t addr, uint8_t addr_type) {
    const uint8_t* ad = gap_event_advertising_report_get_data(packet);
    uint16_t ad_len = gap_event_advertising_report_get_data_length(packet);
    ad_context_t context;
    for (ad_iterator_init(&context, ad_len, (uint8_t*) ad); ad_iterator_has_more(&context); ad_iterator_next(&context)) {
        uint8_t type = ad_iterator_get_data_type(&context);
        uint8_t size = ad_iterator_get_data_len(&context);
        const uint8_t* data = ad_iterator_get_data(&context);
        if ((type == BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME) ||
            (type == BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME)) {
            techremap_bt_device_named(addr, addr_type, (const char*) data, size);
            break;
        }
    }
}

// le_device_db_count() is the number of bonds, not the highest index. Entries
// stay at the index they were stored at, so a deleted slot 0 hides a bond at
// slot 1 if you only walk 0..count-1. That walk also reported the empty slot
// as 00:00:00:00:00:00.
static bool le_addr_bytes_zero(const bd_addr_t addr) {
    return ((addr[0] | addr[1] | addr[2] | addr[3] | addr[4] | addr[5]) == 0);
}

static bool le_db_get(int index, int* addr_type, bd_addr_t addr) {
    int at = BD_ADDR_TYPE_UNKNOWN;
    sm_key_t irk;
    le_device_db_info(index, &at, addr, irk);
    if (addr_type != NULL) {
        *addr_type = at;
    }
    if (at == BD_ADDR_TYPE_UNKNOWN) {
        return false;
    }
    return !le_addr_bytes_zero(addr);
}

void bt_hid_host_drop_invalid_bonds(void) {
    int n = le_device_db_max_count();
    for (int i = n - 1; i >= 0; i--) {
        int at = BD_ADDR_TYPE_UNKNOWN;
        bd_addr_t addr;
        sm_key_t irk;
        le_device_db_info(i, &at, addr, irk);
        if ((at == BD_ADDR_TYPE_UNKNOWN) || le_addr_bytes_zero(addr)) {
            // Empty slots return immediately. A stored 00:00:00:00:00:00 is
            // removed, so the next list refresh cannot put that row back.
            le_device_db_remove(i);
        }
    }
}

// Identity types are 2/3 (public/random with the 0x02 bit). The bond DB stores
// 0/1. A resolved advertising report uses 2/3 for the same address bytes.
static bool le_addr_is_bonded(bd_addr_type_t addr_type, const bd_addr_t addr) {
    (void) addr_type;
    int count = le_device_db_max_count();
    for (int i = 0; i < count; i++) {
        int at = 0;
        bd_addr_t a;
        if (!le_db_get(i, &at, a)) {
            continue;
        }
        if (memcmp(a, addr, 6) == 0) {
            return true;
        }
    }
    return false;
}

static bool key_bytes_zero(const uint8_t* key, int n) {
    uint8_t z = 0;
    for (int i = 0; i < n; i++) {
        z |= key[i];
    }
    return z == 0;
}

// The stack only writes a bond when the glasses also set the bonding flag.
// SoulLink then exists in the list only while the link is up, and the
// reconnect scan never starts because it sees no bond. Remember the address
// ourselves once pairing has succeeded. Never call this for an address that
// is already stored: le_device_db_add would wipe its keys.
static void le_remember_peer(hci_con_handle_t handle) {
    hci_connection_t* conn = hci_connection_for_handle(handle);
    if ((conn == NULL) || !hci_is_le_connection_type(conn->address_type)) {
        return;
    }
    if (le_addr_bytes_zero(conn->address)) {
        return;
    }
    if (le_addr_is_bonded(conn->address_type, conn->address)) {
        return;
    }
    bd_addr_type_t at = (bd_addr_type_t) (conn->address_type & 1);
    sm_key_t irk;
    memset(irk, 0, sizeof(irk));
    int idx = le_device_db_add((int) at, conn->address, irk);
    if ((idx >= 0) && (conn->link_key_type != INVALID_LINK_KEY) &&
        !key_bytes_zero(conn->link_key, (int) sizeof(conn->link_key))) {
        uint8_t zero_rand[8] = {};
        sm_key_t ltk;
        memcpy(ltk, conn->link_key, 16);
        int key_size = conn->encryption_key_size ? conn->encryption_key_size : 16;
        le_device_db_encryption_set(idx, 0, zero_rand, ltk, key_size, 0, 0, 1);
    }
    printf("BT: BLE bond saved %s type=%u idx=%d\n", bd_addr_to_str(conn->address), (unsigned) at, idx);
}

static void ble_apply_low_latency(hci_con_handle_t handle) {
    if (handle == HCI_CON_HANDLE_INVALID) {
        return;
    }
    // Central can push HCI LE Connection Update directly.
    gap_update_connection_parameters(handle, BLE_CONN_INTERVAL_MIN, BLE_CONN_INTERVAL_MAX,
                                     BLE_CONN_LATENCY, BLE_CONN_SUPERVISION);
}

static void le_scan_stop() {
    if (le_scan_active) {
        gap_stop_scan();
        le_scan_active = false;
    }
}

// Active scan, 30 ms window / 30 ms interval. Callers must stop it: pairing
// has its own timeout, reconnect uses a short burst. A scan that stays on
// steals the CYW43439 from classic HID.
static void le_scan_start_with(uint8_t active, uint16_t interval, uint16_t window) {
    le_scan_stop();
    gap_set_scan_parameters(active, interval, window);
    gap_start_scan();
    le_scan_active = true;
}

static void le_scan_start(void) {
    le_scan_start_with(1 /* active */, 48, 48);
}

static void pairing_stop() {
    if (inquiry_active) {
        gap_inquiry_stop();
        inquiry_active = false;
    }
    le_scan_stop();
    pairing_active = false;
    pairing_until = 0;
    reconnect_scan = false;
    uint64_t pause_until = time_us_64() + RECONNECT_PAUSE_US;
    if (reconnect_next_at < pause_until) {
        reconnect_next_at = pause_until;
    }
    gap_discoverable_control(0);
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
}

static void handle_hids_client_event(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size);

static void ble_connect_to(const bd_addr_t addr, bd_addr_type_t addr_type) {
    if (ble_connect_pending) {
        return;
    }
    if (slot_find_le_addr(addr) >= 0) {
        return;
    }
    int free_slots = 0;
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used) {
            free_slots++;
        }
    }
    if (free_slots == 0) {
        return;
    }
    memcpy(ble_pending_addr, addr, 6);
    ble_pending_addr_type = addr_type;
    ble_connect_pending = true;
    ble_pending_handle = HCI_CON_HANDLE_INVALID;
    le_scan_stop();
    uint8_t st = gap_connect(addr, addr_type);
    printf("BT: BLE connect %s type=%u status=0x%02x\n", bd_addr_to_str(addr), addr_type, st);
    if (st != ERROR_CODE_SUCCESS) {
        ble_connect_pending = false;
        ble_pending_handle = HCI_CON_HANDLE_INVALID;
    }
}

static bool desc_has_report_id(const uint8_t* desc, uint16_t len, uint8_t id) {
    for (uint16_t i = 0; (i + 1) < len; i++) {
        if ((desc[i] == 0x85) && (desc[i + 1] == id)) {
            return true;
        }
    }
    return false;
}

// DualSense and the Access Controller send a 10-byte report 0x01 on classic
// Bluetooth until the host sends output report 0x31 with a valid CRC. The
// sticks live in report 0x31 (78 bytes). The short report is not that data,
// and it arrives hundreds of times a second.
static uint8_t sony_bt_output[77];
static uint8_t sony_out_seq = 0;

static bool sony_enable_full_report(uint16_t hid_cid) {
    memset(sony_bt_output, 0, sizeof(sony_bt_output));
    sony_bt_output[0] = (uint8_t) (sony_out_seq << 4);
    if (++sony_out_seq == 16) {
        sony_out_seq = 0;
    }
    sony_bt_output[1] = 0x10;
    uint8_t crc_src[1 + 1 + 73];
    crc_src[0] = 0xA2;
    crc_src[1] = 0x31;
    memcpy(crc_src + 2, sony_bt_output, 73);
    uint32_t crc = crc32(crc_src, (int) sizeof(crc_src));
    memcpy(sony_bt_output + 73, &crc, 4);
    uint8_t st = hid_host_send_report(hid_cid, 0x31, sony_bt_output, (uint8_t) sizeof(sony_bt_output));
    printf("BT: Sony full-report enable status=0x%02x\n", st);
    return st == ERROR_CODE_SUCCESS;
}

static bool ble_link_up(void) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (hid_slots[i].kind == SLOT_BLE)) {
            return true;
        }
    }
    return false;
}

static bool addr_is_rpa(bd_addr_type_t addr_type, const bd_addr_t addr) {
    // bd_addr_t[0] is the first printed octet. Resolvable private addresses
    // have the top two bits 01.
    if ((addr_type & 1) == 0) {
        return false;
    }
    return (addr[0] & 0xC0) == 0x40;
}

static bd_addr_t rpa_lookup_addr;
// Private addresses that turned out not to be ours (phones nearby keep sending
// them): not looked up again, so the light background scan stays light.
#define RPA_NOT_OURS_N 8
static bd_addr_t rpa_not_ours[RPA_NOT_OURS_N];
static uint8_t rpa_not_ours_next = 0;
static bool rpa_known_not_ours(const bd_addr_t a) {
    for (auto const& x : rpa_not_ours) {
        if (memcmp(x, a, 6) == 0) {
            return true;
        }
    }
    return false;
}
static bool rpa_lookup_busy = false;

static bool ble_bond_missing(void) {
    int nle = le_device_db_max_count();
    for (int i = 0; i < nle; i++) {
        int at = 0;
        bd_addr_t addr;
        if (!le_db_get(i, &at, addr)) {
            continue;
        }
        if (slot_find_le_addr(addr) < 0) {
            return true;
        }
    }
    return false;
}

static void ble_reconnect_poll(uint64_t now) {
    if (!bt_working || pairing_active) {
        return;
    }
#if BLE_BACKGROUND_SCAN
    static uint64_t next_check = 0;
    if (now < next_check) {
        return;
    }
    next_check = now + 250000;  // looking through the bonds 4x a second is plenty
    if (reconnect_scan) {
        if (!ble_bond_missing()) {
            printf("BT: BLE background scan off (all paired devices connected)\n");
            le_scan_stop();
            reconnect_scan = false;
            rpa_lookup_busy = false;
        }
        return;
    }
    if (ble_connect_pending || (now < reconnect_next_at) || !ble_bond_missing()) {
        return;
    }
    printf("BT: BLE background scan on\n");
    // Set the flag first: gap_start_scan can deliver an ad before it returns.
    reconnect_scan = true;
    le_scan_start_with(0 /* passive */, BG_SCAN_INTERVAL, BG_SCAN_WINDOW);
    return;
#endif
    // A BLE link is up: leave the radio to HID. The scan starts again after
    // that link drops, if a bonded device is still missing.
    if (ble_link_up()) {
        if (reconnect_scan) {
            le_scan_stop();
            reconnect_scan = false;
        }
        return;
    }
    if (reconnect_scan) {
        if (now >= reconnect_scan_until) {
            printf("BT: BLE reconnect scan done\n");
            le_scan_stop();
            reconnect_scan = false;
            rpa_lookup_busy = false;
            reconnect_next_at = now + RECONNECT_PAUSE_US;
        }
        return;
    }
    if (ble_connect_pending || (now < reconnect_next_at)) {
        return;
    }
    if (!ble_bond_missing()) {
        return;
    }
    printf("BT: BLE reconnect scan\n");
    // Set the flag first: gap_start_scan can deliver an ad before it returns.
    reconnect_scan = true;
    reconnect_scan_until = now + RECONNECT_SCAN_US;
    le_scan_start();
}

static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    (void) channel;
    (void) size;

    if (packet_type != HCI_EVENT_PACKET) {
        return;
    }

    uint8_t event = hci_event_packet_get_type(packet);
    bd_addr_t event_addr;
    uint8_t status;

    switch (event) {
        case BTSTACK_EVENT_STATE:
            if (btstack_event_state_get_state(packet) == HCI_STATE_WORKING) {
                bt_working = true;
                bt_hid_host_drop_invalid_bonds();
                uint8_t nkeys = 0;
                btstack_link_key_iterator_t it;
                if (gap_link_key_iterator_init(&it)) {
                    bd_addr_t a;
                    link_key_t k;
                    link_key_type_t t;
                    while (gap_link_key_iterator_get_next(&it, a, k, &t)) {
                        nkeys++;
                        printf("BT: classic bond %s\n", bd_addr_to_str(a));
                    }
                    gap_link_key_iterator_done(&it);
                }
                int nle_slots = le_device_db_max_count();
                int nle = 0;
                for (int i = 0; i < nle_slots; i++) {
                    int at = 0;
                    bd_addr_t a;
                    if (!le_db_get(i, &at, a)) {
                        continue;
                    }
                    nle++;
                    printf("BT: BLE bond [%d] %s type=%d\n", i, bd_addr_to_str(a), at);
                }
                // Let a classic link enter sniff before the first BLE scan.
                reconnect_next_at = time_us_64() + 2000000;
                printf("BT: HCI working, %u classic + %d BLE bond(s)\n", nkeys, nle);
            }
            break;

        case HCI_EVENT_PIN_CODE_REQUEST:
            hci_event_pin_code_request_get_bd_addr(packet, event_addr);
            gap_pin_code_response(event_addr, "0000");
            break;

        case HCI_EVENT_USER_CONFIRMATION_REQUEST:
            hci_event_user_confirmation_request_get_bd_addr(packet, event_addr);
            gap_ssp_confirmation_response(event_addr);
            break;

        case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: {
            if (hci_event_remote_name_request_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
                break;
            }
            hci_event_remote_name_request_complete_get_bd_addr(packet, event_addr);
            const char* remote_name = hci_event_remote_name_request_complete_get_remote_name(packet);
            if (remote_name != NULL) {
                size_t nlen = 0;
                while ((nlen < 248) && (remote_name[nlen] != 0)) {
                    nlen++;
                }
                techremap_bt_device_named(event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR, remote_name, nlen);
                printf("BT: remote name '%.*s' for %s\n", (int) nlen, remote_name, bd_addr_to_str(event_addr));
            }
            break;
        }

        case GAP_EVENT_INQUIRY_RESULT: {
            if (!pairing_active) {
                break;
            }
            uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
            if (((cod >> 8) & 0x1f) != COD_MAJOR_PERIPHERAL) {
                break;
            }
            gap_event_inquiry_result_get_bd_addr(packet, event_addr);
            if (gap_event_inquiry_result_get_name_available(packet)) {
                techremap_bt_device_named(event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR,
                    (const char*) gap_event_inquiry_result_get_name(packet),
                    gap_event_inquiry_result_get_name_len(packet));
            }
            if (gap_event_inquiry_result_get_device_id_available(packet)) {
                inquiry_id_remember(event_addr, gap_event_inquiry_result_get_device_id_vendor_id(packet),
                    gap_event_inquiry_result_get_device_id_product_id(packet));
            }
            gap_inquiry_stop();
            inquiry_active = false;
            le_scan_stop();
            uint16_t hid_cid = 0;
            status = hid_host_connect(event_addr, HID_PROTOCOL_MODE_REPORT, &hid_cid);
            printf("BT: classic hid_host_connect %s status=0x%02x\n", bd_addr_to_str(event_addr), status);
            if (status == ERROR_CODE_SUCCESS) {
                pending_connect_cid = hid_cid;
                int slot = slot_alloc(SLOT_CLASSIC, event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR);
                if (slot >= 0) {
                    hid_slots[slot].hid_cid = hid_cid;
                    inquiry_id_lookup(event_addr, &hid_slots[slot].vid, &hid_slots[slot].pid);
                }
            } else {
                pairing_stop();
            }
            break;
        }

        case GAP_EVENT_INQUIRY_COMPLETE:
            inquiry_active = false;
            if (pairing_active && (pending_connect_cid == 0) && !ble_connect_pending) {
                // Keep pairing window open for BLE-only finds until timeout.
            }
            break;

        case GAP_EVENT_ADVERTISING_REPORT: {
            if (!pairing_active && !reconnect_scan) {
                break;
            }
            gap_event_advertising_report_get_address(packet, event_addr);
            bd_addr_type_t at = (bd_addr_type_t) gap_event_advertising_report_get_address_type(packet);
            uint8_t ev = gap_event_advertising_report_get_advertising_event_type(packet);
            bool bonded = le_addr_is_bonded(at, event_addr);
            bool hid = adv_contains_hid(packet);
            // 0 ADV_IND, 1 ADV_DIRECT_IND, 4 SCAN_RSP. The HID UUID is often only
            // in the scan response, which is how the pair button finds the glasses.
            bool connectable = (ev == 0) || (ev == 1) || (ev == 4);
            if (pairing_active) {
                if (!hid && !bonded) {
                    break;
                }
            } else if ((bonded || (hid && !BLE_BACKGROUND_SCAN)) && connectable) {
                // With the scan on most of the time, only paired devices are
                // connected to: not any HID device that happens to be nearby.
                printf("BT: BLE reconnect ad %s type=%u ev=%u hid=%u bond=%u\n",
                       bd_addr_to_str(event_addr), at, ev, hid ? 1 : 0, bonded ? 1 : 0);
            } else if (reconnect_scan && !rpa_lookup_busy && !ble_connect_pending &&
                       addr_is_rpa(at, event_addr) && !rpa_known_not_ours(event_addr)) {
                // Directed reconnect ads often have no HID UUID and a fresh
                // private address. Ask the bond DB if this RPA is ours.
                if (sm_address_resolution_lookup(BD_ADDR_TYPE_LE_RANDOM, event_addr) == 0) {
                    memcpy(rpa_lookup_addr, event_addr, 6);
                    rpa_lookup_busy = true;
                    printf("BT: BLE resolve RPA %s\n", bd_addr_to_str(event_addr));
                }
                break;
            } else {
                break;
            }
            adv_maybe_name(packet, event_addr, (uint8_t) at);
            if (inquiry_active) {
                gap_inquiry_stop();
                inquiry_active = false;
            }
            bool was_reconnect = reconnect_scan && !pairing_active;
            ble_connect_to(event_addr, at);
            if (was_reconnect) {
                reconnect_scan = false;
                if (!ble_connect_pending) {
                    reconnect_next_at = time_us_64() + RECONNECT_PAUSE_US;
                }
            }
            break;
        }

        case HCI_EVENT_MODE_CHANGE: {
            uint8_t mode_st = hci_event_mode_change_get_status(packet);
            hci_con_handle_t mode_handle = hci_event_mode_change_get_handle(packet);
            uint8_t link_mode = hci_event_mode_change_get_mode(packet);
            uint16_t sniff_slots = hci_event_mode_change_get_interval(packet);
            unsigned sniff_cs = (unsigned) sniff_slots * 625u / 10u;
            printf("BT: mode change status=0x%02x handle=%u mode=%u interval=%u (%u.%02u ms)\n", mode_st,
                   mode_handle, link_mode, sniff_slots, sniff_cs / 100u, sniff_cs % 100u);
            int mode_slot = slot_find_con_handle(mode_handle);
            if ((mode_slot >= 0) && (hid_slots[mode_slot].kind == SLOT_CLASSIC)) {
                if ((mode_st == ERROR_CODE_SUCCESS) && (link_mode == 2)) {
                    hid_slots[mode_slot].in_sniff = true;
                    hid_slots[mode_slot].sniff_slots = sniff_slots;
                    hid_slots[mode_slot].sniff_at = 0;
                } else {
                    hid_slots[mode_slot].in_sniff = false;
                    hid_slots[mode_slot].sniff_slots = 0;
                    if (hid_slots[mode_slot].sniff_tries < 3) {
                        hid_slots[mode_slot].sniff_at = time_us_64() + 1000000;
                    }
                }
            }
            break;
        }

        case HCI_EVENT_DISCONNECTION_COMPLETE: {
            hci_con_handle_t handle = hci_event_disconnection_complete_get_connection_handle(packet);
            int slot = slot_find_con_handle(handle);
            if (slot >= 0) {
                uint8_t reason = hci_event_disconnection_complete_get_reason(packet);
                stat_disc_reason = reason;
                __atomic_fetch_add(&stat_disc_count, 1, __ATOMIC_RELAXED);
                printf("BT: disconnect slot=%d reason=0x%02x\n", slot, reason);
                if (hid_slots[slot].hids_cid) {
                    hids_client_disconnect(hid_slots[slot].hids_cid);
                }
                event_q_push(ConnEventKind::Disconnected, (uint8_t) slot);
                bool was_ble = hid_slots[slot].kind == SLOT_BLE;
                slot_free(slot);
                if (was_ble && !pairing_active) {
                    reconnect_next_at = time_us_64();
                }
            }
            if (ble_connect_pending && (ble_pending_handle == handle)) {
                ble_connect_pending = false;
                ble_pending_handle = HCI_CON_HANDLE_INVALID;
            }
            break;
        }

        case HCI_EVENT_LE_META:
            if (hci_event_le_meta_get_subevent_code(packet) == HCI_SUBEVENT_LE_CONNECTION_UPDATE_COMPLETE) {
                uint8_t up_st = hci_subevent_le_connection_update_complete_get_status(packet);
                uint16_t interval = hci_subevent_le_connection_update_complete_get_conn_interval(packet);
                uint16_t latency = hci_subevent_le_connection_update_complete_get_conn_latency(packet);
                printf("BT: LE conn update status=0x%02x interval=%u (%u.%02ums) latency=%u\n", up_st, interval,
                       (unsigned) ((interval * 125u) / 100u), (unsigned) ((interval * 125u) % 100u), latency);
                if (up_st == ERROR_CODE_SUCCESS) {
                    stat_interval = interval;
                    stat_latency = latency;
                }
            }
            break;

        case HCI_EVENT_META_GAP:
            if (hci_event_gap_meta_get_subevent_code(packet) != GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
                break;
            }
            status = gap_subevent_le_connection_complete_get_status(packet);
            if (status != ERROR_CODE_SUCCESS) {
                printf("BT: LE connect failed 0x%02x\n", status);
                ble_connect_pending = false;
                reconnect_scan = false;
                if (pairing_active) {
                    pairing_stop();
                } else {
                    reconnect_next_at = time_us_64() + RECONNECT_PAUSE_US;
                }
                break;
            }
            reconnect_scan = false;
            {
                hci_con_handle_t handle = gap_subevent_le_connection_complete_get_connection_handle(packet);
                gap_subevent_le_connection_complete_get_peer_address(packet, event_addr);
                bd_addr_type_t at = (bd_addr_type_t) gap_subevent_le_connection_complete_get_peer_address_type(packet);
                uint16_t interval = gap_subevent_le_connection_complete_get_conn_interval(packet);
                uint16_t latency = gap_subevent_le_connection_complete_get_conn_latency(packet);
                ble_pending_handle = handle;
                ble_connect_pending = true;
                // End the pairing scan as soon as a link is up (keeps HID latency clean).
                le_scan_stop();
                int slot = slot_alloc(SLOT_BLE, event_addr, (uint8_t) at);
                if (slot < 0) {
                    gap_disconnect(handle);
                    ble_connect_pending = false;
                    break;
                }
                hid_slots[slot].con_handle = handle;
                printf("BT: LE connected slot=%d %s interval=%u (%u.%02ums) latency=%u — pairing/encrypt\n", slot,
                       bd_addr_to_str(event_addr), interval, (unsigned) ((interval * 125u) / 100u),
                       (unsigned) ((interval * 125u) % 100u), latency);
                stat_interval = interval;
                stat_latency = latency;
                // One full HID report per radio packet. Default 27-byte PDUs split a
                // 64–78 byte report into several packets and the link drops pieces.
                hci_send_cmd(&hci_le_set_data_length, handle, (uint16_t) 251, (uint16_t) 2120);
                sm_request_pairing(handle);
            }
            break;

        case HCI_EVENT_HID_META:
            switch (hci_event_hid_meta_get_subevent_code(packet)) {
                case HID_SUBEVENT_INCOMING_CONNECTION: {
                    uint16_t hid_cid = hid_subevent_incoming_connection_get_hid_cid(packet);
                    hid_subevent_incoming_connection_get_address(packet, event_addr);
                    int slot = slot_alloc(SLOT_CLASSIC, event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR);
                    if (slot < 0) {
                        hid_host_decline_connection(hid_cid);
                        break;
                    }
                    hid_slots[slot].hid_cid = hid_cid;
                    inquiry_id_lookup(event_addr, &hid_slots[slot].vid, &hid_slots[slot].pid);
                    hid_host_accept_connection(hid_cid, HID_PROTOCOL_MODE_REPORT);
                    break;
                }

                case HID_SUBEVENT_CONNECTION_OPENED: {
                    status = hid_subevent_connection_opened_get_status(packet);
                    uint16_t hid_cid = hid_subevent_connection_opened_get_hid_cid(packet);
                    hid_subevent_connection_opened_get_bd_addr(packet, event_addr);
                    if (status != ERROR_CODE_SUCCESS) {
                        printf("BT: classic HID open failed 0x%02x\n", status);
                        int slot = slot_find_cid(hid_cid);
                        if (slot < 0) {
                            slot = slot_find_addr(event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR);
                        }
                        if (slot >= 0) {
                            slot_free(slot);
                        }
                        if (hid_cid == pending_connect_cid) {
                            pending_connect_cid = 0;
                            pairing_stop();
                        }
                        break;
                    }
                    int slot = slot_find_cid(hid_cid);
                    if (slot < 0) {
                        slot = slot_alloc(SLOT_CLASSIC, event_addr, TECHREMAP_BT_ADDR_TYPE_BREDR);
                        if (slot >= 0) {
                            hid_slots[slot].hid_cid = hid_cid;
                        }
                    }
                    if (slot >= 0) {
                        memcpy(hid_slots[slot].addr, event_addr, 6);
                        hid_slots[slot].hid_cid = hid_cid;
                        hid_slots[slot].ready = false;
                        hid_slots[slot].sony_full = false;
                        hid_slots[slot].sony_pending = false;
                        hid_slots[slot].sony_mode = 0;
                        hid_slots[slot].sony_seen_31 = false;
                        hid_slots[slot].in_sniff = false;
                        hid_slots[slot].sniff_tries = 0;
                        hid_slots[slot].sniff_at = 0;
                        hid_slots[slot].sniff_slots = 0;
                        hid_slots[slot].con_handle = HCI_CON_HANDLE_INVALID;
                    }
                    if (hid_cid == pending_connect_cid) {
                        pending_connect_cid = 0;
                        pairing_stop();
                    }
                    gap_remote_name_request(event_addr, 0, 0);
                    printf("BT: classic HID connected slot=%d %s\n", slot, bd_addr_to_str(event_addr));
                    break;
                }

                case HID_SUBEVENT_DESCRIPTOR_AVAILABLE: {
                    status = hid_subevent_descriptor_available_get_status(packet);
                    uint16_t hid_cid = hid_subevent_descriptor_available_get_hid_cid(packet);
                    int slot = slot_find_cid(hid_cid);
                    if ((status != ERROR_CODE_SUCCESS) || (slot < 0)) {
                        printf("BT: classic descriptor unavailable status=0x%02x slot=%d\n", status, slot);
                        break;
                    }
                    const uint8_t* desc = hid_descriptor_storage_get_descriptor_data(hid_cid);
                    uint16_t desc_len = hid_descriptor_storage_get_descriptor_len(hid_cid);
                    if ((desc == NULL) || (desc_len == 0) || (desc_len > sizeof(((desc_item_t*) 0)->data))) {
                        break;
                    }
                    desc_item_t item = {};
                    item.slot = (uint8_t) slot;
                    item.vid = hid_slots[slot].vid;
                    item.pid = hid_slots[slot].pid;
                    item.len = desc_len;
                    memcpy(item.data, desc, desc_len);
                    desc_q_push(&item);
                    if (desc_has_report_id(desc, desc_len, 0x31)) {
                        hid_slots[slot].sony_pending = true;
                        printf("BT: Sony report 0x31 in descriptor, slot=%d\n", slot);
                    }
                    break;
                }

                case HID_SUBEVENT_REPORT: {
                    uint16_t hid_cid = hid_subevent_report_get_hid_cid(packet);
                    int slot = slot_find_cid(hid_cid);
                    if ((slot < 0) || !hid_slots[slot].ready) {
                        __atomic_fetch_add(&stat_not_ready, 1, __ATOMIC_RELAXED);
                        break;
                    }
                    const uint8_t* report = hid_subevent_report_get_report(packet);
                    uint16_t report_len = hid_subevent_report_get_report_len(packet);
                    if ((report_len < 1) || (report[0] != 0xa1)) {
                        break;
                    }
                    report++;
                    report_len--;
                    if (report_len == 0) {
                        break;
                    }
                    // Drop the 10-byte 0x01 flood only after a real 0x31 report has
                    // arrived. Dropping it earlier mutes the pad when the switch
                    // never happens or the full report is not in the HID map.
                    if (hid_slots[slot].sony_seen_31 && (report[0] == 0x01) && (report_len <= 10)) {
                        break;
                    }
                    // Sony classic input (report 0x31) is 78 bytes. The old 64-byte cap
                    // dropped every one of those, which looks like a dead or stuttering stick.
                    if (report_len > HID_REPORT_BYTES) {
                        report_len = HID_REPORT_BYTES;
                        __atomic_fetch_add(&stat_truncated, 1, __ATOMIC_RELAXED);
                    }
                    report_item_t item = {};
                    item.slot = (uint8_t) slot;
                    item.report_id = REPORT_ID_INLINE;
                    item.len = (uint8_t) report_len;
                    memcpy(item.data, report, report_len);
                    note_report(report_q_push(&item), report[0], item.len);
                    break;
                }

                case HID_SUBEVENT_CONNECTION_CLOSED: {
                    uint16_t hid_cid = hid_subevent_connection_closed_get_hid_cid(packet);
                    int slot = slot_find_cid(hid_cid);
                    if (slot >= 0) {
                        event_q_push(ConnEventKind::Disconnected, (uint8_t) slot);
                        slot_free(slot);
                    }
                    break;
                }

                default:
                    break;
            }
            break;

        default:
            break;
    }
}

static void handle_hids_client_event(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    (void) packet_type;
    (void) channel;
    (void) size;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META) {
        return;
    }
    switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
        case GATTSERVICE_SUBEVENT_HID_SERVICE_CONNECTED: {
            uint8_t st = gattservice_subevent_hid_service_connected_get_status(packet);
            uint16_t hids_cid = gattservice_subevent_hid_service_connected_get_hids_cid(packet);
            int slot = slot_find_hids_cid(hids_cid);
            if (slot < 0) {
                // Match by pending handle
                slot = slot_find_con_handle(ble_pending_handle);
                if (slot >= 0) {
                    hid_slots[slot].hids_cid = hids_cid;
                }
            }
            if (st != ERROR_CODE_SUCCESS) {
                printf("BT: HOGP connect failed 0x%02x\n", st);
                if (slot >= 0) {
                    gap_disconnect(hid_slots[slot].con_handle);
                    slot_free(slot);
                }
                ble_connect_pending = false;
                if (pairing_active) {
                    pairing_stop();
                }
                break;
            }
            if (slot < 0) {
                break;
            }
            ble_connect_pending = false;
            if (pairing_active) {
                pairing_stop();
            }
            // Re-assert low latency after GATT/HOGP setup (pairing can leave slow params).
            ble_apply_low_latency(hid_slots[slot].con_handle);
            uint8_t num = gattservice_subevent_hid_service_connected_get_num_instances(packet);
            printf("BT: HOGP ready slot=%d services=%u\n", slot, num);
            // Use first HID service's report map as descriptor.
            const uint8_t* desc = hids_client_descriptor_storage_get_descriptor_data(hids_cid, 0);
            uint16_t desc_len = hids_client_descriptor_storage_get_descriptor_len(hids_cid, 0);
            if ((desc != NULL) && (desc_len > 0) && (desc_len <= sizeof(((desc_item_t*) 0)->data))) {
                desc_item_t item = {};
                item.slot = (uint8_t) slot;
                item.vid = hid_slots[slot].vid;
                item.pid = hid_slots[slot].pid;
                item.len = desc_len;
                memcpy(item.data, desc, desc_len);
                desc_q_push(&item);
            } else {
                printf("BT: HOGP descriptor missing/empty\n");
            }
            break;
        }

        case GATTSERVICE_SUBEVENT_HID_REPORT: {
            uint16_t hids_cid = gattservice_subevent_hid_report_get_hids_cid(packet);
            int slot = slot_find_hids_cid(hids_cid);
            if ((slot < 0) || !hid_slots[slot].ready) {
                __atomic_fetch_add(&stat_not_ready, 1, __ATOMIC_RELAXED);
                break;
            }
            uint8_t report_id = gattservice_subevent_hid_report_get_report_id(packet);
            const uint8_t* report = gattservice_subevent_hid_report_get_report(packet);
            uint16_t report_len = gattservice_subevent_hid_report_get_report_len(packet);
            // BTstack always prefixes the GATT report_id as the first payload byte.
            // Strip it here; re-apply at poll time only if the HID descriptor uses IDs.
            // (Keeping a non-zero prefix when the map has no Report ID tags shifts every
            // field by one byte — classic+BLE sticks then appear to move together.)
            if ((report_len >= 1) && (report[0] == report_id)) {
                report++;
                report_len--;
            }
            if (report_len == 0) {
                break;
            }
            // Keep the head of an oversized report (sticks and buttons live there).
            // Dropping it made Sony's 78-byte BT report look like a dead controller.
            if (report_len > HID_REPORT_BYTES) {
                report_len = HID_REPORT_BYTES;
                __atomic_fetch_add(&stat_truncated, 1, __ATOMIC_RELAXED);
            }
            report_item_t item = {};
            item.slot = (uint8_t) slot;
            item.report_id = report_id;
            item.len = (uint8_t) report_len;
            memcpy(item.data, report, report_len);
            note_report(report_q_push(&item), report_id, item.len);
            break;
        }

        case GATTSERVICE_SUBEVENT_HID_SERVICE_DISCONNECTED: {
            uint16_t hids_cid = gattservice_subevent_hid_service_disconnected_get_hids_cid(packet);
            int slot = slot_find_hids_cid(hids_cid);
            if (slot >= 0) {
                event_q_push(ConnEventKind::Disconnected, (uint8_t) slot);
                slot_free(slot);
            }
            break;
        }

        default:
            break;
    }
}

static void sm_packet_handler(uint8_t packet_type, uint16_t channel, uint8_t* packet, uint16_t size) {
    (void) channel;
    (void) size;
    if (packet_type != HCI_EVENT_PACKET) {
        return;
    }

    bool start_hogp = false;
    hci_con_handle_t handle = HCI_CON_HANDLE_INVALID;

    switch (hci_event_packet_get_type(packet)) {
        case SM_EVENT_IDENTITY_RESOLVING_SUCCEEDED: {
            rpa_lookup_busy = false;
            if (!reconnect_scan || ble_connect_pending || pairing_active) {
                break;
            }
            bd_addr_t resolved;
            sm_event_identity_resolving_succeeded_get_address(packet, resolved);
            if (memcmp(resolved, rpa_lookup_addr, 6) != 0) {
                break;
            }
            bd_addr_type_t resolved_type =
                (bd_addr_type_t) sm_event_identity_resolving_succeeded_get_addr_type(packet);
            printf("BT: BLE RPA resolved %s\n", bd_addr_to_str(resolved));
            ble_connect_to(resolved, resolved_type);
            reconnect_scan = false;
            if (!ble_connect_pending) {
                reconnect_next_at = time_us_64() + RECONNECT_PAUSE_US;
            }
            break;
        }
        case SM_EVENT_IDENTITY_RESOLVING_FAILED:
            if (rpa_lookup_busy) {
                memcpy(rpa_not_ours[rpa_not_ours_next], rpa_lookup_addr, 6);
                rpa_not_ours_next = (uint8_t) ((rpa_not_ours_next + 1) % RPA_NOT_OURS_N);
            }
            rpa_lookup_busy = false;
            break;
        case SM_EVENT_JUST_WORKS_REQUEST:
            sm_just_works_confirm(sm_event_just_works_request_get_handle(packet));
            break;
        case SM_EVENT_NUMERIC_COMPARISON_REQUEST:
            sm_numeric_comparison_confirm(sm_event_numeric_comparison_request_get_handle(packet));
            break;
        case SM_EVENT_PASSKEY_DISPLAY_NUMBER:
            printf("BT: BLE passkey %" PRIu32 "\n", sm_event_passkey_display_number_get_passkey(packet));
            break;
        case SM_EVENT_PAIRING_COMPLETE:
            handle = sm_event_pairing_complete_get_handle(packet);
            if (sm_event_pairing_complete_get_status(packet) == ERROR_CODE_SUCCESS) {
                printf("BT: BLE pairing OK\n");
                le_remember_peer(handle);
                start_hogp = true;
            } else {
                printf("BT: BLE pairing failed 0x%02x\n", sm_event_pairing_complete_get_status(packet));
                gap_disconnect(handle);
                ble_connect_pending = false;
            }
            break;
        case SM_EVENT_REENCRYPTION_COMPLETE:
            handle = sm_event_reencryption_complete_get_handle(packet);
            printf("BT: BLE re-encryption complete\n");
            start_hogp = true;
            break;
        default:
            break;
    }

    if (!start_hogp || (handle == HCI_CON_HANDLE_INVALID)) {
        return;
    }
    int slot = slot_find_con_handle(handle);
    if (slot < 0) {
        slot = slot_alloc(SLOT_BLE, ble_pending_addr, (uint8_t) ble_pending_addr_type);
        if (slot >= 0) {
            hid_slots[slot].con_handle = handle;
        }
    }
    if (slot < 0) {
        gap_disconnect(handle);
        return;
    }
    uint16_t hids_cid = 0;
    uint8_t st = hids_client_connect(handle, handle_hids_client_event, HID_PROTOCOL_MODE_REPORT, &hids_cid);
    printf("BT: hids_client_connect status=0x%02x cid=%u\n", st, hids_cid);
    if (st == ERROR_CODE_SUCCESS) {
        hid_slots[slot].hids_cid = hids_cid;
    } else {
        gap_disconnect(handle);
        slot_free(slot);
        ble_connect_pending = false;
    }
}

void bt_hid_host_init(void) {
    if (!queue_crit_ready) {
        critical_section_init(&queue_crit);
        queue_crit_ready = true;
    }

    l2cap_init();
    sdp_init();

    // BLE stack
    sm_init();
    sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    sm_set_authentication_requirements(SM_AUTHREQ_BONDING);
    gatt_client_init();
    att_server_init(profile_data, NULL, NULL);
    hids_client_init(ble_hid_descriptor_storage, sizeof(ble_hid_descriptor_storage));

    // Classic HID host
    hid_host_init(hid_descriptor_storage, sizeof(hid_descriptor_storage));
    hid_host_register_packet_handler(packet_handler);

    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);
    gap_set_bondable_mode(1);

    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_SNIFF_MODE | LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);

    // Prefer a tight LE connection for HID; reject peripheral requests that would feel laggy.
    gap_set_connection_parameters(BLE_CONN_SCAN_INTERVAL, BLE_CONN_SCAN_WINDOW, BLE_CONN_INTERVAL_MIN,
                                 BLE_CONN_INTERVAL_MAX, BLE_CONN_LATENCY, BLE_CONN_SUPERVISION, BLE_CONN_CE_MIN,
                                 BLE_CONN_CE_MAX);
    {
        le_connection_parameter_range_t range;
        gap_get_connection_parameter_range(&range);
        range.le_conn_interval_min = BLE_CONN_INTERVAL_MIN;
        range.le_conn_interval_max = BLE_CONN_INTERVAL_MAX;
        range.le_conn_latency_min = 0;
        range.le_conn_latency_max = 4;
        range.le_supervision_timeout_min = 100;
        range.le_supervision_timeout_max = 3200;
        gap_set_connection_parameter_range(&range);
    }

    gap_set_local_name("MT Bluetooth Hub");
    gap_discoverable_control(0);
    gap_connectable_control(1);

    hci_event_callback_registration.callback = &packet_handler;
    hci_add_event_handler(&hci_event_callback_registration);

    sm_event_callback_registration.callback = &sm_packet_handler;
    sm_add_event_handler(&sm_event_callback_registration);

    hci_power_control(HCI_POWER_ON);
}

void bt_hid_host_pair_new_device(void) {
    if (!bt_working) {
        return;
    }
    pairing_active = true;
    pairing_led_state = false;
    pairing_led_toggle_at = 0;
    pairing_until = time_us_64() + PAIRING_TIMEOUT_US;
    pending_connect_cid = 0;
    if (ble_connect_pending) {
        gap_connect_cancel();
        ble_connect_pending = false;
    }
    reconnect_scan = false;
    rpa_lookup_busy = false;
    gap_discoverable_control(1);
    gap_inquiry_start(INQUIRY_DURATION_UNITS);
    inquiry_active = true;
    le_scan_start();
    printf("BT: pairing — classic inquiry + BLE scan (~60s), then scan off\n");
}

void bt_hid_host_clear_bonds(void) {
    printf("BT: clearing all classic + BLE bonds\n");
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used) {
            continue;
        }
        if (hid_slots[i].kind == SLOT_CLASSIC) {
            hid_host_disconnect(hid_slots[i].hid_cid);
        } else if (hid_slots[i].kind == SLOT_BLE) {
            if (hid_slots[i].hids_cid) {
                hids_client_disconnect(hid_slots[i].hids_cid);
            }
            if (hid_slots[i].con_handle != HCI_CON_HANDLE_INVALID) {
                gap_disconnect(hid_slots[i].con_handle);
            }
        }
    }
    gap_delete_all_link_keys();
    int nle = le_device_db_max_count();
    for (int i = nle - 1; i >= 0; i--) {
        int at = 0;
        bd_addr_t a;
        if (!le_db_get(i, &at, a)) {
            continue;
        }
        gap_delete_bonding((bd_addr_type_t) at, a);
    }
    bt_hid_host_drop_invalid_bonds();
    techremap_bt_bonds_cleared();
    pairing_stop();
}

bool bt_hid_host_pairing(void) {
    return pairing_active;
}

bool bt_hid_host_hid_ready_for_addr(const bd_addr_t addr) {
    int slot = slot_find_addr_any(addr);
    return (slot >= 0) && hid_slots[slot].ready;
}

void bt_hid_host_disconnect_addr(const bd_addr_t addr) {
    int slot = slot_find_addr_any(addr);
    if (slot < 0) {
        return;
    }
    if (hid_slots[slot].kind == SLOT_CLASSIC) {
        hid_host_disconnect(hid_slots[slot].hid_cid);
    } else if (hid_slots[slot].kind == SLOT_BLE) {
        if (hid_slots[slot].hids_cid) {
            hids_client_disconnect(hid_slots[slot].hids_cid);
        }
        if (hid_slots[slot].con_handle != HCI_CON_HANDLE_INVALID) {
            gap_disconnect(hid_slots[slot].con_handle);
        }
    }
}

void bt_hid_host_foreach_connected(techremap_bt_conn_cb_t cb, void* ctx) {
    if (cb == NULL) {
        return;
    }
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used) {
            cb(hid_slots[i].addr, app_addr_type_for_slot(&hid_slots[i]), hid_slots[i].ready, ctx);
        }
    }
}

void bt_hid_host_rescan(void) {
    // Intentionally empty: LE scan must never run outside an explicit pair window.
}

static bool input_report_mapped(uint16_t interface, uint8_t report_id) {
    auto dev = their_usages.find(interface);
    if (dev == their_usages.end()) {
        return false;
    }
    auto rid = dev->second.find(report_id);
    return (rid != dev->second.end()) && !rid->second.empty();
}

// Bit position of the first stick (X..Rz) in an input report, or -1.
static int stick_bitpos(uint16_t interface, uint8_t report_id) {
    auto dev = their_usages.find(interface);
    if (dev == their_usages.end()) {
        return -1;
    }
    auto rid = dev->second.find(report_id);
    if ((rid == dev->second.end()) || rid->second.empty()) {
        return -1;
    }
    int best = -1;
    for (auto const& entry : rid->second) {
        uint32_t usage = entry.first;
        uint16_t u = (uint16_t) (usage & 0xFFFF);
        if (((usage >> 16) == 1) && (u >= 0x30) && (u <= 0x35) && !entry.second.is_array) {
            if ((best < 0) || ((int) entry.second.bitpos < best)) {
                best = (int) entry.second.bitpos;
            }
        }
    }
    return best;
}

// Bluetooth report 0x31 is [id][sequence][same bytes as USB report 0x01...].
// The SDP map sometimes describes 0x31 with that extra byte, sometimes only
// describes the short 0x01 report. Pick a presentation that the parser can read.
static void sony_decide_mode(int slot) {
    if ((slot < 0) || (slot >= MAX_HID_SLOTS) || (hid_slots[slot].sony_mode != 0)) {
        return;
    }
    if (!hid_slots[slot].sony_pending && !hid_slots[slot].sony_full) {
        return;
    }
    uint16_t interface = (uint16_t) (slot << 8);
    int axis31 = stick_bitpos(interface, 0x31);
    if (input_report_mapped(interface, 0x31) && (axis31 >= 8)) {
        hid_slots[slot].sony_mode = 1;
    } else if (axis31 >= 0) {
        hid_slots[slot].sony_mode = 2;
    } else if (input_report_mapped(interface, 0x01)) {
        hid_slots[slot].sony_mode = 3;
    } else {
        hid_slots[slot].sony_mode = 4;
        hid_slots[slot].sony_pending = false;
    }
    printf("BT: Sony present mode=%u slot=%d axis31=%d\n", hid_slots[slot].sony_mode, slot, axis31);
}

static void sony_present_report(report_item_t* rep) {
    if ((rep->report_id != REPORT_ID_INLINE) || (rep->len < 3) || (rep->data[0] != 0x31)) {
        return;
    }
    int slot = rep->slot;
    if ((slot < 0) || (slot >= MAX_HID_SLOTS)) {
        return;
    }
    if (hid_slots[slot].sony_mode == 0) {
        sony_decide_mode(slot);
    }
    uint8_t mode = hid_slots[slot].sony_mode;
    if ((mode == 2) || (mode == 3)) {
        memmove(rep->data + 1, rep->data + 2, (size_t) rep->len - 2);
        rep->len--;
        if (mode == 3) {
            rep->data[0] = 0x01;
        }
    }
    if ((mode >= 1) && (mode <= 3)) {
        hid_slots[slot].sony_seen_31 = true;
    }
}

void bt_hid_host_poll(bool* got_report) {
    *got_report = false;

    uint64_t now = time_us_64();

    if (pairing_active) {
        if ((pairing_until != 0) && (now >= pairing_until) && (pending_connect_cid == 0) && !ble_connect_pending) {
            printf("BT: pairing timeout\n");
            pairing_stop();
        } else if (now >= pairing_led_toggle_at) {
            pairing_led_state = !pairing_led_state;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, pairing_led_state);
            pairing_led_toggle_at = now + 150000;
        }
    } else {
        ble_reconnect_poll(now);
    }
    desc_item_t desc;
    while (desc_q_pop(&desc)) {
        uint16_t interface = (uint16_t) (desc.slot << 8);
        parse_descriptor(desc.vid, desc.pid, desc.data, desc.len, interface, 0);
        // Each device keeps its own hub port (its device number in the app), also
        // when the devices connect in another order after a power cycle.
        uint8_t hub_port = (uint8_t) (desc.slot + 1);
        if (desc.slot < MAX_HID_SLOTS) {
            hub_port = techremap_bt_device_port(hid_slots[desc.slot].addr, hid_slots[desc.slot].addr_type, hub_port);
        }
        device_connected_callback(interface, desc.vid, desc.pid, hub_port);
        if (desc.slot < MAX_HID_SLOTS) {
            hid_slots[desc.slot].ready = true;
        }
        printf("BT: descriptor parsed slot=%d vid=%04x pid=%04x len=%u report_ids=%d hub=%u\n", desc.slot, desc.vid,
               desc.pid, desc.len, has_report_id_theirs[interface] ? 1 : 0, (unsigned) hub_port);
        sony_decide_mode(desc.slot);
        if ((desc.slot < MAX_HID_SLOTS) && (hid_slots[desc.slot].kind == SLOT_CLASSIC) &&
            (hid_slots[desc.slot].sniff_tries == 0)) {
            hid_slots[desc.slot].sniff_at = now + 400000;
        }
    }

    static uint64_t sony_retry_at = 0;
    if (now >= sony_retry_at) {
        bool failed = false;
        for (int i = 0; i < MAX_HID_SLOTS; i++) {
            uint8_t mode = hid_slots[i].sony_mode;
            // One output report turns on the full input. Repeating it costs airtime.
            if (hid_slots[i].used && (mode >= 1) && (mode <= 3) && !hid_slots[i].sony_full) {
                if (sony_enable_full_report(hid_slots[i].hid_cid)) {
                    hid_slots[i].sony_full = true;
                } else {
                    failed = true;
                }
            }
        }
        if (failed) {
            sony_retry_at = now + 500000;
        }
    }

    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used || (hid_slots[i].kind != SLOT_CLASSIC) || !hid_slots[i].ready || hid_slots[i].in_sniff) {
            continue;
        }
        if ((hid_slots[i].sniff_tries >= CLASSIC_SNIFF_MAX_TRIES) || (hid_slots[i].sniff_at == 0) ||
            (now < hid_slots[i].sniff_at)) {
            continue;
        }
        hci_connection_t* acl = hci_connection_for_bd_addr_and_type(hid_slots[i].addr, BD_ADDR_TYPE_ACL);
        if ((acl == NULL) || (acl->con_handle == HCI_CON_HANDLE_INVALID)) {
            hid_slots[i].sniff_at = now + 500000;
            continue;
        }
        hid_slots[i].con_handle = acl->con_handle;
        uint8_t sniff_st = gap_sniff_mode_enter(acl->con_handle, CLASSIC_SNIFF_MIN, CLASSIC_SNIFF_MAX,
                                                 CLASSIC_SNIFF_ATTEMPT, CLASSIC_SNIFF_TIMEOUT);
        hid_slots[i].sniff_tries++;
        hid_slots[i].sniff_at = 0;
        printf("BT: sniff request slot=%d handle=%u status=0x%02x try=%u\n", i, acl->con_handle, sniff_st,
               hid_slots[i].sniff_tries);
        if ((sniff_st != ERROR_CODE_SUCCESS) && (hid_slots[i].sniff_tries < CLASSIC_SNIFF_MAX_TRIES)) {
            hid_slots[i].sniff_at = now + 1000000;
        }
    }

    conn_event_t ev;
    while (event_q_pop(&ev)) {
        if (ev.kind == ConnEventKind::Disconnected) {
            device_disconnected_callback(ev.slot);
            printf("BT: disconnected slot=%u\n", ev.slot);
        }
    }

    report_item_t rep;
    while (report_q_pop(&rep)) {
        uint16_t interface = (uint16_t) (rep.slot << 8);
        sony_present_report(&rep);
        if (rep.report_id == REPORT_ID_INLINE) {
            handle_received_report(rep.data, rep.len, interface, 0);
        } else {
            bool has_id = has_report_id_theirs.count(interface) && has_report_id_theirs[interface];
            if (has_id) {
                if (rep.report_id != 0) {
                    handle_received_report(rep.data, rep.len, interface, rep.report_id);
                } else {
                    uint8_t buf[HID_REPORT_BYTES + 1];
                    buf[0] = 0;
                    memcpy(buf + 1, rep.data, rep.len);
                    handle_received_report(buf, (int) rep.len + 1, interface, 0);
                }
            } else {
                handle_received_report(rep.data, rep.len, interface, 0);
            }
        }
        *got_report = true;
    }
}

bool techremap_bt_pairing(void) {
    return bt_hid_host_pairing();
}

void techremap_bt_rescan(void) {
    bt_hid_host_rescan();
}

bool techremap_bt_hid_ready_for_addr(const bd_addr_t addr) {
    return bt_hid_host_hid_ready_for_addr(addr);
}

void techremap_bt_disconnect_addr(const bd_addr_t addr) {
    bt_hid_host_disconnect_addr(addr);
}

void techremap_bt_foreach_connected(techremap_bt_conn_cb_t cb, void* ctx) {
    bt_hid_host_foreach_connected(cb, ctx);
}

static_assert(sizeof(bt_radio_stats_t) == 26, "radio stats must fit a config feature report");

void bt_hid_host_get_stats(bt_radio_stats_t* out) {
    out->notifies = __atomic_load_n(&stat_notifies, __ATOMIC_RELAXED);
    out->coalesced = __atomic_load_n(&stat_coalesced, __ATOMIC_RELAXED);
    out->dropped = __atomic_load_n(&stat_dropped, __ATOMIC_RELAXED);
    out->truncated = __atomic_load_n(&stat_truncated, __ATOMIC_RELAXED);
    out->not_ready = __atomic_load_n(&stat_not_ready, __ATOMIC_RELAXED);
    out->interval = stat_interval;
    out->latency = stat_latency;
    out->last_len = stat_last_len;
    out->last_id = stat_last_id;
    out->disc_reason = stat_disc_reason;
    out->disc_count = __atomic_load_n(&stat_disc_count, __ATOMIC_RELAXED);
    uint8_t links = 0;
    uint16_t sniff_ui = 0;
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used) {
            continue;
        }
        if (hid_slots[i].kind == SLOT_BLE) {
            links++;
        } else if (hid_slots[i].in_sniff && (hid_slots[i].sniff_slots != 0)) {
            // Sniff slots are 0.625 ms. The panel multiplies this field by 1.25.
            sniff_ui = (uint16_t) (hid_slots[i].sniff_slots / 2);
        }
    }
    out->ble_links = links;
    if (links == 0) {
        out->interval = sniff_ui;
    }
}

void bt_hid_host_log_stats(void) {
    bt_radio_stats_t s;
    bt_hid_host_get_stats(&s);
    unsigned ms = (unsigned) ((s.interval * 125u) / 100u);
    unsigned frac = (unsigned) ((s.interval * 125u) % 100u);
    printf("BT: in=%" PRIu32 " coal=%" PRIu32 " drop=%" PRIu32 " trunc=%u early=%u iv=%u.%02ums lat=%u last=%02x/%u disc=%u/0x%02x ble=%u\n",
           s.notifies, s.coalesced, s.dropped, s.truncated, s.not_ready, ms, frac, s.latency, s.last_id, s.last_len,
           s.disc_count, s.disc_reason, s.ble_links);
}
