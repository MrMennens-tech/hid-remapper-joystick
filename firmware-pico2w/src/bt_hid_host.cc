// Classic Bluetooth HID host (BTstack). Separate from main.cc / TinyUSB so the
// two HID report-type enums never collide.
//
// Not yet validated on hardware: inquiry pairing, bonded reconnect, multi-slot.

#include <cstring>
#include <cstdio>

#include <pico/critical_section.h>
#include <pico/cyw43_arch.h>
#include <pico/time.h>

// Include BTstack before our headers so bd_addr_t comes from bluetooth.h once.
#include "btstack.h"
#include "classic/hid_host.h"

#include "bt_hid_host.h"
#include "descriptor_parser.h"
#include "remapper.h"
#include "techremap_bt.h"

#define MAX_HID_SLOTS BT_HID_MAX_SLOTS
#define HID_DESCRIPTOR_STORAGE_SIZE 2048
#define REPORT_QUEUE_SIZE 32
#define DESC_QUEUE_SIZE 4
#define EVENT_QUEUE_SIZE 8

#define INQUIRY_DURATION_UNITS 47  // ~60 s (units of 1.28 s)
#define COD_MAJOR_PERIPHERAL 0x05

static uint8_t hid_descriptor_storage[HID_DESCRIPTOR_STORAGE_SIZE];
static btstack_packet_callback_registration_t hci_event_callback_registration;

struct hid_slot_t {
    bool used;
    bool ready;
    uint16_t hid_cid;
    bd_addr_t addr;
    uint16_t vid;
    uint16_t pid;
};

static hid_slot_t hid_slots[MAX_HID_SLOTS];

static volatile bool pairing_active = false;
static volatile bool inquiry_active = false;
static volatile bool bt_working = false;
static uint16_t pending_connect_cid = 0;

struct inquiry_id_t {
    bool used;
    bd_addr_t addr;
    uint16_t vid;
    uint16_t pid;
};
static inquiry_id_t inquiry_ids[8];

static uint64_t pairing_led_toggle_at = 0;
static bool pairing_led_state = false;

struct report_item_t {
    uint8_t slot;
    uint8_t len;
    uint8_t data[64];
};

struct desc_item_t {
    uint8_t slot;
    uint16_t vid;
    uint16_t pid;
    uint16_t len;
    uint8_t data[512];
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

static bool report_q_push(const report_item_t* item) {
    critical_section_enter_blocking(&queue_crit);
    uint8_t next = (uint8_t) ((report_q_head + 1) % REPORT_QUEUE_SIZE);
    if (next == report_q_tail) {
        critical_section_exit(&queue_crit);
        return false;
    }
    report_q[report_q_head] = *item;
    report_q_head = next;
    critical_section_exit(&queue_crit);
    return true;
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
        if (hid_slots[i].used && (hid_slots[i].hid_cid == hid_cid)) {
            return i;
        }
    }
    return -1;
}

static int slot_find_addr(const bd_addr_t addr) {
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used && (memcmp(hid_slots[i].addr, addr, 6) == 0)) {
            return i;
        }
    }
    return -1;
}

