#!/usr/bin/env python3
"""変換用テンプレートをC配列ヘッダに生成する。

証明書チェーン/チケット/TMD/ACI/署名類は、makerom(-target t)で
ビルドした自作Luma+ Updater CIAから抽出した機能データ。
バナー/アイコンは本アプリ用に生成したものを使う
(変換したCIAの既定バナー/アイコンになる)。
"""
import os
import struct

ROOT = os.path.join(os.path.dirname(__file__), "..")
UPDATER_CIA = os.path.expanduser("~/workspace/3ds-cfw/updater/LumaPlusUpdater.cia")


def align(x, a):
    return (x + a - 1) & ~(a - 1)


def main():
    d = open(UPDATER_CIA, "rb").read()
    cert, tick, tmd_sz, meta = struct.unpack_from("<IIII", d, 8)
    off = 0x2020
    parts = {}
    for name, sz in [("cert", cert), ("ticket", tick), ("tmd", tmd_sz)]:
        parts[name] = d[off:off + sz]
        off = align(off + sz, 64)
    ncch = d[off:]
    eo, es = struct.unpack_from("<II", ncch, 0x1a0)
    eo *= 0x200
    exefs = ncch[eo:]
    logo = None
    for i in range(10):
        e = exefs[i * 16:(i + 1) * 16]
        if e[:8].split(b"\0")[0] == b"logo":
            fo, fs = struct.unpack_from("<II", e, 8)
            logo = exefs[0x200 + fo:0x200 + fo + fs]
    templates = [
        ("tpl_cert", parts["cert"]),
        ("tpl_ticket", parts["ticket"]),
        ("tpl_tmd", parts["tmd"]),
        ("tpl_aci", ncch[0x400:0x600]),
        ("tpl_ncch_sig", ncch[0:0x100]),
        ("tpl_accessdesc_sig", ncch[0x600:0x800]),
        ("tpl_logo", logo),
        ("tpl_banner", open(os.path.join(ROOT, "meta", "banner.bnr"), "rb").read()),
        ("tpl_icon", open(os.path.join(ROOT, "meta", "icon.icn"), "rb").read()),
    ]
    out = ["// 自動生成: tools/gen_templates.py (手で編集しない)",
           "#pragma once", "#include <stdint.h>", ""]
    for name, data in templates:
        out.append(f"static const uint8_t {name}[{len(data)}] = {{")
        for i in range(0, len(data), 16):
            out.append("    " + ",".join(str(b) for b in data[i:i + 16]) + ",")
        out.append("};")
        out.append("")
    path = os.path.join(ROOT, "source", "templates.h")
    with open(path, "w") as f:
        f.write("\n".join(out))
    print("wrote", path, {n: len(v) for n, v in templates})


if __name__ == "__main__":
    main()
