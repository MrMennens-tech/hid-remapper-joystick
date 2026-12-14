cmake_minimum_required(VERSION 3.13)

set(PICO_BOARD pico2_w CACHE STRING "Board")
set(PICO_SDK_PATH "${CMAKE_CURRENT_LIST_DIR}/../firmware/pico-sdk")
set(PICO_TINYUSB_PATH "${CMAKE_CURRENT_LIST_DIR}/../firmware/tinyusb")

# BTstack TLV flash banks below remapper config + TechRemap sector + RP2350-E10 spare sector
# Layout from end of flash: [E10 wipe 4K][config 4K][ext 4K][btstack 8K]
add_compile_definitions(
  PICO_FLASH_BANK_TOTAL_SIZE=8192
  PICO_FLASH_BANK_STORAGE_OFFSET=\(PICO_FLASH_SIZE_BYTES-20480\)
)

add_compile_definitions(PICO_DEFAULT_UART_BAUD_RATE=921600)
add_compile_definitions(PERSISTED_CONFIG_SIZE=4096)
add_compile_definitions(PICO_XOSC_STARTUP_DELAY_MULTIPLIER=64)
add_compile_definitions(TECHREMAP_EXT=1)
add_compile_definitions(TECHREMAP_BOARD_ID=11)
add_compile_definitions(TECHREMAP_BLUETOOTH_PRODUCT=1)
add_compile_definitions(GPIO_VALID_PINS_BASE=0b00011100011111111111111111111111)
add_compile_definitions(CYW43_LWIP=0)

include(pico_sdk_import.cmake)
project(techremap_pico2w)
pico_sdk_init()

add_compile_options(-Wall)
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-std=c++17>)

set(REMAPPER_SRC ${CMAKE_CURRENT_LIST_DIR}/../firmware/src)

add_executable(techremap_pico2w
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

target_include_directories(techremap_pico2w PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/src
  ${REMAPPER_SRC}
)

target_link_libraries(techremap_pico2w
  pico_stdlib
  pico_unique_id
  pico_multicore
  hardware_pio
  hardware_dma
  hardware_flash
  hardware_adc
  hardware_sync
  tinyusb_device
  tinyusb_board
  pico_cyw43_arch_none
  pico_btstack_classic
  pico_btstack_cyw43
)

pico_enable_stdio_usb(techremap_pico2w 0)
pico_enable_stdio_uart(techremap_pico2w 1)
# Keep running from flash (BT + TinyUSB is large); do NOT copy_to_ram
pico_add_extra_outputs(techremap_pico2w)
