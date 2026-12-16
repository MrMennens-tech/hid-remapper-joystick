// TechRemap config commands for the Pico W / Pico 2 W dual-mode Bluetooth HID host:
// board info, paired device list / forget / rename, LED strip, GPIO and analog.
//
// Port of firmware-bluetooth/src/techremap_ble.cc without Zephyr: settings live
// in the TechRemap 4K flash sector (same idea as firmware/src/techremap_ext.cc).

#include <cstring>

#include <hardware/adc.h>
#include <hardware/gpio.h>
#include <hardware/sync.h>
#include <pico/mutex.h>

// Include BTstack before our headers so bd_addr_t comes from bluetooth.h once.
#include "btstack.h"
#include "ble/le_device_db.h"
#include "ble/sm.h"

#include "techremap_bt.h"
#include "bt_hid_host.h"
#include "crc.h"
#include "globals.h"
#include "platform.h"
#include "remapper.h"
#include "techremap_ext.h"
#include "ws2812_led.h"

#define TR_SECTOR_SIZE 4096
#define TR_MAGIC 0x31585254  // "TRX1"

#define ADC_USAGE_PAGE 0xFFF80000

#ifndef TECHREMAP_BOARD_ID
#define TECHREMAP_BOARD_ID TECHREMAP_BOARD_PICOW
#endif

// BTstack bd_addr_t is MSB first; the app stores addresses LSB first (Zephyr style).
static void bd_to_app(const bd_addr_t in, uint8_t out[6]) {
    for (int i = 0; i < 6; i++) {
        out[i] = in[5 - i];
    }
}

static void app_to_bd(const uint8_t in[6], bd_addr_t out) {
    for (int i = 0; i < 6; i++) {
        out[i] = in[5 - i];
    }
}

// ── persisted names (addr LSB-first in flash / app) ─────────────────────────

struct __attribute__((packed)) name_persist_t {
    uint8_t used;
    uint8_t addr_type;
    uint8_t addr[6];  // LSB first
    uint8_t custom;
    char name[TECHREMAP_BT_NAME_LEN];
};

struct name_entry_t {
    bool used;
    bool custom;
    uint8_t port;  // fixed device number (hub port 1-15) once it has connected; 0 = none yet
    uint8_t addr_type;
    uint8_t addr[6];  // LSB first
    char name[TECHREMAP_BT_NAME_LEN];
};

static name_entry_t names[TECHREMAP_BT_MAX_NAMES];
static mutex_t names_mutex;
static bool names_mutex_ready = false;
static volatile bool ext_persist_pending = false;

static void names_lock() {
    if (names_mutex_ready) {
        mutex_enter_blocking(&names_mutex);
    }
}

static void names_unlock() {
    if (names_mutex_ready) {
        mutex_exit(&names_mutex);
    }
}

static name_entry_t* find_name_app(uint8_t addr_type, const uint8_t addr[6], bool create) {
    for (auto& e : names) {
        if (e.used && (e.addr_type == addr_type) && (memcmp(e.addr, addr, 6) == 0)) {
            return &e;
        }
    }
    if (!create) {
        return NULL;
    }
    for (auto& e : names) {
        if (!e.used) {
            memset(&e, 0, sizeof(e));
            e.used = true;
            e.addr_type = addr_type;
            memcpy(e.addr, addr, 6);
            return &e;
        }
    }
    return NULL;
}

static void forget_name_app(uint8_t addr_type, const uint8_t addr[6]) {
    names_lock();
    name_entry_t* e = find_name_app(addr_type, addr, false);
    if (e != NULL) {
        e->used = false;
    }
    names_unlock();
}

