cmake_minimum_required(VERSION 3.13)

# pico_w (RP2040) or pico2_w (RP2350). Same CYW43439 radio / BTstack HID host.
set(PICO_BOARD pico2_w CACHE STRING "Board (pico_w or pico2_w)")
set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/../firmware/pico-sdk")
set(PICO_TINYUSB_PATH "${CMAKE_CURRENT_LIST_DIR}/../firmware/tinyusb")

if(NOT PICO_BOARD STREQUAL "pico_w" AND NOT PICO_BOARD STREQUAL "pico2_w")
  message(FATAL_ERROR "firmware-pico2w supports PICO_BOARD=pico_w or pico2_w (got '${PICO_BOARD}')")
endif()

# BTstack TLV: two flash sectors below remapper config + TechRemap sector.
# pico2_w (RP2350): leave one spare sector at the end for E10 wipe mitigation.
# Layout pico2_w: [E10 4K][config 4K][ext 4K][btstack 8K] → offset SIZE-20480
# Layout pico_w:           [config 4K][ext 4K][btstack 8K] → offset SIZE-16384
add_compile_definitions(PICO_FLASH_BANK_TOTAL_SIZE=8192)
if(PICO_BOARD STREQUAL "pico2_w")
  add_compile_definitions(PICO_FLASH_BANK_STORAGE_OFFSET=\(PICO_FLASH_SIZE_BYTES-20480\))
  add_compile_definitions(TECHREMAP_BOARD_ID=11)
  set(TECHREMAP_BT_TARGET techremap_pico2w)
else()
  add_compile_definitions(PICO_FLASH_BANK_STORAGE_OFFSET=\(PICO_FLASH_SIZE_BYTES-16384\))
  add_compile_definitions(TECHREMAP_BOARD_ID=12)
  set(TECHREMAP_BT_TARGET techremap_picow)
endif()

add_compile_definitions(PICO_DEFAULT_UART_BAUD_RATE=921600)
add_compile_definitions(PERSISTED_CONFIG_SIZE=4096)
add_compile_definitions(PICO_XOSC_STARTUP_DELAY_MULTIPLIER=64)
add_compile_definitions(TECHREMAP_EXT=1)
add_compile_definitions(TECHREMAP_BLUETOOTH_PRODUCT=1)
add_compile_definitions(GPIO_VALID_PINS_BASE=0b00011100011111111111111111111111)
add_compile_definitions(CYW43_LWIP=0)
# We never launch core 1. Without this, BTstack's TLV flash_safe_execute()
# refuses to write (multicore linked, core1 not lockout-inited) and link keys
# are lost on reboot while the session still looks paired.
add_compile_definitions(PICO_FLASH_ASSUME_CORE1_SAFE=1)

include(pico_sdk_import.cmake)
project(techremap_bt_picow)
pico_sdk_init()

add_compile_options(-Wall)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-std=c++17>)

set(REMAPPER_SRC ${CMAKE_CURRENT_LIST_DIR}/../firmware/src)

add_executable(${TECHREMAP_BT_TARGET}
  src/main.cc
  src/bt_hid_host.cc
  src/techremap_bt.cc
  ${REMAPPER_SRC}/config.cc
  ${REMAPPER_SRC}/crc.cc
  ${REMAPPER_SRC}/descriptor_parser.cc
  ${REMAPPER_SRC}/globals.cc
  ${REMAPPER_SRC}/interval_override.cc
  ${REMAPPER_SRC}/our_descriptor.cc
  ${REMAPPER_SRC}/quirks.cc
  ${REMAPPER_SRC}/remapper.cc
  ${REMAPPER_SRC}/ps_auth.cc
  ${REMAPPER_SRC}/tinyusb_stuff.cc
  ${REMAPPER_SRC}/tick.cc
  ${REMAPPER_SRC}/ws2812_led.cc
)

target_include_directories(${TECHREMAP_BT_TARGET} PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/src
  ${REMAPPER_SRC}
)

target_link_libraries(${TECHREMAP_BT_TARGET}
  pico_stdlib
  pico_unique_id
  hardware_pio
  hardware_dma
  hardware_flash
  hardware_adc
  hardware_sync
  tinyusb_device
  tinyusb_board
  pico_cyw43_arch_none
  pico_btstack_classic
  pico_btstack_ble
  pico_btstack_cyw43
)

# Minimal ATT DB for BLE central (phones/OS may query GAP while we host HOGP).
pico_btstack_make_gatt_header(${TECHREMAP_BT_TARGET} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/hog_host.gatt)

pico_enable_stdio_usb(${TECHREMAP_BT_TARGET} 0)
pico_enable_stdio_uart(${TECHREMAP_BT_TARGET} 1)
# Keep running from flash (BT + TinyUSB is large); do NOT copy_to_ram
pico_add_extra_outputs(${TECHREMAP_BT_TARGET})
