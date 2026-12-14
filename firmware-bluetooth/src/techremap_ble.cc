// TechRemap config commands for the Bluetooth firmware: the board info, the
// list of paired devices (with the names they report) and forgetting one,
// and the layer colour on the board's RGB LED (where the board has one).
// and switches / outputs on the board's GPIO pins.

#include "techremap_ble.h"

#include <stdio.h>
#include <string.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/adc.h>
#include <hal/nrf_saadc.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>

#include "globals.h"
#include "platform.h"
#include "remapper.h"
#include "techremap_ext.h"

LOG_MODULE_REGISTER(techremap, LOG_LEVEL_INF);

#ifndef TECHREMAP_BOARD_ID
#define TECHREMAP_BOARD_ID TECHREMAP_BOARD_UNKNOWN
#endif

// ── device names, remembered per address in the settings store ──────────────

struct name_entry_t {
    bool used;
    bool dirty;
    bool custom;  // typed in the app; the device's own name doesn't replace it
    bt_addr_le_t addr;
    char name[TECHREMAP_BT_NAME_LEN];
};

// stored value: the name, then one byte: 1 = custom
struct name_value_t {
    char name[TECHREMAP_BT_NAME_LEN];
    uint8_t custom;
};

static name_entry_t names[CONFIG_BT_MAX_PAIRED];
static K_MUTEX_DEFINE(names_mutex);

// "trname/<type><6 address bytes>" in hex, e.g. "trname/01c3a2..."
static void addr_key(const bt_addr_le_t* addr, char* out, size_t len) {
    snprintf(out, len, "trname/%02x%02x%02x%02x%02x%02x%02x", addr->type,
        addr->a.val[5], addr->a.val[4], addr->a.val[3], addr->a.val[2], addr->a.val[1], addr->a.val[0]);
}