void techremap_bt_device_named(const bd_addr_t addr, uint8_t addr_type, const char* name, size_t len) {
    if ((name == NULL) || (len == 0)) {
        return;
    }
    if (len > TECHREMAP_BT_NAME_LEN) {
        len = TECHREMAP_BT_NAME_LEN;
        if (name[len - 1] & 0x80) {
            while ((len > 0) && ((name[len - 1] & 0xC0) == 0x80)) {
                len--;
            }
            if (len > 0) {
                len--;
            }
        }
    }
    if (len == 0) {
        return;
    }
    char buf[TECHREMAP_BT_NAME_LEN] = {};
    memcpy(buf, name, len);
    uint8_t app_addr[6];
    bd_to_app(addr, app_addr);
    names_lock();
    name_entry_t* e = find_name_app(addr_type, app_addr, true);
    if ((e != NULL) && !e->custom && memcmp(e->name, buf, sizeof(buf))) {
        memcpy(e->name, buf, sizeof(buf));
        ext_persist_pending = true;
    }
    names_unlock();
}

// A device keeps the same number (the hub port the remapper sees) every time it
// connects, whatever the order: mappings for "device 1" stay with that device.
// The number is given on its first connection (the lowest free one) and is
// stored with its name; forgetting the device frees it.
uint8_t techremap_bt_device_port(const bd_addr_t addr, uint8_t addr_type, uint8_t fallback) {
    uint8_t app_addr[6];
    bd_to_app(addr, app_addr);
    uint8_t port = fallback;
    names_lock();
    name_entry_t* e = find_name_app(addr_type, app_addr, false);
    if ((e == NULL) && (addr_type <= 3)) {
        e = find_name_app((uint8_t) (addr_type ^ 2), app_addr, false);  // identity vs. public/random type
    }
    if (e == NULL) {
        e = find_name_app(addr_type, app_addr, true);
    }
    if (e != NULL) {
        if (e->port == 0) {
            uint32_t taken = 0;
            for (auto const& o : names) {
                if (o.used && o.port) {
                    taken |= 1u << o.port;
                }
            }
            for (uint8_t p = 1; p <= TECHREMAP_BT_MAX_PORT; p++) {
                if (!(taken & (1u << p))) {
                    e->port = p;
                    ext_persist_pending = true;
                    break;
                }
            }
        }
        if (e->port) {
            port = e->port;
        }
    }
    names_unlock();
    return port;
}

void techremap_bt_bonds_cleared() {
    names_lock();
    for (auto& e : names) {
        e.used = false;
    }
    names_unlock();
    ext_persist_pending = true;
}

bool techremap_bt_persist_pending() {
    return ext_persist_pending;
}

// ── LED / pin names / analog in the TechRemap flash sector ──────────────────

struct __attribute__((packed)) tr_persist_t {
    uint32_t magic;
    uint8_t version;
    tr_led_t led;
    char pin_names[TECHREMAP_NPINS][TECHREMAP_PIN_NAME_LEN];
    uint32_t analog_mask;
    name_persist_t names[TECHREMAP_BT_MAX_NAMES];
    // Added after names so older sectors (zeros here) still load: 0 = no number yet.
    uint8_t name_ports[TECHREMAP_BT_MAX_NAMES];
};

static tr_led_t led = {
    .brightness = 64,
    .strip_pin = TECHREMAP_NO_PIN,
    .strip_count = 0,
    .strip_order = 0,
    .layer_colors = { 0x000000FF, 0x0000FF00, 0x00FF0000, 0x00FFFF00 },
};
static char pin_names[TECHREMAP_NPINS][TECHREMAP_PIN_NAME_LEN] = {};
static uint32_t board_pins = 0;
static uint8_t active_strip_pin = TECHREMAP_NO_PIN;
static uint8_t requested_pin = 0;
static uint32_t analog_mask = 0;
static volatile bool analog_pending = true;

static void apply_led() {
    if (led.strip_count > TECHREMAP_MAX_STRIP_LEDS) {
        led.strip_count = TECHREMAP_MAX_STRIP_LEDS;
    }
    memcpy(layer_colors, led.layer_colors, sizeof(layer_colors));
    led_brightness = led.brightness;
    led_strip_count = led.strip_count;
    led_strip_order = led.strip_order;
    ws2812_led_invalidate();
}

