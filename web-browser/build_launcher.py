#!/usr/bin/env python3
"""Webブラウザ注入ランチャー生成: 本家インターネットブラウザー(New 3DS日本版
0004003020008802、アプレット)へ注入する薄いランチャー.appを作る。
実体はSD版CIA(LumaBrowser.cia)。以後の更新はCIAを入れるだけ。
アイコン/バナーはWebブラウザ自前の素材を使う。実機未確認。"""
import hashlib, os, shutil, struct, subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
APP = CFW / "inject-launcher" / "app"
INJ = CFW / "inject-pack" / "pack" / "gm9" / "inject"
OFFS = (0x108, 0x118, 0x3C8, 0x400, 0x800)
INJECT_ID = 0x0004003020008802
APP_FILE = "WebBrowser-Browser.app"


def extract_ncch(cia: bytes) -> bytearray:
    hdr, typ, ver, cert, ticket, tmd, meta, content = struct.unpack('<IHHIIIIQ', cia[:0x20])
    al = lambda x: (x + 63) // 64 * 64
    off = al(hdr) + al(cert) + al(ticket) + al(tmd)
    ncch = bytearray(cia[off:off + content])
    assert ncch[0x100:0x104] == b'NCCH'
    return ncch


def main():
    meta = ROOT / "app" / "meta"
    for f in ("icon.png", "banner.png", "banner.wav"):
        shutil.copy(meta / f, APP / "meta" / f)
    for f in ("icon.icn", "banner.bnr"):
        p = APP / "meta" / f
        if p.exists():
            p.unlink()
    (APP / "source" / "launcher_config.h").write_text(
        '#define LAUNCHER_NAME "Webブラウザ"\n#define STORE_ID "web-browser"\n'
        '#define TARGET_TID 0x000400000F80C000ULL\n#define CIA_FILE "LumaBrowser.cia"\n')
    r = subprocess.run(["bash", "-c",
                        f"source {CFW}/toolchain/env.sh && make clean >/dev/null && "
                        "make LAUNCHER_TARGET=LauncherBrowser LAUNCHER_TITLE='Webブラウザ' "
                        "LAUNCHER_DESC='広告ブロック内蔵ブラウザ' LAUNCHER_DEFS=''"],
                       cwd=APP, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout[-3000:], r.stderr[-3000:]); raise SystemExit(1)
    ncch = extract_ncch((APP / "LauncherBrowser.cia").read_bytes())
    for o in OFFS:
        ncch[o:o + 8] = struct.pack('<Q', INJECT_ID)
    ncch[0x18F] = 0x05
    ncch[0x160:0x180] = hashlib.sha256(bytes(ncch[0x200:0x600])).digest()
    for o in OFFS:
        assert struct.unpack('<Q', ncch[o:o + 8])[0] == INJECT_ID
    assert hashlib.sha256(bytes(ncch[0x200:0x600])).digest() == bytes(ncch[0x160:0x180])
    eo = struct.unpack('<I', ncch[0x1A0:0x1A4])[0] * 0x200
    assert hashlib.sha256(bytes(ncch[eo:eo + 0x200])).digest() == bytes(ncch[0x1C0:0x1E0])
    (INJ / APP_FILE).write_bytes(bytes(ncch))
    print(APP_FILE, len(ncch), f"{len(ncch):06X}",
          hashlib.sha256(bytes(ncch)).hexdigest())


if __name__ == "__main__":
    main()