static bool parse_key(const char* key, bt_addr_le_t* addr) {
    unsigned int b[7];
    if ((strlen(key) != 14) ||
        (sscanf(key, "%2x%2x%2x%2x%2x%2x%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6]) != 7)) {
        return false;
    }
    addr->type = b[0];
    for (int i = 0; i < 6; i++) {
        addr->a.val[5 - i] = b[1 + i];
    }
    return true;
}

// Caller holds names_mutex.
static name_entry_t* find_name(const bt_addr_le_t* addr, bool create) {
    for (auto& e : names) {
        if (e.used && bt_addr_le_eq(&e.addr, addr)) {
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
            bt_addr_le_copy(&e.addr, addr);
            return &e;
        }
    }
    return NULL;  // full; the name just isn't remembered
}

static int names_settings_set(const char* key, size_t len, settings_read_cb read_cb, void* cb_arg) {
    bt_addr_le_t addr;
    if (!parse_key(key, &addr)) {
        return -EINVAL;
    }
    name_value_t v = {};
    int n = read_cb(cb_arg, &v, MIN(len, sizeof(v)));
    if (n < 0) {
        return n;
    }
    k_mutex_lock(&names_mutex, K_FOREVER);
    name_entry_t* e = find_name(&addr, true);
    if (e != NULL) {
        memcpy(e->name, v.name, sizeof(e->name));
        e->custom = (v.custom == 1);
    }
    k_mutex_unlock(&names_mutex);
    return 0;
}

static struct settings_handler names_settings = {
    .name = "trname",
    .h_set = names_settings_set,
};

// Writing flash from the Bluetooth thread is a bad idea; do it from the work queue.
static void save_names_work_fn(struct k_work* work) {
    char key[32];
    k_mutex_lock(&names_mutex, K_FOREVER);
    for (auto& e : names) {
        if (e.used && e.dirty) {
            e.dirty = false;
            addr_key(&e.addr, key, sizeof(key));
            name_value_t v = {};
            memcpy(v.name, e.name, sizeof(v.name));
            v.custom = e.custom ? 1 : 0;
            settings_save_one(key, &v, sizeof(v));
        }
    }
    k_mutex_unlock(&names_mutex);
}
static K_WORK_DEFINE(save_names_work, save_names_work_fn);

static void forget_name(const bt_addr_le_t* addr) {
    char key[32];
    k_mutex_lock(&names_mutex, K_FOREVER);
    name_entry_t* e = find_name(addr, false);
    if (e != NULL) {
        e->used = false;
    }
    k_mutex_unlock(&names_mutex);
    addr_key(addr, key, sizeof(key));
    settings_delete(key);
}

// ── reading the GAP Device Name characteristic after connecting ─────────────

struct name_read_t {
    struct bt_gatt_read_params params;
    struct bt_uuid_16 uuid;
    bt_addr_le_t addr;
    bool pending;
    bool done;
    uint8_t attempts;
};
static name_read_t name_reads[CONFIG_BT_MAX_CONN];

// Remember a name the device reports about itself (unless one was typed in the app).
static void device_named(const bt_addr_le_t* addr, const char* name, size_t len) {
    if (len > TECHREMAP_BT_NAME_LEN) {
        len = TECHREMAP_BT_NAME_LEN;
        // don't cut a UTF-8 character in half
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
    k_mutex_lock(&names_mutex, K_FOREVER);
    name_entry_t* e = find_name(addr, true);
    if ((e != NULL) && !e->custom && memcmp(e->name, buf, sizeof(buf))) {
        memcpy(e->name, buf, sizeof(buf));
        e->dirty = true;
        k_work_submit(&save_names_work);
    }
    k_mutex_unlock(&names_mutex);
}

static void name_retry_work_fn(struct k_work* work);
static K_WORK_DELAYABLE_DEFINE(name_retry_work, name_retry_work_fn);

static uint8_t name_read_cb(struct bt_conn* conn, uint8_t err, struct bt_gatt_read_params* params, const void* data, uint16_t length) {
    name_read_t* r = CONTAINER_OF(params, name_read_t, params);
    r->pending = false;
    if (err || (data == NULL)) {
        LOG_INF("device name read: err %u", err);
        return BT_GATT_ITER_STOP;
    }
    // The name is a single attribute: take it and stop. (Asking for more makes
    // the device answer "attribute not found", which arrives here as an error.)
    r->done = true;
    device_named(&r->addr, (const char*) data, length);
    return BT_GATT_ITER_STOP;
}

static void start_name_read(struct bt_conn* conn) {
    name_read_t* r = &name_reads[bt_conn_index(conn)];
    if (r->pending || r->done) {
        return;
    }
    bt_addr_le_copy(&r->addr, bt_conn_get_dst(conn));
    r->uuid = (struct bt_uuid_16) BT_UUID_INIT_16(BT_UUID_GAP_DEVICE_NAME_VAL);
    memset(&r->params, 0, sizeof(r->params));
    r->params.func = name_read_cb;
    r->params.handle_count = 0;
    r->params.by_uuid.start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE;
    r->params.by_uuid.end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE;
    r->params.by_uuid.uuid = &r->uuid.uuid;
    r->attempts++;
    if (bt_gatt_read(conn, &r->params) == 0) {
        r->pending = true;
    }
}

// Right after connecting the device is busy answering the HID setup; try again
// a few times until the name came in.
static void name_retry_cb(struct bt_conn* conn, void* data) {
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) || (info.state != BT_CONN_STATE_CONNECTED)) {
        return;
    }
    name_read_t* r = &name_reads[bt_conn_index(conn)];
    if (!r->done && !r->pending && (r->attempts < 5)) {
        start_name_read(conn);
        *(bool*) data = true;
    }
}

static void name_retry_work_fn(struct k_work* work) {
    bool again = false;
    bt_conn_foreach(BT_CONN_TYPE_LE, name_retry_cb, &again);
    if (again) {
        k_work_reschedule(&name_retry_work, K_SECONDS(2));
    }
}

void techremap_ble_connected(struct bt_conn* conn) {
    name_read_t* r = &name_reads[bt_conn_index(conn)];
    memset(r, 0, sizeof(*r));
    start_name_read(conn);
    k_work_reschedule(&name_retry_work, K_SECONDS(2));
}

// While looking for new devices: take the name a device sends in its advertisement.
void techremap_ble_advertised(const bt_addr_le_t* addr, const struct net_buf_simple* ad) {
    const uint8_t* p = ad->data;
    size_t left = ad->len;
    const uint8_t* shortened = NULL;
    size_t shortened_len = 0;
    while (left >= 2) {
        uint8_t field_len = p[0];
        if ((field_len == 0) || (field_len + 1u > left)) {
            break;
        }
        uint8_t type = p[1];
        if (type == BT_DATA_NAME_COMPLETE) {
            device_named(addr, (const char*) p + 2, field_len - 1);
            return;
        }
        if (type == BT_DATA_NAME_SHORTENED) {
            shortened = p + 2;
            shortened_len = field_len - 1;
        }
        p += field_len + 1;
        left -= field_len + 1;
    }
    if (shortened != NULL) {
        device_named(addr, (const char*) shortened, shortened_len);
    }
}

void techremap_ble_bonds_cleared() {
    char key[32];
    k_mutex_lock(&names_mutex, K_FOREVER);
    for (auto& e : names) {
        if (e.used) {
            e.used = false;
            addr_key(&e.addr, key, sizeof(key));
            settings_delete(key);
        }
    }
    k_mutex_unlock(&names_mutex);
}

// ── the device list ─────────────────────────────────────────────────────────

struct list_entry_t {
    bt_addr_le_t addr;
    uint8_t flags;
};

static list_entry_t list[CONFIG_BT_MAX_PAIRED + CONFIG_BT_MAX_CONN];
static uint8_t list_count = 0;
static uint8_t requested_index = 0;

static list_entry_t* list_find(const bt_addr_le_t* addr) {
    for (int i = 0; i < list_count; i++) {
        if (bt_addr_le_eq(&list[i].addr, addr)) {
            return &list[i];
        }
    }
    return NULL;
}

static void list_bond_cb(const struct bt_bond_info* info, void* user_data) {
    if (list_count < ARRAY_SIZE(list)) {
        bt_addr_le_copy(&list[list_count].addr, &info->addr);
        list[list_count].flags = TECHREMAP_BT_PAIRED;
        list_count++;
    }
}

static void list_conn_cb(struct bt_conn* conn, void* user_data) {
    struct bt_conn_info info;
    if (bt_conn_get_info(conn, &info) || (info.state != BT_CONN_STATE_CONNECTED)) {
        return;
    }
    const bt_addr_le_t* addr = bt_conn_get_dst(conn);
    list_entry_t* e = list_find(addr);
    if ((e == NULL) && (list_count < ARRAY_SIZE(list))) {
        e = &list[list_count++];
        bt_addr_le_copy(&e->addr, addr);
        e->flags = 0;
    }
    if (e != NULL) {
        e->flags |= TECHREMAP_BT_CONNECTED;
        if (techremap_ble_hid_ready(conn)) {
            e->flags |= TECHREMAP_BT_READY;
        }
    }
}

static void build_list() {
    list_count = 0;
    bt_foreach_bond(BT_ID_DEFAULT, list_bond_cb, NULL);
    bt_conn_foreach(BT_CONN_TYPE_LE, list_conn_cb, NULL);
}

static void fill_device(uint8_t index, tr_bt_device_t* out) {
    memset(out, 0, sizeof(*out));
    out->index = index;
    out->count = list_count;
    if (index >= list_count) {
        return;
    }
    const list_entry_t* e = &list[index];
    out->flags = e->flags;
    out->addr_type = e->addr.type;
    memcpy(out->addr, e->addr.a.val, 6);
    k_mutex_lock(&names_mutex, K_FOREVER);
    const name_entry_t* n = find_name(&e->addr, false);
    if (n != NULL) {
        memcpy(out->name, n->name, sizeof(out->name));
    }
    k_mutex_unlock(&names_mutex);
}

// ── LED settings and pin names, stored in the settings store ────────────────

static tr_led_t led = {
    .brightness = 64,
    .strip_pin = TECHREMAP_NO_PIN,
    .strip_count = 0,
    .strip_order = 0,
    .layer_colors = { 0x000000FF, 0x0000FF00, 0x00FF0000, 0x00FFFF00 },
};
static char pin_names[TECHREMAP_NPINS][TECHREMAP_PIN_NAME_LEN] = {};
static uint8_t requested_pin = 0;
static tr_led_t saved_led;
static char saved_pin_names[TECHREMAP_NPINS][TECHREMAP_PIN_NAME_LEN];
static uint32_t analog_mask = 0;       // pins read as analog inputs (by pin number)
static uint32_t saved_analog_mask = 0;
static volatile bool analog_pending = true;

static int ext_settings_set(const char* key, size_t len, settings_read_cb read_cb, void* cb_arg) {
    if (!strcmp(key, "led") && (len == sizeof(led))) {
        tr_led_t tmp;
        if (read_cb(cb_arg, &tmp, sizeof(tmp)) == sizeof(tmp)) {
            led = tmp;
        }
    } else if (!strcmp(key, "pins") && (len == sizeof(pin_names))) {
        read_cb(cb_arg, pin_names, sizeof(pin_names));
    } else if (!strcmp(key, "analog") && (len == sizeof(analog_mask))) {
        read_cb(cb_arg, &analog_mask, sizeof(analog_mask));
        saved_analog_mask = analog_mask;
        analog_pending = true;
    }
    memcpy(&saved_led, &led, sizeof(led));
    memcpy(saved_pin_names, pin_names, sizeof(pin_names));
    return 0;
}

static struct settings_handler ext_settings = {
    .name = "trext",
    .h_set = ext_settings_set,
};

void techremap_ble_persist() {
    if (memcmp(&saved_led, &led, sizeof(led))) {
        if (!settings_save_one("trext/led", &led, sizeof(led))) {
            memcpy(&saved_led, &led, sizeof(led));
        }
    }
    if (memcmp(saved_pin_names, pin_names, sizeof(pin_names))) {
        if (!settings_save_one("trext/pins", pin_names, sizeof(pin_names))) {
            memcpy(saved_pin_names, pin_names, sizeof(pin_names));
        }
    }
    if (saved_analog_mask != analog_mask) {
        if (!settings_save_one("trext/analog", &analog_mask, sizeof(analog_mask))) {
            saved_analog_mask = analog_mask;
        }
    }
}

// ── the RGB LED: layer colour, plus what Bluetooth is doing ─────────────────
//
//   steady layer colour          at least one device connected
//   layer colour, short flash    nothing connected, waiting for paired devices
//     once a second
//   white, blinking fast         looking for a new device to pair

#if DT_NODE_EXISTS(DT_ALIAS(techremap_led_red))
#define TECHREMAP_RGB_LED 1
static const struct pwm_dt_spec rgb[3] = {
    PWM_DT_SPEC_GET(DT_ALIAS(techremap_led_red)),
    PWM_DT_SPEC_GET(DT_ALIAS(techremap_led_green)),
    PWM_DT_SPEC_GET(DT_ALIAS(techremap_led_blue)),
};
static uint32_t rgb_shown = 0xFFFFFFFF;

static void count_cb(struct bt_conn* conn, void* data) {
    struct bt_conn_info info;
    if (!bt_conn_get_info(conn, &info) && (info.state == BT_CONN_STATE_CONNECTED)) {
        (*(int*) data)++;
    }
}

static uint32_t scale(uint32_t color) {
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        out |= ((((color >> shift) & 0xFF) * led.brightness / 255) << shift);
    }
    return out;
}

