# TWRP device tree for NZONE 50 Pro (BLN-AN00)

TWRP 12.1 device tree for the **NZONE 50 Pro (BLN-AN00, MediaTek MT6833 / Dimensity 700,
platform `mt6853`)**, built with
[minimal-manifest-twrp / platform_manifest_twrp_aosp](https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp)
branch `twrp-12.1`.

This branch is the device tree itself (`device/nzone/bln_an00`), and also contains the
GitHub Actions workflow that builds it.

> **Branch layout**
> - `twrp` (this branch): **stock Huawei 4.14.186 kernel + stock DTB/DTBO** taken from
>   the factory `recovery.img`. No dependency on the custom 4.19 kernel, so display,
>   touch, charging and storage behave exactly like stock on **all BLN-AN00 units**
>   (any panel / touch IC variant). Recommended for general use.
> - `twrp-4.19.191`: experimental tree packing the custom 4.19.191 kernel + self-written
>   ILI7807S panel/backlight driver.

## Repository layout

```
BoardConfig.mk / device.mk / twrp_bln_an00.mk / AndroidProducts.mk / Android.mk
system.prop
recovery/root/init.recovery.mt6833.rc     MTK block aliases, keyring, LD_LIBRARY_PATH
recovery/root/init.recovery.usb.rc        configfs USB gadget (adb / mtp / sideload)
recovery/root/system/etc/recovery.fstab   TWRP fstab (super logical + physical)
recovery/root/system/etc/twrp.flags       TWRP partition flags (backup / flashimg)
prebuilt/Image.gz                         stock 4.14.186 kernel (extracted from factory recovery.img)
prebuilt/bln_an00.dtb                     stock base FDT (extracted from factory recovery.img DTB table)
prebuilt/dtbo_table.bin                   stock 4-entry MTK DTBO table (recovery_dtbo)
prebuilt/fstab_ramdisk.gz                 stock tiny fstab-only ramdisk (for recovery partition)
scripts/pack_recovery.py                  repacks the TWRP ramdisk into BLN flashable images
.github/workflows/build-twrp.yml          CI: repo sync + make recoveryimage + pack + upload
```

## Why a custom pack step

Stock BLN-AN00 uses the Huawei/MTK split layout (no A/B, Android 11, dynamic super):

| partition | content |
|---|---|
| `boot` | Android boot header v2, kernel only (`ramdisk_size=0`), MTK DTB table |
| `ramdisk` | boot ramdisk |
| `recovery` | header v2, kernel + tiny fstab ramdisk + `recovery_dtbo` (4-entry MTK DTBO table) + MTK DTB table |
| `recovery_ramdisk` | header v0, real recovery initramfs only (32 MB partition) |

AOSP/TWRP `mkbootimg` does not understand the MTK DTB table (`0xd7b7ab1e` big-endian
header + entries) nor the split ramdisk layout, so CI builds the TWRP ramdisk with
`make recoveryimage` and then `scripts/pack_recovery.py` produces:

| output | flash to | description |
|---|---|---|
| `recovery_kernel_bln_an00.img` | `recovery` | stock 4.14.186 kernel + stock fstab ramdisk + stock DTBO table + stock DTB table (same layout/content as factory `recovery.img`) |
| `recovery_ramdisk_bln_an00.img` | `recovery_ramdisk` | TWRP initramfs only, Android boot header v0 (matches stock `recovery_ramdisk.img` layout) |
| `recovery_bln_an00.img` | `recovery` | merged: kernel + full TWRP ramdisk + DTBO table + DTB table (alternative single-image layout) |

Recommended flashing mirrors stock: flash `recovery_kernel_bln_an00.img` to `recovery`
and `recovery_ramdisk_bln_an00.img` to `recovery_ramdisk`. The merged image is provided
for bootloaders / fastboot flows that accept a single recovery image.

Since this branch ships the **stock kernel/DTB/DTBO**, flashing only
`recovery_ramdisk_bln_an00.img` to `recovery_ramdisk` (leaving the stock `recovery`
partition untouched) is also sufficient: LK then boots the factory recovery kernel with
the TWRP ramdisk.

## Building via GitHub Actions

Push to the `twrp` branch (or run the `Build TWRP for NZONE 50 Pro (BLN-AN00)` workflow
manually). The workflow:

1. frees disk space, installs build dependencies and JDK 11;
2. `repo init/sync` the TWRP 12.1 minimal manifest (`--depth=1`);
3. copies this branch into `device/nzone/bln_an00`;
4. runs `lunch twrp_bln_an00-eng && make recoveryimage`;
5. repacks with `scripts/pack_recovery.py` (checks partition size limits and headers);
6. uploads `twrp-bln_an00-<run>` (the three images + `SHA256SUMS.txt`) and the raw
   AOSP `recovery.img` as artifacts.

## Local build (Linux, ~40 GB disk)

