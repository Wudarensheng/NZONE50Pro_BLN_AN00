#!/usr/bin/env python3
"""Pack a BLN-AN00 (MT6833) boot.img (header v2, MTK DTB table, gzip kernel).

Layout matches the factory boot.img:
  [0x0000] boot_img_hdr_v2 (1660 bytes, page 2048)
  [0x0800] Image.gz
  [align 2048] MTK DTB table (big-endian header 32B + entry 32B + FDT)
  [align 2048] end

Usage:
  bln_pack_boot.py --kernel Image.gz --dtb bln_an00.dtb --template stock_boot.img \
                   --output boot_bln_an00.img
If --template is omitted a fresh header v2 is generated with the stock
BLN-AN00 cmdline/addresses.
"""
import argparse
import hashlib
import struct

PAGE = 2048
MTK_DTB_MAGIC = 0xD7B7AB1E

STOCK_CMDLINE = (
    b"bootopt=64S3,32N2,64N2 androidboot.selinux=enforcing "
    b"unmovable_isolate1=2:256M,3:312M,4:348M buildvariant=user"
)


def align(v, a):
    return (v + a - 1) & ~(a - 1)


def build_header(template, kernel, dtb_table_size):
    if template:
        hdr = bytearray(open(template, "rb").read()[0:PAGE])
        assert hdr[:8] == b"ANDROID!", "template is not an Android boot image"
        header_size = struct.unpack_from("<I", hdr, 1644)[0]
        hdr = hdr[:header_size]
        # zero out old sha1 id; recompute below
        hdr[576:608] = b"\0" * 32
    else:
        hdr = bytearray(1660)
        hdr[0:8] = b"ANDROID!"
        struct.pack_into("<8I", hdr, 8,
                         0, 0x40080000, 0, 0x51100000,
                         0, 0x40f00000, 0x47c80000, PAGE)
        struct.pack_into("<2I", hdr, 40, 2, 0x1600015a)
        hdr[48:64] = b"bln_an00".ljust(16, b"\0")
        cmd = STOCK_CMDLINE
        hdr[64:576] = cmd.ljust(512, b"\0")
        struct.pack_into("<I", hdr, 1632, 0)      # recovery_dtbo_size
        struct.pack_into("<Q", hdr, 1636, 0)      # recovery_dtbo_offset
        struct.pack_into("<I", hdr, 1644, 1660)   # header_size
        struct.pack_into("<Q", hdr, 1652, 0x47c80000)  # dtb_addr

    struct.pack_into("<I", hdr, 8, len(kernel))          # kernel_size
    struct.pack_into("<I", hdr, 16, 0)                   # ramdisk_size
    struct.pack_into("<I", hdr, 24, 0)                   # second_size
    struct.pack_into("<I", hdr, 1648, dtb_table_size)    # dtb_size

    # boot header id: sha1(kernel + ramdisk + second)
    sha = hashlib.sha1()
    sha.update(kernel)
    hdr[576:608] = sha.digest().ljust(32, b"\0")
    return bytes(hdr)


def build_dtb_table(dtb):
    # big-endian MTK dtb table: 32B header + 32B entry + fdt
    total = 64 + len(dtb)
    hdr = struct.pack(">8I", MTK_DTB_MAGIC, total, 0x20, 0x20, 1, 0x20, PAGE, 2)
    ent = struct.pack(">8I", len(dtb), 0x40, 0, 0, 0, 0, 0, 0)
    return hdr + ent + dtb


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--dtb", required=True)
    ap.add_argument("--template")
    ap.add_argument("--output", required=True)
    args = ap.parse_args()

    kernel = open(args.kernel, "rb").read()
    dtb = open(args.dtb, "rb").read()
    assert dtb[:4] == b"\xd0\x0d\xfe\xed", "dtb is not a FDT blob"

    table = build_dtb_table(dtb)
    hdr = build_header(args.template, kernel, len(table))

    out = bytearray()
    out += hdr
    out += b"\0" * (PAGE - len(out))
    out += kernel
    out += b"\0" * (align(len(out), PAGE) - len(out))
    out += table
    out += b"\0" * (align(len(out), PAGE) - len(out))

    open(args.output, "wb").write(out)
    print("wrote %s (%d bytes): kernel=%d dtb=%d table=%d" %
          (args.output, len(out), len(kernel), len(dtb), len(table)))


if __name__ == "__main__":
    main()