static void rgb_work_fn(struct k_work* work);
static K_WORK_DELAYABLE_DEFINE(rgb_work, rgb_work_fn);

static void rgb_work_fn(struct k_work* work) {
    uint8_t mask = get_layer_state_mask();
    int layer = 0;
    for (int i = 0; i < 4; i++) {
        if (mask & (1u << i)) {
            layer = i;
            break;
        }
    }
    int conns = 0;
    bt_conn_foreach(BT_CONN_TYPE_LE, count_cb, &conns);
    uint32_t ms = k_uptime_get_32();
    uint32_t color;
    if (techremap_ble_pairing()) {
        color = ((ms % 500) < 250) ? 0xFFFFFF : 0;
    } else if (conns == 0) {
        color = ((ms % 1000) < 120) ? led.layer_colors[layer] : 0;
    } else {
        color = led.layer_colors[layer];
    }
    color = scale(color);
    if (color != rgb_shown) {
        rgb_shown = color;
        for (int i = 0; i < 3; i++) {
            uint32_t v = (color >> (16 - 8 * i)) & 0xFF;
            pwm_set_pulse_dt(&rgb[i], (uint32_t) ((uint64_t) rgb[i].period * v / 255));
        }
    }
    k_work_reschedule(&rgb_work, K_MSEC(40));
}

