#!/usr/bin/env python3
"""Pack BLN-AN00 (NZONE 50 Pro, MT6833) TWRP recovery images.

The stock bootloader (MTK LK) uses a split layout on this device:

  recovery partition        : Android boot header v2, kernel (Image.gz),
                              a tiny fstab-only ramdisk, the recovery_dtbo
                              table (same 4-entry MTK table as dtbo.img) and
                              an MTK DTB table (magic 0xd7b7ab1e) with the
                              base FDT.
  recovery_ramdisk partition: Android boot header v0 with ramdisk only
                              (the real initramfs).

The AOSP/TWRP build only produces the ramdisk (inside out/.../recovery.img).
This script takes that ramdisk and repacks it together with the prebuilt
kernel and base FDT into three flashable images:

  recovery_bln_an00.img          merged (kernel + TWRP ramdisk + dtbo + dtb)
  recovery_kernel_bln_an00.img   kernel + tiny fstab ramdisk + dtbo + dtb
  recovery_ramdisk_bln_an00.img  TWRP ramdisk only (header v0)

Usage:
  pack_recovery.py --built out/target/product/bln_an00/recovery.img \
                   --kernel prebuilt/Image.gz \
                   --dtb prebuilt/bln_an00.dtb \
                   --dtbo-table prebuilt/dtbo_table.bin \
                   --fstab-ramdisk prebuilt/fstab_ramdisk.gz \
                   --outdir release
"""
import argparse
import gzip
import hashlib
import os
import struct
import sys

PAGE = 2048
MTK_DTB_MAGIC = 0xD7B7AB1E

# Stock BLN-AN00 addresses (from factory boot/recovery images)
KERNEL_ADDR = 0x40080000
RAMDISK_ADDR = 0x51100000
SECOND_ADDR = 0x40F00000
TAGS_ADDR = 0x47C80000
DTB_ADDR = 0x47C80000
OS_VERSION = 0x1600015A

# Stock recovery_ramdisk.img (header v0, ramdisk only) addresses
V0_KERNEL_ADDR = 0x39088000
V0_RAMDISK_ADDR = 0x3B080000
V0_TAGS_ADDR = 0x39080100
V0_OS_VERSION = 0x1600014B
V0_CMDLINE = (
    b"androidboot.hardware=qcom msm_rtb.filter=0x237 ehci-hcd.park=3 "
    b"lpm_levels.sleep_disabled=1 androidboot.bootdevice=7824900.sdhci "
    b"slub_min_objects=12 unmovable_isolate1=2:192M,3:224M,4:256M "
    b"androidboot.selinux=enforcing buildvariant=userdebug"
)

# Stock cmdline + hardware/permissive for TWRP recovery
RECOVERY_CMDLINE = (
    b"bootopt=64S3,32N2,64N2 androidboot.selinux=permissive "
    b"androidboot.hardware=mt6833 unmovable_isolate1=2:256M,3:312M,4:348M "
    b"buildvariant=user"
)

RECOVERY_PARTITION_SIZE = 47185920      # stock recovery partition
RECOVERY_RAMDISK_PARTITION_SIZE = 33554432  # stock recovery_ramdisk partition


def align(v, a=PAGE):
    return (v + a - 1) & ~(a - 1)


def build_dtb_table(dtb):
    """MTK DTB table: big-endian 32B header + 32B entry + FDT.

    Field layout matches the stock BLN-AN00 boot/recovery images exactly
    (last header word is 0, entry offset 0x40).
    """
    assert dtb[:4] == b"\xd0\x0d\xfe\xed", "dtb is not a FDT blob"
    total = 64 + len(dtb)
    hdr = struct.pack(">8I", MTK_DTB_MAGIC, total, 0x20, 0x20, 1, 0x20, PAGE, 0)
    ent = struct.pack(">8I", len(dtb), 0x40, 0, 0, 0, 0, 0, 0)
    return hdr + ent + dtb


