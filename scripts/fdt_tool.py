#!/usr/bin/env python3
"""Minimal FDT parser / DTS dumper (read-only, pure Python)."""
import struct
import sys

FDT_MAGIC = 0xd00dfeed
FDT_BEGIN_NODE = 1
FDT_END_NODE = 2
FDT_PROP = 3
FDT_NOP = 4
FDT_END = 9


class Node:
    __slots__ = ("name", "props", "children")

    def __init__(self, name):
        self.name = name
        self.props = []  # list of (name, bytes)
        self.children = []


def parse(data):
    (magic, totalsize, off_struct, off_strings, off_rsv, ver, last_comp,
     boot_cpuid, size_strings, size_struct) = struct.unpack(">10I", data[:40])
    if magic != FDT_MAGIC:
        raise ValueError("bad fdt magic %#x" % magic)

    def gs(off):
        end = data.index(b"\0", off_strings + off)
        return data[off_strings + off:end].decode("utf-8", "replace")

    p = off_struct
    root = None
    stack = []
    while True:
        (tok,) = struct.unpack(">I", data[p:p + 4])
        p += 4
        if tok == FDT_BEGIN_NODE:
            end = data.index(b"\0", p)
            name = data[p:end].decode("utf-8", "replace")
            p = (end + 1 + 3) & ~3
            n = Node(name)
            if stack:
                stack[-1].children.append(n)
            else:
                root = n
            stack.append(n)
        elif tok == FDT_END_NODE:
            stack.pop()
        elif tok == FDT_PROP:
            plen, nameoff = struct.unpack(">II", data[p:p + 8])
            p += 8
            val = data[p:p + plen]
            p = (p + plen + 3) & ~3
            stack[-1].props.append((gs(nameoff), val))
        elif tok == FDT_NOP:
            pass
        elif tok == FDT_END:
            break
        else:
            raise ValueError("bad token %#x at %#x" % (tok, p - 4))
    return root


def fmt_cells(val):
    if len(val) % 4:
        return None
    cells = struct.unpack(">%dI" % (len(val) // 4), val)
    return "<" + " ".join("%#x" % c for c in cells) + ">"


def fmt_val(name, val):
    if len(val) == 0:
        return ""
    # printable string list?
    if val.endswith(b"\0"):
        parts = val[:-1].split(b"\0")
        if all(all(32 <= c < 127 or c in (9, 10, 13) for c in s) for s in parts):
            return " = " + ", ".join('"%s"' % s.decode() for s in parts)
    if name in ("compatible", "model", "status", "device_type", "name", "bootargs",
                "stdout-path", "atag,videolfb-lcmname") or name.startswith(("label", "regulator-name")):
        try:
            s = val.rstrip(b"\0").decode()
            if all(32 <= ord(c) < 127 for c in s):
                return ' = "%s"' % s
        except Exception:
            pass
    c = fmt_cells(val)
    if c is not None:
        return " = %s" % c
    return " = [" + " ".join("%02x" % b for b in val) + "]"


def dump(node, out, depth=0, path=""):
    ind = "\t" * depth
    if depth == 0:
        out.append("/dts-v1/;\n")
        out.append("/ {\n")
    else:
        out.append("%s%s {\n" % (ind, node.name))
    for name, val in node.props:
        out.append("%s\t%s%s;\n" % (ind, name, fmt_val(name, val)))
    for ch in node.children:
        dump(ch, out, depth + 1, path + "/" + node.name)
    out.append("%s};\n" % ind)


def walk(node, path=""):
    yield path or "/", node
    for ch in node.children:
        yield from walk(ch, (path or "") + "/" + ch.name)


def main():
    fn = sys.argv[1]
    mode = sys.argv[2] if len(sys.argv) > 2 else "dts"
    data = open(fn, "rb").read()
    root = parse(data)
    if mode == "dts":
        out = []
        dump(root, out)
        sys.stdout.write("".join(out))
    elif mode == "paths":
        for p, n in walk(root):
            compat = ""
            for k, v in n.props:
                if k == "compatible":
                    compat = v.rstrip(b"\0").replace(b"\0", b",").decode("utf-8", "replace")
            print("%s\t%s" % (p, compat))
    elif mode == "props":
        target = sys.argv[3]
        for p, n in walk(root):
            if p == target:
                for k, v in n.props:
                    print(k, "=", repr(v[:200]))


if __name__ == "__main__":
    main()