static void load_from_sector(const uint8_t* flash_sector) {
    const tr_persist_t* stored = (const tr_persist_t*) flash_sector;
    uint32_t stored_crc;
    memcpy(&stored_crc, flash_sector + TR_SECTOR_SIZE - 4, 4);
    if ((stored->magic == TR_MAGIC) && (stored->version == TECHREMAP_EXT_VERSION) &&
        (crc32(flash_sector, TR_SECTOR_SIZE - 4) == stored_crc)) {
        led = stored->led;
        memcpy(pin_names, stored->pin_names, sizeof(pin_names));
        analog_mask = stored->analog_mask;
        for (int i = 0; i < TECHREMAP_BT_MAX_NAMES; i++) {
            if (stored->names[i].used) {
                names[i].used = true;
                names[i].custom = stored->names[i].custom != 0;
                names[i].addr_type = stored->names[i].addr_type;
                memcpy(names[i].addr, stored->names[i].addr, 6);
                memcpy(names[i].name, stored->names[i].name, TECHREMAP_BT_NAME_LEN);
                names[i].port = (stored->name_ports[i] <= TECHREMAP_BT_MAX_PORT) ? stored->name_ports[i] : 0;
            }
        }
    }
    apply_led();
}

void techremap_ext_load(const uint8_t* flash_sector, uint32_t board_pins_mask) {
    board_pins = board_pins_mask;
    load_from_sector(flash_sector);
    if ((led.strip_count > 0) && (led.strip_pin < TECHREMAP_NPINS) && (board_pins & (1u << led.strip_pin)) &&
        ws2812_strip_supported()) {
        active_strip_pin = led.strip_pin;
    }
}

uint32_t techremap_ext_reserved_pins() {
    return (active_strip_pin == TECHREMAP_NO_PIN) ? 0 : (1u << active_strip_pin);
}

uint8_t techremap_ext_strip_pin() {
    return active_strip_pin;
}

void techremap_ext_persist() {
    static uint8_t buffer[TR_SECTOR_SIZE];
    memset(buffer, 0, sizeof(buffer));
    tr_persist_t* out = (tr_persist_t*) buffer;
    out->magic = TR_MAGIC;
    out->version = TECHREMAP_EXT_VERSION;
    out->led = led;
    memcpy(out->pin_names, pin_names, sizeof(pin_names));
    out->analog_mask = analog_mask;
    names_lock();
    for (int i = 0; i < TECHREMAP_BT_MAX_NAMES; i++) {
        if (names[i].used) {
            out->names[i].used = 1;
            out->names[i].addr_type = names[i].addr_type;
            memcpy(out->names[i].addr, names[i].addr, 6);
            out->names[i].custom = names[i].custom ? 1 : 0;
            memcpy(out->names[i].name, names[i].name, TECHREMAP_BT_NAME_LEN);
            out->name_ports[i] = names[i].port;
        }
    }
    names_unlock();
    uint32_t crc = crc32(buffer, TR_SECTOR_SIZE - 4);
    memcpy(buffer + TR_SECTOR_SIZE - 4, &crc, 4);
    if (memcmp(buffer, techremap_ext_flash(), TR_SECTOR_SIZE) != 0) {
        techremap_ext_write_flash(buffer);
    }
    ext_persist_pending = false;
}

void techremap_bt_persist() {
    techremap_ext_persist();
}

// ── device list (link keys + live HID slots) ────────────────────────────────

struct list_entry_t {
    uint8_t addr_type;
    uint8_t addr[6];  // LSB first
    uint8_t flags;
};

static list_entry_t list[TECHREMAP_BT_MAX_NAMES + MAX_NR_HID_HOST_CONNECTIONS];
static uint8_t list_count = 0;
static uint8_t requested_index = 0;

static list_entry_t* list_find(uint8_t addr_type, const uint8_t addr[6]) {
    for (int i = 0; i < list_count; i++) {
        if ((list[i].addr_type == addr_type) && (memcmp(list[i].addr, addr, 6) == 0)) {
            return &list[i];
        }
    }
    return NULL;
}

