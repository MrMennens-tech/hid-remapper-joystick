// TechRemap / HID Remapper — Pico W / Pico 2 W dual-mode Bluetooth HID host.
//
// Presents as USB device "MT Bluetooth Hub" to the PC; remaps reports from up
// to four classic (BR/EDR) and/or BLE HOGP HID peripherals via BTstack + CYW43439.
//
// Blend of firmware/src/main.cc (USB device / remapper) and BTstack hid_host_demo.
// Classic HID host pairing and reconnect are not yet validated on hardware.
//
// BTstack lives in bt_hid_host.cc so TinyUSB and BTstack HID enums do not clash.

#include <cstring>

#include <bsp/board_api.h>
#include <tusb.h>

#include <hardware/flash.h>
#include <hardware/gpio.h>
#include <hardware/sync.h>
#include <pico/bootrom.h>
#include <pico/cyw43_arch.h>
#include <pico/flash.h>
#include <pico/mutex.h>
#include <pico/stdio.h>
#include <pico/time.h>
#include <pico/unique_id.h>

#include "bt_hid_host.h"
#include "config.h"
#include "crc.h"
#include "globals.h"
#include "our_descriptor.h"
#include "platform.h"
#include "remapper.h"
#include "techremap_bt.h"
#include "techremap_ext.h"
#include "tick.h"
#include "ws2812_led.h"

// Flash from the end: [optional RP2350-E10 spare][config][TechRemap ext][BTstack TLV].
// BTstack bank offset is set in CMakeLists (PICO_FLASH_BANK_STORAGE_OFFSET).
#if PICO_RP2350
#define CONFIG_OFFSET_IN_FLASH (PICO_FLASH_SIZE_BYTES - PERSISTED_CONFIG_SIZE - 4096)
#else
#define CONFIG_OFFSET_IN_FLASH (PICO_FLASH_SIZE_BYTES - PERSISTED_CONFIG_SIZE)
#endif
#define FLASH_CONFIG_IN_MEMORY (((uint8_t*) XIP_BASE) + CONFIG_OFFSET_IN_FLASH)
#define EXT_OFFSET_IN_FLASH (CONFIG_OFFSET_IN_FLASH - 4096)
#define FLASH_EXT_IN_MEMORY (((uint8_t*) XIP_BASE) + EXT_OFFSET_IN_FLASH)

#define PAIRING_BUTTON_GPIO TECHREMAP_BT_PAIRING_BUTTON_GPIO
#define CLEAR_BONDS_HOLD_MS 3000

static mutex_t mutexes[(uint8_t) MutexId::N];

uint32_t gpio_valid_pins_mask = 0;

static uint64_t next_print = 0;
static repeating_timer_t tick_timer;

// Activity LED via CYW43 (brief pulse on HID report)
static bool activity_led_on_flag = false;
static uint64_t activity_led_off_at = 0;

// Pairing button
static bool button_down = false;
static uint64_t button_down_since = 0;
static bool button_long_done = false;

static void activity_pulse() {
    activity_led_on_flag = true;
    activity_led_off_at = time_us_64() + 50000;
    if (!bt_hid_host_pairing()) {
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
    }
}

static void activity_led_task() {
    if (bt_hid_host_pairing()) {
        return;  // blink owned by bt_hid_host_poll
    }
    if (activity_led_on_flag && (time_us_64() > activity_led_off_at)) {
        activity_led_on_flag = false;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 0);
    }
}

struct flash_write_args_t {
    uint32_t offset;
    const uint8_t* data;
    uint32_t erase_size;
    uint32_t program_size;
};

static void flash_write_sector_cb(void* param) {
    const flash_write_args_t* a = (const flash_write_args_t*) param;
    flash_range_erase(a->offset, a->erase_size);
    flash_range_program(a->offset, a->data, a->program_size);
}