bool techremap_ble_rgb_led() {
    return true;
}
#else
bool techremap_ble_rgb_led() {
    return false;
}
#endif

// ── GPIO: switches between a pin and GND, and outputs ───────────────────────
//
// The app and the config talk about pin numbers 0-31 (usage page 0xFFF4); on
// these boards that number is the one printed next to the pad (D1 on the XIAO,
// P0.4 on the MDK dongle), mapped here to the real port and pin.

#define NO_AIN 0xFF
struct board_pin_t {
    uint8_t number;  // what the app shows and the config uses
    uint8_t port;
    uint8_t pin;
    uint8_t ain;     // SAADC input (AIN0-7) if the pin can be read as analog
};

#if TECHREMAP_BOARD_ID == TECHREMAP_BOARD_XIAO_NRF52840
// D0 is the pairing button; D6/D7 are the serial console
static const board_pin_t board_pins_tbl[] = {
    { 1, 0, 3, 1 }, { 2, 0, 28, 4 }, { 3, 0, 29, 5 }, { 4, 0, 4, 2 }, { 5, 0, 5, 3 },
    { 8, 1, 13, NO_AIN }, { 9, 1, 14, NO_AIN }, { 10, 1, 15, NO_AIN },
};
#elif TECHREMAP_BOARD_ID == TECHREMAP_BOARD_MDK_DONGLE
// the twelve edge pads (P0.16 is wired to RESET and P0.18 is the button)
static const board_pin_t board_pins_tbl[] = {
    { 2, 0, 2, 0 }, { 3, 0, 3, 1 }, { 4, 0, 4, 2 }, { 5, 0, 5, 3 },
    { 6, 0, 6, NO_AIN }, { 7, 0, 7, NO_AIN }, { 8, 0, 8, NO_AIN }, { 9, 0, 9, NO_AIN },
    { 10, 0, 10, NO_AIN }, { 19, 0, 19, NO_AIN }, { 20, 0, 20, NO_AIN }, { 21, 0, 21, NO_AIN },
};
#else
#define TECHREMAP_NO_GPIO 1
#endif

