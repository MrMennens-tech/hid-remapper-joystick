# BTstack licence (Pico 2 W build)

TechRemap’s classic Bluetooth firmware for the **Raspberry Pi Pico 2 W**
links [BTstack](https://github.com/bluekitchen/btstack) (BlueKitchen GmbH)
through the Raspberry Pi [pico-sdk](https://github.com/raspberrypi/pico-sdk)
integration under `lib/btstack` and `src/rp2_common/pico_btstack/`.

## What the licence files say

1. **BlueKitchen stock licence** (`pico-sdk/lib/btstack/LICENSE`)  
   Redistribution is allowed with copyright notice, but clause 4 restricts
   use to **personal / non-commercial** benefit unless you obtain a commercial
   licence from BlueKitchen (`contact@bluekitchen-gmbh.com`).

2. **Raspberry Pi supplemental licence** (`pico-sdk/src/rp2_common/pico_btstack/LICENSE.RP`)  
   Raspberry Pi Ltd grants customers a perpetual licence to use, modify and
   **distribute BTstack as part of** Pico W / Pico WH / **Pico 2 W** / Pico 2 WH
   / RM2 products and Customer Products derived from them. That covers shipping
   a TechRemap dongle built on a Pico 2 W (or an RM2-based board) with this
   firmware.

## Finding for this project

For firmware that runs **only** on Raspberry Pi Products listed in
`LICENSE.RP` (here: Pico 2 W / Pico 2 WH / RM2), the Raspberry Pi grant
covers distribution of BTstack with the product. Keep both licence texts
with the firmware sources.

If you port this stack to **other** radios or SoCs that are not those
Products, the BlueKitchen non-commercial clause applies until you have a
commercial BTstack licence.

This note is not legal advice; re-read the licence files in the pico-sdk
revision you actually ship before a commercial release.