static void flash_write_sector(uint32_t offset, const uint8_t* data, uint32_t erase_size, uint32_t program_size) {
    flash_write_args_t args = { offset, data, erase_size, program_size };
    // Same path BTstack uses for link keys; keeps XIP/IRQ state consistent.
    int rc = flash_safe_execute(flash_write_sector_cb, &args, UINT32_MAX);
    if (rc != PICO_OK) {
        printf("flash_safe_execute failed: %d (offset=0x%08lx)\n", rc, (unsigned long) offset);
    }
}

void techremap_ext_write_flash(const uint8_t* sector) {
    flash_write_sector(EXT_OFFSET_IN_FLASH, sector, 4096, 4096);
}

const uint8_t* techremap_ext_flash() {
    return FLASH_EXT_IN_MEMORY;
}

void do_persist_config(uint8_t* buffer) {
    flash_write_sector(CONFIG_OFFSET_IN_FLASH, buffer, PERSISTED_CONFIG_SIZE, PERSISTED_CONFIG_SIZE);
}

void reset_to_bootloader() {
    reset_usb_boot(0, 0);
}

void pair_new_device() {
    bt_hid_host_pair_new_device();
}

void clear_bonds() {
    bt_hid_host_clear_bonds();
}

void flash_b_side() {
}

void my_mutexes_init() {
    for (int i = 0; i < (int8_t) MutexId::N; i++) {
        mutex_init(&mutexes[i]);
    }
}

void my_mutex_enter(MutexId id) {
    mutex_enter_blocking(&mutexes[(uint8_t) id]);
}

void my_mutex_exit(MutexId id) {
    mutex_exit(&mutexes[(uint8_t) id]);
}

uint64_t get_time() {
    return time_us_64();
}

uint64_t get_unique_id() {
    pico_unique_board_id_t unique_id;
    pico_get_unique_board_id(&unique_id);
    uint64_t ret = 0;
    for (int i = 0; i < 8; i++) {
        ret |= (uint64_t) unique_id.id[7 - i] << (8 * i);
    }
    return ret;
}

uint32_t get_gpio_valid_pins_mask() {
    return GPIO_VALID_PINS_BASE & ~(
#ifdef PICO_DEFAULT_UART_TX_PIN
               (1u << PICO_DEFAULT_UART_TX_PIN) |
#endif
#ifdef PICO_DEFAULT_UART_RX_PIN
               (1u << PICO_DEFAULT_UART_RX_PIN) |
#endif
               (1u << PAIRING_BUTTON_GPIO));
}

void set_gpio_inout_masks(uint32_t in_mask, uint32_t out_mask) {
    techremap_bt_gpio_masks(in_mask, out_mask);
}

static bool __no_inline_not_in_flash_func(tick_timer_cb)(repeating_timer_t* /*rt*/) {
    set_tick_pending();
    return true;
}

void extra_init() {
    add_repeating_timer_us(-1000, tick_timer_cb, NULL, &tick_timer);
}

void read_report(bool* new_report, bool* tick) {
    *new_report = false;
    *tick = get_and_clear_tick_pending();
}

void interval_override_updated() {
}

void queue_out_report(uint16_t /*interface*/, uint8_t /*report_id*/, const uint8_t* /*buffer*/, uint8_t /*len*/) {
}

void queue_set_feature_report(uint16_t /*interface*/, uint8_t /*report_id*/, const uint8_t* /*buffer*/, uint8_t /*len*/) {
}

void queue_get_feature_report(uint16_t /*interface*/, uint8_t /*report_id*/, uint8_t /*len*/) {
}

void send_out_report() {
}

void sof_callback() {
}

void __no_inline_not_in_flash_func(sof_handler)(uint32_t /*frame_count*/) {
    sof_callback();
}

bool do_send_report(uint8_t interface, const uint8_t* report_with_id, uint8_t len) {
    tud_hid_n_report(interface, report_with_id[0], report_with_id + 1, len - 1);
    return true;
}