static void list_add_conn(const bd_addr_t addr, uint8_t addr_type, bool hid_ready, void* /*ctx*/) {
    if ((addr[0] | addr[1] | addr[2] | addr[3] | addr[4] | addr[5]) == 0) {
        return;
    }
    uint8_t app_addr[6];
    bd_to_app(addr, app_addr);
    list_entry_t* e = list_find(addr_type, app_addr);
    if ((e == NULL) && (list_count < (uint8_t) (sizeof(list) / sizeof(list[0])))) {
        e = &list[list_count++];
        e->addr_type = addr_type;
        memcpy(e->addr, app_addr, 6);
        e->flags = 0;
    }
    if (e != NULL) {
        e->flags |= TECHREMAP_BT_CONNECTED;
        if (hid_ready) {
            e->flags |= TECHREMAP_BT_READY;
        }
    }
}

static void build_list() {
    list_count = 0;
    btstack_link_key_iterator_t it;
    if (gap_link_key_iterator_init(&it)) {
        bd_addr_t addr;
        link_key_t link_key;
        link_key_type_t type;
        while (gap_link_key_iterator_get_next(&it, addr, link_key, &type)) {
            if (list_count >= (uint8_t) (sizeof(list) / sizeof(list[0]))) {
                break;
            }
            uint8_t app_addr[6];
            bd_to_app(addr, app_addr);
            list[list_count].addr_type = TECHREMAP_BT_ADDR_TYPE_BREDR;
            memcpy(list[list_count].addr, app_addr, 6);
            list[list_count].flags = TECHREMAP_BT_PAIRED;
            list_count++;
        }
        gap_link_key_iterator_done(&it);
    }
    int nle = le_device_db_max_count();
    for (int i = 0; i < nle; i++) {
        if (list_count >= (uint8_t) (sizeof(list) / sizeof(list[0]))) {
            break;
        }
        int at = BD_ADDR_TYPE_UNKNOWN;
        bd_addr_t addr;
        sm_key_t irk;
        le_device_db_info(i, &at, addr, irk);
        if ((at == BD_ADDR_TYPE_UNKNOWN) ||
            ((addr[0] | addr[1] | addr[2] | addr[3] | addr[4] | addr[5]) == 0)) {
            continue;
        }
        uint8_t app_addr[6];
        bd_to_app(addr, app_addr);
        if (list_find((uint8_t) at, app_addr) != NULL) {
            continue;
        }
        list[list_count].addr_type = (uint8_t) at;
        memcpy(list[list_count].addr, app_addr, 6);
        list[list_count].flags = TECHREMAP_BT_PAIRED;
        list_count++;
    }
    techremap_bt_foreach_connected(list_add_conn, NULL);
}

static void fill_device(uint8_t index, tr_bt_device_t* out) {
    memset(out, 0, sizeof(*out));
    out->index = index;
    out->count = list_count;
    if (index >= list_count) {
        return;
    }
    const list_entry_t* e = &list[index];
    out->flags = e->flags & 0x0F;
    out->addr_type = e->addr_type;
    memcpy(out->addr, e->addr, 6);
    names_lock();
    const name_entry_t* n = find_name_app(e->addr_type, e->addr, false);
    // A name learned from an advert may be stored under the identity type (2/3)
    // while the bond uses 0/1 for the same address.
    if ((n == NULL) && (e->addr_type <= 3)) {
        n = find_name_app((uint8_t) (e->addr_type ^ 2), e->addr, false);
    }
    if (n != NULL) {
        memcpy(out->name, n->name, sizeof(out->name));
        out->flags |= (uint8_t) (n->port << TECHREMAP_BT_PORT_SHIFT);
    }
    names_unlock();
}

// ── GPIO / analog on Pico 2 W (pin number == GPIO number) ───────────────────
//
// Usable GPIOs come from board_pins (gpio_valid_pins_mask). UART GP0/GP1 and
// the pairing button GP15 are already excluded by main. Analog: GP26-28.