#ifndef TECHREMAP_NO_GPIO
static const struct device* const gpio_ports[2] = {
    DEVICE_DT_GET(DT_NODELABEL(gpio0)),
    DEVICE_DT_GET(DT_NODELABEL(gpio1)),
};
static uint32_t gpio_out_mask_ = 0;    // by pin number
static volatile bool gpio_dir_pending = true;
static uint32_t gpio_prev = 0;         // 1 = pressed
static uint64_t gpio_last_change[32] = {};
static uint32_t gpio_out_shown = 0;
static bool gpio_out_valid = false;

static uint32_t gpio_board_mask() {
    uint32_t mask = 0;
    for (auto const& p : board_pins_tbl) {
        mask |= 1u << p.number;
    }
    return mask;
}

static uint32_t analog_capable_mask() {
    uint32_t mask = 0;
    for (auto const& p : board_pins_tbl) {
        if (p.ain != NO_AIN) {
            mask |= 1u << p.number;
        }
    }
    return mask;
}

static uint32_t gpio_out_requested = 0;

void techremap_ble_gpio_masks(uint32_t in_mask, uint32_t out_mask) {
    gpio_out_requested = out_mask & ~in_mask;
    gpio_out_mask_ = gpio_out_requested & gpio_board_mask() & ~analog_mask;
    gpio_dir_pending = true;
}

// ── analog inputs (joystick, potentiometer) on the pins that have an AIN ────
//
// Gain 1/4 against VDD/4 means the full range is 0 V to VDD, so a potentiometer
// between 3V3 and GND reads 0-4095 regardless of the exact supply voltage, the
// same raw 12-bit range as the analog inputs on the RP2040 boards.

#if DT_NODE_HAS_STATUS(DT_NODELABEL(adc), okay) && defined(CONFIG_ADC)
#define TECHREMAP_ANALOG 1
#define ADC_USAGE_PAGE 0xFFF80000
static const struct device* const adc_dev = DEVICE_DT_GET(DT_NODELABEL(adc));
static uint8_t adc_channels = 0;       // SAADC channels in use; channel n reads AINn
static uint8_t adc_pin[8];             // pin number per channel
static int32_t adc_value[8];
static bool adc_calibrate = true;
static bool adc_fresh = true;