def extract_ramdisk(path):
    """Extract the recovery ramdisk from an AOSP/TWRP built recovery.img."""
    data = open(path, "rb").read()
    if data[:8] != b"ANDROID!":
        raise SystemExit("%s: not an Android boot image" % path)
    ksz, _, rsz, _, ssz = struct.unpack_from("<5I", data, 8)
    page = struct.unpack_from("<I", data, 36)[0]
    ver = struct.unpack_from("<I", data, 40)[0]
    if rsz == 0:
        raise SystemExit("%s: built image has no ramdisk" % path)
    off = page + align(ksz, page) + align(0, page)
    # second image is placed before ramdisk in the spec order:
    # header, kernel, ramdisk, second, ...
    ramdisk = data[off:off + rsz]
    if len(ramdisk) != rsz:
        raise SystemExit("%s: truncated ramdisk" % path)
    print("built image: header v%d page %d kernel %d ramdisk %d second %d" %
          (ver, page, ksz, rsz, ssz))

    # Normalise compression to gzip (LK merges/decompresses gzip ramdisks).
    if ramdisk[:2] == b"\x1f\x8b":
        print("built ramdisk is gzip (%d bytes)" % len(ramdisk))
        return ramdisk
    if ramdisk[:4] == b"\x04\x22\x4d\x18":
        print("built ramdisk is lz4, recompressing to gzip")
        try:
            import lz4.frame
        except ImportError:
            raise SystemExit("ramdisk is lz4 but python lz4 module is missing")
        raw = lz4.frame.decompress(ramdisk)
        return gzip.compress(raw, compresslevel=9, mtime=0)
    if ramdisk[:6] in (b"070701", b"070702"):
        print("built ramdisk is uncompressed cpio, compressing to gzip")
        return gzip.compress(ramdisk, compresslevel=9, mtime=0)
    raise SystemExit("unknown built ramdisk format: %s" % ramdisk[:8].hex())


def check_ramdisk(ramdisk, label, require_init=True):
    raw = gzip.decompress(ramdisk)
    if raw[:6] not in (b"070701", b"070702"):
        raise SystemExit("%s: decompressed ramdisk is not a newc cpio" % label)
    if b"TRAILER!!!" not in raw:
        raise SystemExit("%s: ramdisk cpio has no TRAILER!!!" % label)
    if require_init and b"init" not in raw:
        raise SystemExit("%s: ramdisk has no init" % label)
    print("%s: gzip %d bytes, decompressed %d bytes" %
          (label, len(ramdisk), len(raw)))


def build_header_v2(kernel, ramdisk, dtbo, dtb_table, cmdline):
    hdr = bytearray(1660)
    hdr[0:8] = b"ANDROID!"
    struct.pack_into("<8I", hdr, 8,
                     len(kernel), KERNEL_ADDR,
                     len(ramdisk), RAMDISK_ADDR,
                     0, SECOND_ADDR,
                     TAGS_ADDR, PAGE)
    struct.pack_into("<2I", hdr, 40, 2, OS_VERSION)
    hdr[48:64] = b"\0" * 16
    hdr[64:576] = cmdline.ljust(512, b"\0")
    sha = hashlib.sha1(kernel + ramdisk).digest()
    hdr[576:608] = sha.ljust(32, b"\0")

    kernel_off = PAGE
    ramdisk_off = align(kernel_off + len(kernel))
    dtbo_off = align(ramdisk_off + len(ramdisk))
    dtb_off = align(dtbo_off + len(dtbo))

    struct.pack_into("<I", hdr, 1632, len(dtbo))      # recovery_dtbo_size
    struct.pack_into("<Q", hdr, 1636, dtbo_off)       # recovery_dtbo_offset
    struct.pack_into("<I", hdr, 1644, 1660)           # header_size
    struct.pack_into("<I", hdr, 1648, len(dtb_table))  # dtb_size
    struct.pack_into("<Q", hdr, 1652, DTB_ADDR)       # dtb_addr

    out = bytearray()
    out += hdr
    out += b"\0" * (PAGE - len(out))
    assert len(out) == kernel_off
    out += kernel
    out += b"\0" * (ramdisk_off - len(out))
    out += ramdisk
    out += b"\0" * (dtbo_off - len(out))
    out += dtbo
    out += b"\0" * (dtb_off - len(out))
    out += dtb_table
    out += b"\0" * (align(len(out)) - len(out))
    return bytes(out)


def build_header_v0_ramdisk(ramdisk, cmdline):
    hdr = bytearray(1632)
    hdr[0:8] = b"ANDROID!"
    struct.pack_into("<8I", hdr, 8,
                     0, V0_KERNEL_ADDR,
                     len(ramdisk), V0_RAMDISK_ADDR,
                     0, 0,
                     V0_TAGS_ADDR, PAGE)
    struct.pack_into("<2I", hdr, 40, 0, V0_OS_VERSION)
    hdr[48:64] = b"\0" * 16
    hdr[64:576] = cmdline.ljust(512, b"\0")
    sha = hashlib.sha1(ramdisk).digest()
    hdr[576:608] = sha.ljust(32, b"\0")
    out = bytearray()
    out += hdr
    out += b"\0" * (PAGE - len(out))
    out += ramdisk
    out += b"\0" * (align(len(out)) - len(out))
    return bytes(out)