static int slot_alloc(const bd_addr_t addr, uint16_t hid_cid) {
    int existing = slot_find_addr(addr);
    if (existing >= 0) {
        hid_slots[existing].hid_cid = hid_cid;
        hid_slots[existing].ready = false;
        return existing;
    }
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (!hid_slots[i].used) {
            memset(&hid_slots[i], 0, sizeof(hid_slots[i]));
            hid_slots[i].used = true;
            hid_slots[i].hid_cid = hid_cid;
            memcpy(hid_slots[i].addr, addr, 6);
            hid_slots[i].vid = 1;
            hid_slots[i].pid = 1;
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

static void pairing_stop() {
    if (inquiry_active) {
        gap_inquiry_stop();
        inquiry_active = false;
    }
    pairing_active = false;
    gap_discoverable_control(0);
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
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
                uint8_t nkeys = 0;
                btstack_link_key_iterator_t it;
                if (gap_link_key_iterator_init(&it)) {
                    bd_addr_t a;
                    link_key_t k;
                    link_key_type_t t;
                    while (gap_link_key_iterator_get_next(&it, a, k, &t)) {
                        nkeys++;
                        printf("BT: stored bond %s\n", bd_addr_to_str(a));
                    }
                    gap_link_key_iterator_done(&it);
                }
                printf("BT: HCI working, %u link key(s) in flash\n", nkeys);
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
                techremap_bt_device_named(event_addr, remote_name, nlen);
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
                techremap_bt_device_named(event_addr, (const char*) gap_event_inquiry_result_get_name(packet),
                    gap_event_inquiry_result_get_name_len(packet));
            }
            if (gap_event_inquiry_result_get_device_id_available(packet)) {
                inquiry_id_remember(event_addr, gap_event_inquiry_result_get_device_id_vendor_id(packet),
                    gap_event_inquiry_result_get_device_id_product_id(packet));
            }
            gap_inquiry_stop();
            inquiry_active = false;
            uint16_t hid_cid = 0;
            status = hid_host_connect(event_addr, HID_PROTOCOL_MODE_REPORT, &hid_cid);
            printf("BT: hid_host_connect %s status=0x%02x\n", bd_addr_to_str(event_addr), status);
            if (status == ERROR_CODE_SUCCESS) {
                pending_connect_cid = hid_cid;
                int slot = slot_alloc(event_addr, hid_cid);
                if (slot >= 0) {
                    inquiry_id_lookup(event_addr, &hid_slots[slot].vid, &hid_slots[slot].pid);
                }
            } else {
                pairing_stop();
            }
            break;
        }

        case GAP_EVENT_INQUIRY_COMPLETE:
            inquiry_active = false;
            if (pairing_active && (pending_connect_cid == 0)) {
                pairing_stop();
                printf("BT: inquiry complete, no HID peripheral connected\n");
            }
            break;

        case HCI_EVENT_HID_META:
            switch (hci_event_hid_meta_get_subevent_code(packet)) {
                case HID_SUBEVENT_INCOMING_CONNECTION: {
                    uint16_t hid_cid = hid_subevent_incoming_connection_get_hid_cid(packet);
                    hid_subevent_incoming_connection_get_address(packet, event_addr);
                    int slot = slot_alloc(event_addr, hid_cid);
                    if (slot < 0) {
                        hid_host_decline_connection(hid_cid);
                        break;
                    }
                    inquiry_id_lookup(event_addr, &hid_slots[slot].vid, &hid_slots[slot].pid);
                    hid_host_accept_connection(hid_cid, HID_PROTOCOL_MODE_REPORT);
                    break;
                }

                case HID_SUBEVENT_CONNECTION_OPENED: {
                    status = hid_subevent_connection_opened_get_status(packet);
                    uint16_t hid_cid = hid_subevent_connection_opened_get_hid_cid(packet);
                    hid_subevent_connection_opened_get_bd_addr(packet, event_addr);
                    if (status != ERROR_CODE_SUCCESS) {
                        printf("BT: HID open failed 0x%02x\n", status);
                        int slot = slot_find_cid(hid_cid);
                        if (slot < 0) {
                            slot = slot_find_addr(event_addr);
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
                        slot = slot_alloc(event_addr, hid_cid);
                    }
                    if (slot >= 0) {
                        memcpy(hid_slots[slot].addr, event_addr, 6);
                        hid_slots[slot].hid_cid = hid_cid;
                        hid_slots[slot].ready = false;
                    }
                    if (hid_cid == pending_connect_cid) {
                        pending_connect_cid = 0;
                        pairing_stop();
                    }
                    // Many controllers omit the name from inquiry EIR; ask explicitly.
                    gap_remote_name_request(event_addr, 0, 0);
                    printf("BT: HID connected slot=%d %s\n", slot, bd_addr_to_str(event_addr));
                    break;
                }

                case HID_SUBEVENT_DESCRIPTOR_AVAILABLE: {
                    status = hid_subevent_descriptor_available_get_status(packet);
                    uint16_t hid_cid = hid_subevent_descriptor_available_get_hid_cid(packet);
                    int slot = slot_find_cid(hid_cid);
                    if ((status != ERROR_CODE_SUCCESS) || (slot < 0)) {
                        printf("BT: descriptor unavailable status=0x%02x slot=%d\n", status, slot);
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
                    break;
                }

                case HID_SUBEVENT_REPORT: {
                    uint16_t hid_cid = hid_subevent_report_get_hid_cid(packet);
                    int slot = slot_find_cid(hid_cid);
                    if ((slot < 0) || !hid_slots[slot].ready) {
                        break;
                    }
                    const uint8_t* report = hid_subevent_report_get_report(packet);
                    uint16_t report_len = hid_subevent_report_get_report_len(packet);
                    if ((report_len < 1) || (report[0] != 0xa1)) {
                        break;
                    }
                    report++;
                    report_len--;
                    if ((report_len == 0) || (report_len > 64)) {
                        break;
                    }
                    report_item_t item = {};
                    item.slot = (uint8_t) slot;
                    item.len = (uint8_t) report_len;
                    memcpy(item.data, report, report_len);
                    report_q_push(&item);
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

void bt_hid_host_init(void) {
    if (!queue_crit_ready) {
        critical_section_init(&queue_crit);
        queue_crit_ready = true;
    }

    l2cap_init();
    sdp_init();

    hid_host_init(hid_descriptor_storage, sizeof(hid_descriptor_storage));
    hid_host_register_packet_handler(packet_handler);

    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
    // 0 = NO_BONDING (link keys were never stored — that broke reboot reconnect).
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);
    gap_set_bondable_mode(1);

    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_SNIFF_MODE | LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);

    gap_set_local_name("MT Bluetooth Hub");
    gap_discoverable_control(0);
    gap_connectable_control(1);

    hci_event_callback_registration.callback = &packet_handler;
    hci_add_event_handler(&hci_event_callback_registration);

    hci_power_control(HCI_POWER_ON);
}

void bt_hid_host_pair_new_device(void) {
    if (!bt_working) {
        return;
    }
    pairing_active = true;
    pairing_led_state = false;
    pairing_led_toggle_at = 0;
    gap_discoverable_control(1);
    gap_inquiry_start(INQUIRY_DURATION_UNITS);
    inquiry_active = true;
    printf("BT: pairing inquiry started (~60s)\n");
}

void bt_hid_host_clear_bonds(void) {
    printf("BT: clearing all link keys\n");
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used) {
            hid_host_disconnect(hid_slots[i].hid_cid);
        }
    }
    gap_delete_all_link_keys();
    techremap_bt_bonds_cleared();
    pairing_stop();
}

bool bt_hid_host_pairing(void) {
    return pairing_active;
}

bool bt_hid_host_hid_ready_for_addr(const bd_addr_t addr) {
    int slot = slot_find_addr(addr);
    return (slot >= 0) && hid_slots[slot].ready;
}

void bt_hid_host_disconnect_addr(const bd_addr_t addr) {
    int slot = slot_find_addr(addr);
    if (slot >= 0) {
        hid_host_disconnect(hid_slots[slot].hid_cid);
    }
}

void bt_hid_host_foreach_connected(techremap_bt_conn_cb_t cb, void* ctx) {
    if (cb == NULL) {
        return;
    }
    for (int i = 0; i < MAX_HID_SLOTS; i++) {
        if (hid_slots[i].used) {
            cb(hid_slots[i].addr, hid_slots[i].ready, ctx);
        }
    }
}

void bt_hid_host_rescan(void) {
}

void bt_hid_host_poll(bool* got_report) {
    *got_report = false;

    // Pairing LED blink (CYW43) while looking for a new device
    if (pairing_active) {
        uint64_t now = time_us_64();
        if (now >= pairing_led_toggle_at) {
            pairing_led_state = !pairing_led_state;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, pairing_led_state);
            pairing_led_toggle_at = now + 150000;
        }
    }

    desc_item_t desc;
    while (desc_q_pop(&desc)) {
        uint16_t interface = (uint16_t) (desc.slot << 8);
        parse_descriptor(desc.vid, desc.pid, desc.data, desc.len, interface, 0);
        device_connected_callback(interface, desc.vid, desc.pid, 0);
        if (desc.slot < MAX_HID_SLOTS) {
            hid_slots[desc.slot].ready = true;
        }
        printf("BT: descriptor parsed slot=%d vid=%04x pid=%04x len=%u\n", desc.slot, desc.vid, desc.pid, desc.len);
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
        handle_received_report(rep.data, rep.len, (uint16_t) (rep.slot << 8));
        *got_report = true;
    }
}

// techremap_bt.h hooks implemented here (connection table ownership)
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