static void analog_apply() {
    adc_channels = 0;
    if (!device_is_ready(adc_dev)) {
        return;
    }
    for (auto const& p : board_pins_tbl) {
        if ((p.ain == NO_AIN) || !(analog_mask & (1u << p.number))) {
            continue;
        }
        struct adc_channel_cfg cfg = {};
        cfg.gain = ADC_GAIN_1_4;
        cfg.reference = ADC_REF_VDD_1_4;
        cfg.acquisition_time = ADC_ACQ_TIME(ADC_ACQ_TIME_MICROSECONDS, 10);
        cfg.channel_id = p.ain;
        cfg.input_positive = NRF_SAADC_INPUT_AIN0 + p.ain;
        if (adc_channel_setup(adc_dev, &cfg) == 0) {
            adc_channels |= 1u << p.ain;
            adc_pin[p.ain] = p.number;
        }
    }
    adc_calibrate = true;
    adc_fresh = true;
}

static void analog_read() {
    if (adc_channels == 0) {
        return;
    }
    int16_t buf[8];
    struct adc_sequence seq = {};
    seq.channels = adc_channels;
    seq.buffer = buf;
    seq.buffer_size = sizeof(buf);
    seq.resolution = 12;
    seq.calibrate = adc_calibrate;
    if (adc_read(adc_dev, &seq) != 0) {
        return;
    }
    adc_calibrate = false;
    int k = 0;
    for (int ch = 0; ch < 8; ch++) {
        if (!(adc_channels & (1u << ch))) {
            continue;
        }
        int32_t v = buf[k++];
        v = (v < 0) ? 0 : (v > 4095) ? 4095 : v;
        // a little smoothing takes the jitter out of the lowest bits
        int32_t prev = adc_value[ch];
        int32_t smooth = adc_fresh ? v : (prev * 3 + v + 2) / 4;
        adc_value[ch] = smooth;
        uint32_t usage = ADC_USAGE_PAGE | adc_pin[ch];
        set_input_state(usage, smooth, smooth >> 4);
        if (monitor_enabled && (adc_fresh || (smooth != prev))) {
            monitor_usage(usage, smooth, 0);
        }
    }
    adc_fresh = false;
}
#else
static void analog_apply() {
}
static void analog_read() {
}
#endif

static void gpio_apply_dir() {
    for (auto const& p : board_pins_tbl) {
        if (!device_is_ready(gpio_ports[p.port])) {
            continue;
        }
        if (analog_mask & (1u << p.number)) {
            // the SAADC takes the pin; no pull-up, or the reading would be off
            gpio_pin_configure(gpio_ports[p.port], p.pin, GPIO_DISCONNECTED);
        } else if (gpio_out_mask_ & (1u << p.number)) {
            // outputs start inactive; mode 1 ("open drain"): not driven until active
            gpio_pin_configure(gpio_ports[p.port], p.pin, (gpio_output_mode == 1) ? GPIO_INPUT : GPIO_OUTPUT_LOW);
        } else {
            gpio_pin_configure(gpio_ports[p.port], p.pin, GPIO_INPUT | GPIO_PULL_UP);
        }
    }
    gpio_out_valid = false;
}