```bash
repo init --depth=1 -u https://github.com/minimal-manifest-twrp/platform_manifest_twrp_aosp -b twrp-12.1
repo sync -j8
git clone -b twrp https://github.com/Wudarensheng/NZONE50Pro_BLN_AN00 device/nzone/bln_an00
source build/envsetup.sh
export ALLOW_MISSING_DEPENDENCIES=true
lunch twrp_bln_an00-eng
make recoveryimage -j$(nproc)
python3 device/nzone/bln_an00/scripts/pack_recovery.py \
  --built out/target/product/bln_an00/recovery.img \
  --kernel device/nzone/bln_an00/prebuilt/Image.gz \
  --dtb device/nzone/bln_an00/prebuilt/bln_an00.dtb \
  --dtbo-table device/nzone/bln_an00/prebuilt/dtbo_table.bin \
  --fstab-ramdisk device/nzone/bln_an00/prebuilt/fstab_ramdisk.gz \
  --outdir release
```

## Flashing

Requires an unlocked bootloader (and AVB verification disabled or re-signed, the
images are not AVB-signed):

```bash
fastboot flash recovery         recovery_kernel_bln_an00.img
fastboot flash recovery_ramdisk recovery_ramdisk_bln_an00.img
fastboot reboot recovery
# or, single image:
fastboot flash recovery recovery_bln_an00.img
```

## Kernel / device facts used here

- Kernel: **stock 4.14.186** (`Image.gz`, 15,404,564 bytes, sha256 `b44e70850865cd79…`)
  extracted verbatim from the factory `recovery.img` (identical to the factory `boot.img`
  kernel). Contains Huawei's `huawei_thp` touch stack, `LCD_KIT`/`kit_panel_common`
  display stack and the KTZ8864/LM36274/RT4831 bias/backlight drivers, so all hardware
  variants of BLN-AN00 are supported out of the box.
- DTB: stock base FDT (`bln_an00.dtb`, 159,735 bytes, 864 nodes) extracted from the
  factory `recovery.img` MTK DTB table; the stock 4-entry DTBO table is applied by LK.
- `dtbo_table.bin` is byte-identical to the factory `recovery.img` `recovery_dtbo`
  blob (`dtbo.img[:426071]`), and the DTB table produced by `pack_recovery.py` is
  byte-identical to the factory one.
- `system.prop`: `ro.mediatek.platform=MT6833`, `ro.hardware=mt6833`,
  `ro.crypto.volume.filenames_mode=aes-256-cts`, `ro.sys.usb.storage.type=mtp`.
- `recovery.fstab`: logical `system vendor odm hw_product cust` from `super` +
  physical `metadata`, `userdata` (f2fs, FBE v2), `cache`, `misc`.

## Verified build

GitHub Actions run [`51704578736`](https://github.com/Wudarensheng/NZONE50Pro_BLN_AN00/actions/runs/51704578736)
finished green on branch `twrp` (`7a1a916b`). Artifact `twrp-bln_an00-9` was downloaded
and checked:

| file | size (bytes) | partition limit |
|---|---|---|
| `recovery_bln_an00.img` | 36,667,392 | 47,185,920 (`recovery`) |
| `recovery_kernel_bln_an00.img` | 15,998,976 | 47,185,920 (`recovery`) |
| `recovery_ramdisk_bln_an00.img` | 20,672,512 | 33,554,432 (`recovery_ramdisk`) |

Checks performed:

- SHA-256 of all three images matches `SHA256SUMS.txt`.
- Kernel payload is **byte-identical** to the factory `recovery.img` kernel
  (stock 4.14.186+).
- `recovery_dtbo` region is byte-identical to the stock `recovery_dtbo` blob.
- DTB table (MTK header + FDT) is byte-identical to the factory `recovery.img` DTB table.
- `recovery_ramdisk_bln_an00.img` is header v0 and carries the TWRP ramdisk gzip
  (~20.67 MB compressed).

## Known limitations

- **Touch**: the stock 4.14.186 kernel only contains the Huawei `huawei_thp` core
  (`drivers/devkit/tpkit/hostprocessing/huawei_thp_core.c`); the Ilitek TDDI IC driver
  (touch is integrated in the ILI7807S TDDI panel) is not built into the kernel and is
  shipped by Huawei as a vendor/odm module + firmware, which TWRP does not load yet.
  Touch therefore does not work in TWRP for now (use `adb` / USB mouse).
- **Logical partitions**: `system vendor odm hw_product cust` inside `super` are EROFS
  (LZ4 compact); `recovery.fstab` declares them as `erofs` so TWRP can mount them.
- **Data decryption**: FBE keymaster/gatekeeper for this device are Huawei beanpod
  vendor services that are not bundled in the ramdisk, so `/data` decryption is not
  expected to work; `/data` can still be formatted, and partitions can be backed up
  or flashed as raw images.
- **EROFS**: stock kernel 4.14.186 mounts the stock EROFS images read-only; backup/restore
  of EROFS filesystems is not supported (use raw `super`/image flashing).
- **Not tested on hardware**; the images are built and structurally verified in CI.