static void pairing_button_task() {
    bool pressed = !gpio_get(PAIRING_BUTTON_GPIO);
    uint64_t now = time_us_64();
    if (pressed && !button_down) {
        button_down = true;
        button_down_since = now;
        button_long_done = false;
    } else if (pressed && button_down) {
        if (!button_long_done && ((now - button_down_since) >= (CLEAR_BONDS_HOLD_MS * 1000ull))) {
            button_long_done = true;
            clear_bonds();
        }
    } else if (!pressed && button_down) {
        if (!button_long_done) {
            pair_new_device();
        }
        button_down = false;
    }
}

static void print_stats_maybe() {
    uint64_t now = time_us_64();
    if (now > next_print) {
        print_stats();
        bt_hid_host_log_stats();
        while (next_print < now) {
            next_print += 1000000;
        }
    }
}

int main() {
    my_mutexes_init();
    techremap_bt_init();

    gpio_valid_pins_mask = get_gpio_valid_pins_mask();
    techremap_ext_load(FLASH_EXT_IN_MEMORY, gpio_valid_pins_mask);
    gpio_valid_pins_mask &= ~techremap_ext_reserved_pins();

    gpio_init(PAIRING_BUTTON_GPIO);
    gpio_set_dir(PAIRING_BUTTON_GPIO, GPIO_IN);
    gpio_pull_up(PAIRING_BUTTON_GPIO);

    tick_init();
    load_config(FLASH_CONFIG_IN_MEMORY);
    our_descriptor = &our_descriptors[our_descriptor_number];
    parse_our_descriptor();
    set_mapping_from_config();

    board_init();
    stdio_init_all();
    printf("\n\n=== TechRemap Pico 2 W BT HID Host ===\n");

    if (cyw43_arch_init()) {
        printf("cyw43_arch_init failed\n");
        while (true) {
            tight_loop_contents();
        }
    }

    ws2812_led_init();
    techremap_bt_start();

    extra_init();
    bt_hid_host_init();
    // Do NOT call btstack_run_loop_execute() — pico_cyw43_arch_none drives BT
    // on the async context; this thread runs TinyUSB + remapper.

    tusb_init();
    tud_sof_isr_set(sof_handler);

    next_print = time_us_64() + 1000000;

    while (true) {
        bool got_report = false;
        bt_hid_host_poll(&got_report);
        if (got_report) {
            activity_pulse();
        }

        if (their_descriptor_updated) {
            update_their_descriptor_derivates();
            their_descriptor_updated = false;
        }

        bool tick = get_and_clear_tick_pending();
        if (tick) {
            techremap_bt_gpio_read();
            process_mapping(true);
            if (ws2812_led_available()) {
                if (connected_led_ticks > 0) {
                    connected_led_ticks--;
                } else {
                    ws2812_led_set_for_layer(get_layer_state_mask());
                }
            }
            techremap_bt_gpio_write();
            pairing_button_task();
            activity_led_task();
        }

        tud_task();

        if (boot_protocol_updated) {
            parse_our_descriptor();
            boot_protocol_updated = false;
            config_updated = true;
        }
        if (resume_pending) {
            resume_pending = false;
            suspended = false;
        }
        if (config_updated) {
            set_mapping_from_config();
            config_updated = false;
        }
        if (tud_hid_n_ready(0)) {
            send_report(do_send_report);
        }
        if (monitor_enabled && tud_hid_n_ready(1)) {
            send_monitor_report(do_send_report);
        }
        if (our_descriptor->main_loop_task != nullptr) {
            our_descriptor->main_loop_task();
        }
        send_out_report();
        if (need_to_persist_config) {
            persist_config_return_code = persist_config();
            techremap_bt_persist();
            need_to_persist_config = false;
        } else if (techremap_bt_persist_pending()) {
            // Device names / LED / analog changed outside a full config save.
            techremap_bt_persist();
        }

        ws2812_strip_task();
        print_stats_maybe();
    }

    return 0;
}
