# Android device tree for Redmi 12 (codename: fire)

```text
#
# Copyright (C) 2026 The LineageOS Project
#
# SPDX-License-Identifier: Apache-2.0
#
```

# Device specifications

| Basic | Specification |
| :-- | :-- |
| SoC | MediaTek Helio G88 (MT6769H / MT6768 family) |
| CPU | Octa-core: 2× Cortex-A75 + 6× Cortex-A55 |
| GPU | Mali-G52 MC2 |
| Memory | 4 / 6 / 8 GB LPDDR4X |
| Storage | 128 / 256 GB eMMC 5.1 |
| Shipped Android version | Android 13 with MIUI 14 |
| Battery | 5000 mAh, non-removable |
| Display | 1080 × 2460, 6.79-inch, 90 Hz IPS LCD |
| Rear cameras | 50 MP wide + 8 MP ultra-wide + 2 MP macro |
| Front camera | 8 MP |

## Fire 6.12 hardware changes

Based on gadgetn1k/android-device-xiaomi-fire-hos-2 17.0 at a6f00d5.
Use this tree at device/xiaomi/fire. From the ROM root after sync, run:

    bash device/xiaomi/fire/patches/fire-hardware/apply.sh

The existing patches/apply-patches.sh also runs this step. It checks the
targets before editing and skips patches already in place. The device tree
relies on vendor/etc/init/nfc-service-nxp.rc for board-specific NFC startup.

* hardware/xiaomi (crDroid 17.0, 88ddc61) retries opening the side sensor
  and rejects sessions without an open device.
* vendor/xiaomi/fire (crDroid 17.0, d8afd7e) corrects the non-NFC product
  name in the NXP prebuilt from heat to fire. The Git binary delta requires
  the matching blob. Use only with heat as NFC and fire as non-NFC.

* frameworks/native (crDroid 17.0) connects libgui to FPSGO V3.
* The Fire HIDL service loads the OS2 MTKPower backend alongside Lineage
  IPower. Preparation needs curl and patchelf and verifies the download.
  See BUILD_NOTES.md for offline preparation and validation.

Pair device-fire-17.0 with kernel branch 6.12. Build the full ROM after
lunch. Boot and vendor alone cannot install the system libgui changes.