static uint32_t gpio_out_mask_ = 0;
static uint32_t gpio_out_requested = 0;
static volatile bool gpio_dir_pending = true;
static uint32_t gpio_prev = 0;
static uint64_t gpio_last_change[32] = {};
static uint32_t gpio_out_shown = 0;
static bool gpio_out_valid = false;

static uint32_t gpio_board_mask() {
    return board_pins;
}

static uint32_t analog_capable_mask() {
    // GP26, GP27, GP28 on Pico 2 W
    return ((1u << 26) | (1u << 27) | (1u << 28)) & board_pins;
}

void techremap_bt_gpio_masks(uint32_t in_mask, uint32_t out_mask) {
    gpio_out_requested = out_mask & ~in_mask;
    gpio_out_mask_ = gpio_out_requested & gpio_board_mask() & ~analog_mask;
    gpio_dir_pending = true;
}

static bool adc_inited = false;
static uint8_t adc_channels_mask = 0;  // bit i = ADC input i (0=GP26…)
static int32_t adc_value[3] = {};
static bool adc_fresh = true;

static void analog_apply() {
    adc_channels_mask = 0;
    uint32_t capable = analog_capable_mask() & analog_mask;
    if (capable == 0) {
        return;
    }
    if (!adc_inited) {
        adc_init();
        adc_inited = true;
    }
    for (int gpio = 26; gpio <= 28; gpio++) {
        if (!(capable & (1u << gpio))) {
            continue;
        }
        adc_gpio_init(gpio);
        adc_channels_mask |= (uint8_t) (1u << (gpio - 26));
    }
    adc_fresh = true;
}

static void analog_read() {
    if (adc_channels_mask == 0) {
        return;
    }
    for (int ch = 0; ch < 3; ch++) {
        if (!(adc_channels_mask & (1u << ch))) {
            continue;
        }
        adc_select_input(ch);
        int32_t v = adc_read();
        v = (v < 0) ? 0 : (v > 4095) ? 4095 : v;
        int32_t prev = adc_value[ch];
        int32_t smooth = adc_fresh ? v : (prev * 3 + v + 2) / 4;
        adc_value[ch] = smooth;
        uint32_t pin = 26 + ch;
        uint32_t usage = ADC_USAGE_PAGE | pin;
        set_input_state(usage, smooth, smooth >> 4);
        if (monitor_enabled && (adc_fresh || (smooth != prev))) {
            monitor_usage(usage, smooth, 0);
        }
    }
    adc_fresh = false;
}

static void gpio_apply_dir() {
    for (uint8_t i = 0; i < 32; i++) {
        uint32_t bit = 1u << i;
        if (!(board_pins & bit)) {
            continue;
        }
        if (analog_mask & bit) {
            // ADC owns the pin; leave as input without pull
            gpio_set_function(i, GPIO_FUNC_NULL);
            gpio_disable_pulls(i);
            continue;
        }
        gpio_init(i);
        if (gpio_out_mask_ & bit) {
            if (gpio_output_mode == 1) {
                gpio_set_dir(i, GPIO_IN);
            } else {
                gpio_set_dir(i, GPIO_OUT);
                gpio_put(i, 0);
            }
        } else {
            gpio_set_dir(i, GPIO_IN);
            gpio_pull_up(i);
        }
    }
    gpio_out_valid = false;
}