void techremap_ble_gpio_read() {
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
    gpio_port_value_t raw[2] = { 0, 0 };
    for (int i = 0; i < 2; i++) {
        if (device_is_ready(gpio_ports[i])) {
            gpio_port_get_raw(gpio_ports[i], &raw[i]);
        }
    }
    uint32_t pressed = 0;
    for (auto const& p : board_pins_tbl) {
        if (!((gpio_out_mask_ | analog_mask) & (1u << p.number)) && !(raw[p.port] & (1u << p.pin))) {
            pressed |= 1u << p.number;  // active low: the switch connects the pin to GND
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

void techremap_ble_gpio_write() {
    uint32_t value = (gpio_out_state[0] | (gpio_out_state[1] << 8) | (gpio_out_state[2] << 16) | ((uint32_t) gpio_out_state[3] << 24)) & gpio_out_mask_;
    memset(gpio_out_state, 0, sizeof(gpio_out_state));
    if (gpio_out_valid && (value == gpio_out_shown)) {
        return;
    }
    for (auto const& p : board_pins_tbl) {
        uint32_t bit = 1u << p.number;
        if (!(gpio_out_mask_ & bit) || (gpio_out_valid && !((value ^ gpio_out_shown) & bit))) {
            continue;
        }
        bool on = value & bit;
        if (gpio_output_mode == 1) {
            // pull the pin to GND while active, let it float otherwise
            gpio_pin_configure(gpio_ports[p.port], p.pin, on ? GPIO_OUTPUT_LOW : GPIO_INPUT);
        } else {
            gpio_pin_set_raw(gpio_ports[p.port], p.pin, on ? 1 : 0);
        }
    }
    gpio_out_shown = value;
    gpio_out_valid = true;
}
#else
static uint32_t gpio_board_mask() {
    return 0;
}
static uint32_t analog_capable_mask() {
    return 0;
}
void techremap_ble_gpio_masks(uint32_t in_mask, uint32_t out_mask) {
}
void techremap_ble_gpio_read() {
}
void techremap_ble_gpio_write() {
}
#endif

// ── config command hooks (called from config.cc) ────────────────────────────

bool techremap_ext_handle_set(const set_feature_t* request) {
    switch (request->command) {
        case ConfigCommand::TR_GET_INFO:
        case ConfigCommand::TR_GET_LED:
            return true;
        case ConfigCommand::TR_SET_LED:
            memcpy(&led, request->data, sizeof(led));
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
                build_list();  // a fresh snapshot each time the app starts reading the list
            }
            return true;
        case ConfigCommand::TR_BT_SET_NAME: {
            const tr_bt_set_name_t* in = (const tr_bt_set_name_t*) request->data;
            bt_addr_le_t addr;
            addr.type = in->addr_type;
            memcpy(addr.a.val, in->addr, 6);
            k_mutex_lock(&names_mutex, K_FOREVER);
            name_entry_t* e = find_name(&addr, true);
            if (e != NULL) {
                memcpy(e->name, in->name, sizeof(e->name));
                // an empty name gives the device its own name back (next time it connects)
                e->custom = (in->name[0] != 0);
                e->dirty = true;
                k_work_submit(&save_names_work);
            }
            k_mutex_unlock(&names_mutex);
            for (auto& r : name_reads) {
                if (bt_addr_le_eq(&r.addr, &addr)) {
                    r.done = false;
                    r.attempts = 0;
                }
            }
            k_work_reschedule(&name_retry_work, K_MSEC(100));
            return true;
        }
        case ConfigCommand::TR_BT_FORGET: {
            const tr_bt_forget_t* in = (const tr_bt_forget_t*) request->data;
            bt_addr_le_t addr;
            addr.type = in->addr_type;
            memcpy(addr.a.val, in->addr, 6);
            bt_unpair(BT_ID_DEFAULT, &addr);  // also disconnects it
            forget_name(&addr);
            techremap_ble_rescan();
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
            info->onboard_led_pin = TECHREMAP_NO_PIN;
            info->board_pins_mask = gpio_board_mask();
            info->usable_pins_mask = gpio_board_mask();
            info->max_strip_leds = 0;
            info->pin_name_len = TECHREMAP_PIN_NAME_LEN;
            info->active_strip_pin = TECHREMAP_NO_PIN;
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
        case ConfigCommand::TR_BT_FORGET:
        case ConfigCommand::TR_BT_SET_NAME:
        case ConfigCommand::TR_SET_ANALOG:
            return true;
        default:
            return false;
    }
}

// ── start-up ──────────────────────────────────────────────────────────────

void techremap_ble_init() {
    settings_register(&names_settings);
    settings_register(&ext_settings);
}

void techremap_ble_start() {
#ifdef TECHREMAP_RGB_LED
    for (int i = 0; i < 3; i++) {
        if (!device_is_ready(rgb[i].dev)) {
            LOG_ERR("PWM for the LED is not ready");
            return;
        }
    }
    k_work_reschedule(&rgb_work, K_NO_WAIT);
#endif
}