def verify_image(data, label, expect_v0=False):
    assert data[:8] == b"ANDROID!"
    ksz, kaddr, rsz, raddr, ssz, _, taddr, page, ver, osver = struct.unpack_from("<10I", data, 8)
    assert page == PAGE
    if expect_v0:
        assert ver == 0 and ksz == 0 and rsz > 0
    else:
        assert ver == 2 and ksz > 0 and rsz > 0
        dtbo_size, dtbo_off, hdr_size, dtb_size, dtb_addr = struct.unpack_from("<IQIIQ", data, 1632)
        assert dtbo_size > 0 and dtbo_off % PAGE == 0
        assert data[dtbo_off:dtbo_off + 4] == bytes.fromhex("d7b7ab1e")
        dtb_off = align(dtbo_off + dtbo_size)
        assert data[dtb_off:dtb_off + 4] == bytes.fromhex("d7b7ab1e")
    print("verify %-32s size=%d page=%d v%d kernel=%d ramdisk=%d" %
          (label, len(data), page, ver, ksz, rsz))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--built", required=True, help="TWRP built recovery.img")
    ap.add_argument("--kernel", required=True, help="prebuilt Image.gz")
    ap.add_argument("--dtb", required=True, help="prebuilt base FDT (bln_an00.dtb)")
    ap.add_argument("--dtbo-table", required=True, help="MTK DTBO table (dtbo_table.bin)")
    ap.add_argument("--fstab-ramdisk", required=True, help="stock tiny fstab ramdisk.gz")
    ap.add_argument("--outdir", required=True)
    args = ap.parse_args()

    kernel = open(args.kernel, "rb").read()
    if kernel[:2] != b"\x1f\x8b":
        raise SystemExit("kernel is not gzip")
    kraw = gzip.decompress(kernel)
    if b"ARMd" not in kraw[:64] and b"MZ" not in kraw[:4]:
        raise SystemExit("kernel does not look like an arm64 Image")
    print("kernel: gzip %d bytes, decompressed %d bytes" % (len(kernel), len(kraw)))

    dtb = open(args.dtb, "rb").read()
    dtb_table = build_dtb_table(dtb)
    dtbo = open(args.dtbo_table, "rb").read()
    if dtbo[:4] != bytes.fromhex("d7b7ab1e"):
        raise SystemExit("dtbo_table.bin does not start with MTK DTBO table magic")
    print("dtb %d bytes (table %d), dtbo table %d bytes" % (len(dtb), len(dtb_table), len(dtbo)))

    twrp_ramdisk = extract_ramdisk(args.built)
    check_ramdisk(twrp_ramdisk, "twrp ramdisk")
    fstab_ramdisk = open(args.fstab_ramdisk, "rb").read()
    check_ramdisk(fstab_ramdisk, "fstab ramdisk", require_init=False)

    os.makedirs(args.outdir, exist_ok=True)

    merged = build_header_v2(kernel, twrp_ramdisk, dtbo, dtb_table, RECOVERY_CMDLINE)
    kernel_img = build_header_v2(kernel, fstab_ramdisk, dtbo, dtb_table, RECOVERY_CMDLINE)
    ramdisk_img = build_header_v0_ramdisk(twrp_ramdisk, V0_CMDLINE)

    outputs = [
        ("recovery_bln_an00.img", merged, False, RECOVERY_PARTITION_SIZE),
        ("recovery_kernel_bln_an00.img", kernel_img, False, RECOVERY_PARTITION_SIZE),
        ("recovery_ramdisk_bln_an00.img", ramdisk_img, True, RECOVERY_RAMDISK_PARTITION_SIZE),
    ]

    sums = []
    failed = False
    for name, data, is_v0, limit in outputs:
        path = os.path.join(args.outdir, name)
        open(path, "wb").write(data)
        verify_image(data, name, expect_v0=is_v0)
        if len(data) > limit:
            print("ERROR: %s (%d bytes) exceeds partition size %d" %
                  (name, len(data), limit), file=sys.stderr)
            failed = True
        else:
            print("  fits partition: %d / %d bytes (%.1f%%)" %
                  (len(data), limit, 100.0 * len(data) / limit))
        sums.append("%s  %s" % (hashlib.sha256(data).hexdigest(), name))

    sums_path = os.path.join(args.outdir, "SHA256SUMS.txt")
    open(sums_path, "w").write("\n".join(sums) + "\n")
    print("wrote", sums_path)
    if failed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