void techremap_bt_gpio_read() {
    if (analog_pending) {
        analog_pending = false;
        gpio_out_mask_ = gpio_out_requested & gpio_board_mask() & ~analog_mask;
        gpio_dir_pending = true;
        analog_apply();
    }
    if (gpio_dir_pending) {
        gpio_dir_pending = false;
        gpio_apply_dir();
    }
    analog_read();

    uint32_t pressed = 0;
    for (uint8_t i = 0; i < 32; i++) {
        uint32_t bit = 1u << i;
        if (!(board_pins & bit) || (gpio_out_mask_ & bit) || (analog_mask & bit)) {
            continue;
        }
        if (!gpio_get(i)) {
            pressed |= bit;  // active low to GND
        }
    }
    uint32_t changed = pressed ^ gpio_prev;
    if (changed == 0) {
        return;
    }
    uint64_t now = get_time();
    for (uint8_t i = 0; i < 32; i++) {
        uint32_t bit = 1u << i;
        if (!(changed & bit)) {
            continue;
        }
        if (gpio_last_change[i] + gpio_debounce_time <= now) {
            int32_t state = (pressed & bit) ? 1 : 0;
            set_input_state(GPIO_USAGE_PAGE | i, state, state);
            if (monitor_enabled) {
                monitor_usage(GPIO_USAGE_PAGE | i, state, 0);
            }
            gpio_last_change[i] = now;
            gpio_prev ^= bit;
        }
    }
}

void techremap_bt_gpio_write() {
    if (suspended) {
        return;
    }
    uint32_t value = (gpio_out_state[0] | (gpio_out_state[1] << 8) | (gpio_out_state[2] << 16) |
                      ((uint32_t) gpio_out_state[3] << 24)) &
                     gpio_out_mask_;
    memset(gpio_out_state, 0, sizeof(gpio_out_state));
    if (gpio_out_valid && (value == gpio_out_shown)) {
        return;
    }
    for (uint8_t i = 0; i < 32; i++) {
        uint32_t bit = 1u << i;
        if (!(gpio_out_mask_ & bit) || (gpio_out_valid && !((value ^ gpio_out_shown) & bit))) {
            continue;
        }
        bool on = value & bit;
        if (gpio_output_mode == 1) {
            gpio_set_dir(i, on ? GPIO_OUT : GPIO_IN);
            if (on) {
                gpio_put(i, 0);
            }
        } else {
            gpio_put(i, on ? 1 : 0);
            gpio_set_dir(i, GPIO_OUT);
        }
    }
    gpio_out_shown = value;
    gpio_out_valid = true;
}

// ── config command hooks ────────────────────────────────────────────────────

bool techremap_ext_handle_set(const set_feature_t* request) {
    switch (request->command) {
        case ConfigCommand::TR_GET_INFO:
        case ConfigCommand::TR_GET_LED:
        case ConfigCommand::TR_BT_GET_STATS:
            return true;
        case ConfigCommand::TR_SET_LED:
            memcpy(&led, request->data, sizeof(led));
            apply_led();
            return true;
        case ConfigCommand::TR_SET_PIN_NAME: {
            const tr_pin_name_t* in = (const tr_pin_name_t*) request->data;
            if (in->pin < TECHREMAP_NPINS) {
                memcpy(pin_names[in->pin], in->name, TECHREMAP_PIN_NAME_LEN);
            }
            return true;
        }
        case ConfigCommand::TR_GET_PIN_NAME:
            requested_pin = ((const get_indexed_t*) request->data)->requested_index;
            return true;
        case ConfigCommand::TR_GET_ANALOG:
            return true;
        case ConfigCommand::TR_SET_ANALOG:
            analog_mask = ((const tr_analog_t*) request->data)->analog_mask & analog_capable_mask();
            analog_pending = true;
            return true;
        case ConfigCommand::TR_BT_GET_DEVICE:
            requested_index = ((const get_indexed_t*) request->data)->requested_index;
            if (requested_index == 0) {
                build_list();
            }
            return true;
        case ConfigCommand::TR_BT_SET_NAME: {
            const tr_bt_set_name_t* in = (const tr_bt_set_name_t*) request->data;
            names_lock();
            name_entry_t* e = find_name_app(in->addr_type, in->addr, true);
            if (e != NULL) {
                memcpy(e->name, in->name, sizeof(e->name));
                e->custom = (in->name[0] != 0);
                ext_persist_pending = true;
            }
            names_unlock();
            return true;
        }
        case ConfigCommand::TR_BT_FORGET: {
            const tr_bt_forget_t* in = (const tr_bt_forget_t*) request->data;
            bd_addr_t bd;
            app_to_bd(in->addr, bd);
            bool zero = ((bd[0] | bd[1] | bd[2] | bd[3] | bd[4] | bd[5]) == 0);
            // 00:00:00:00:00:00 is an empty database slot. gap_delete_bonding
            // does not match it, so the row came back on the next refresh.
            if (zero || (in->addr_type == BD_ADDR_TYPE_UNKNOWN)) {
                bt_hid_host_drop_invalid_bonds();
            } else if (in->addr_type == TECHREMAP_BT_ADDR_TYPE_BREDR) {
                gap_drop_link_key_for_bd_addr(bd);
            } else {
                gap_delete_bonding((bd_addr_type_t) in->addr_type, bd);
                if (in->addr_type <= 3) {
                    gap_delete_bonding((bd_addr_type_t) (in->addr_type & 1), bd);
                    gap_delete_bonding((bd_addr_type_t) ((in->addr_type & 1) | 2), bd);
                }
            }
            techremap_bt_disconnect_addr(bd);
            forget_name_app(in->addr_type, in->addr);
            techremap_bt_rescan();
            return true;
        }
        default:
            return false;
    }
}

bool techremap_ext_handle_get(ConfigCommand command, uint8_t* reply) {
    switch (command) {
        case ConfigCommand::TR_GET_INFO: {
            tr_info_t* info = (tr_info_t*) reply;
            info->ext_version = TECHREMAP_EXT_VERSION;
            info->board = TECHREMAP_BOARD_ID;
            info->nlayers = 4;
            info->onboard_led_pin = TECHREMAP_NO_PIN;  // status LED is CYW43, not WS2812
            info->board_pins_mask = gpio_board_mask();
            info->usable_pins_mask = gpio_board_mask() & ~techremap_ext_reserved_pins();
            info->max_strip_leds = ws2812_strip_supported() ? TECHREMAP_MAX_STRIP_LEDS : 0;
            info->pin_name_len = TECHREMAP_PIN_NAME_LEN;
            info->active_strip_pin = active_strip_pin;
            return true;
        }
        case ConfigCommand::TR_GET_LED:
            memcpy(reply, &led, sizeof(led));
            return true;
        case ConfigCommand::TR_GET_PIN_NAME: {
            tr_pin_name_t* out = (tr_pin_name_t*) reply;
            out->pin = requested_pin;
            if (requested_pin < TECHREMAP_NPINS) {
                memcpy(out->name, pin_names[requested_pin], TECHREMAP_PIN_NAME_LEN);
            }
            return true;
        }
        case ConfigCommand::TR_BT_GET_DEVICE:
            fill_device(requested_index, (tr_bt_device_t*) reply);
            return true;
        case ConfigCommand::TR_GET_ANALOG: {
            tr_analog_t* out = (tr_analog_t*) reply;
            out->analog_mask = analog_mask;
            out->capable_mask = analog_capable_mask();
            return true;
        }
        case ConfigCommand::TR_BT_GET_STATS: {
            bt_radio_stats_t stats;
            bt_hid_host_get_stats(&stats);
            memcpy(reply, &stats, sizeof(stats));
            return true;
        }
        case ConfigCommand::TR_BT_FORGET:
        case ConfigCommand::TR_BT_SET_NAME:
        case ConfigCommand::TR_SET_ANALOG:
            return true;
        default:
            return false;
    }
}

void techremap_bt_init(void) {
    mutex_init(&names_mutex);
    names_mutex_ready = true;
    // Flash sector load happens via techremap_ext_load from main once the
    // GPIO mask is known (same order as the RP2040 TechRemap build).
}

void techremap_bt_start(void) {
    if (techremap_ext_strip_pin() != TECHREMAP_NO_PIN) {
        ws2812_strip_init(techremap_ext_strip_pin());
    }
}
