#!/usr/bin/env python3
"""注入パック v2.0.0: SD版CIA埋め込み版。個別注入のみ(一括なし)。

洋平指示「cia埋め込みにして」: SD版CIAをランチャーのRomFSに埋め込み、
未導入ならネット取得なしでそのまま導入する。L+十字キー↑の更新確認
(ネット取得・SD内cia/・埋め込み再導入)は維持。
"""
import hashlib, os, re, shutil, struct, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
APP = ROOT / "app"
INJ = CFW / "inject-pack" / "pack" / "gm9" / "inject"
OFFS = (0x108, 0x118, 0x3C8, 0x400, 0x800)
VERSION = "2.0.0"

VARIANTS = [
    ("LauncherCheatStore", "チートストア", "チートを探して導入", "チートストア",
     "cheatstore", 0x000400000F802000, "CheatStore.cia",
     0x0004001000020100, "CheatStore-DLPlay.app", CFW / "cheat-store/app/meta"),
    ("LauncherFBI", "FBI 日本語版", "CIAインストール等", "FBI 日本語版",
     "fbi-jp", 0x000400000F800100, "FBI-JP.cia",
     0x0004001000020200, "FBI-JP-ActivityLog.app", None),
    ("LauncherSwitcher", "Luma Switcher", "Luma+と本家Lumaの切り替え", "Luma Switcher",
     "luma-switcher", 0x000400000F807000, "LumaSwitcher.cia",
     0x0004001000020900, "LumaSwitcher-eShop.app", CFW / "luma-switcher/app/meta"),
    ("LauncherFeatureDisable", "機能無効化", "システム機能の無効化", "機能無効化",
     "feature-disable", 0x000400000F809000, "FeatureDisable.cia",
     0x0004001000020500, "FeatureDisable-Sound.app", CFW / "feature-disable/app/meta"),
    ("LauncherBrowser", "Webブラウザ", "広告ブロック内蔵ブラウザ", "Webブラウザ",
     "web-browser", 0x000400000F80C000, "LumaBrowser.cia",
     0x0004003020008802, "WebBrowser-Browser.app", CFW / "web-browser/app/meta"),
]

README = f"""# Luma+ 注入パック v{VERSION} (個別注入のみ・CIA埋め込み)

- **一括注入(InjectAll)は廃止・含めていません。注入は1つ1つ個別に。**
- v{VERSION}: SD版CIAを注入ランチャー内に埋め込みました。HOMEアイコンから
  起動すると、未導入なら**ネット取得なしでそのまま導入**して起動します。
  Wi-Fiが無くても初回セットアップできます。**実機未確認**
- 注入はciaフォルダを見て、注入したいアプリと同名のCIA
  (CheatStore.cia/FBI-JP.cia/LumaSwitcher.cia/FeatureDisable.cia/LumaBrowser.cia)
  がある場合にそのアプリを注入します。無ければ中止します。
- 以後の更新はCIAを入れるだけ(改造ストア/FBIのQR)で、注入やり直し不要。
  **L+十字キー↑**で更新確認・強制更新もできます(ネット取得)。

## 手順

1. ZIPを解凍し、中身全部をSDルートへ上書きコピー(フォルダごと入れない。
   `gm9`は結合で上書きし、`gm9/inject/backup/`は消さない)
2. START押しながら電源ON→GodMode9→HOME→Scripts...→**LumaPlus-Inject**
   (冒頭 v{VERSION} 表示を確認)→注入したい項目を**1つずつ**実行
3. 再起動してHOMEアイコンから起動。初回は埋め込みCIAから自動導入して起動
4. 戻す時は LumaPlus-Restore で1つずつ
"""


def extract_ncch(cia: bytes) -> bytearray:
    hdr, typ, ver, cert, ticket, tmd, meta, content = struct.unpack('<IHHIIIIQ', cia[:0x20])
    al = lambda x: (x + 63) // 64 * 64
    off = al(hdr) + al(cert) + al(ticket) + al(tmd)
    ncch = bytearray(cia[off:off + content])
    assert ncch[0x100:0x104] == b'NCCH'
    return ncch


def exefs_entries(d: bytes):
    eo = struct.unpack('<I', d[0x1A0:0x1A4])[0] * 0x200
    out = {}
    for i in range(10):
        name = d[eo + i * 16:eo + i * 16 + 8].rstrip(b'\0').decode()
        if not name:
            continue
        off, size = struct.unpack('<II', d[eo + i * 16 + 8:eo + i * 16 + 16])
        out[name] = bytes(d[eo + 0x200 + off:eo + 0x200 + off + size])
    return out


def rebuild_exefs(ncch: bytearray, files: dict) -> bytearray:
    assert struct.unpack('<I', ncch[0x1B0:0x1B4])[0] == 0, "romfsありは未対応"
    eo = struct.unpack('<I', ncch[0x1A0:0x1A4])[0] * 0x200
    names = [n for n in ('.code', 'banner', 'icon', 'logo') if n in files]
    header = bytearray(0x200)
    body = bytearray()
    for i, name in enumerate(names):
        data = files[name]
        header[i * 16:i * 16 + 8] = name.encode().ljust(8, b'\0')
        struct.pack_into('<II', header, i * 16 + 8, len(body), len(data))
        header[0xC0 + (9 - i) * 0x20:0xC0 + (10 - i) * 0x20] = hashlib.sha256(data).digest()
        body += data
        body += b'\0' * ((-len(body)) % 0x200)
    exefs = bytes(header) + bytes(body)
    out = bytearray(ncch[:eo]) + bytearray(exefs)
    struct.pack_into('<I', out, 0x1A4, len(exefs) // 0x200)
    out[0x1C0:0x1E0] = hashlib.sha256(exefs[:0x200]).digest()
    return out


def build_variant(v, old_apps):
    target, title, desc, name, store_id, sd_tid, cia_file, inj_id, app_file, meta = v
    if meta:
        for f in ("icon.png", "banner.png", "banner.wav"):
            shutil.copy(meta / f, APP / "meta" / f)
    else:
        shutil.copy(CFW / "fbi/FBI-JP/meta/icon_3ds.png", APP / "meta/icon.png")
        shutil.copy(CFW / "cheat-store/app/meta/banner.png", APP / "meta/banner.png")
        shutil.copy(CFW / "cheat-store/app/meta/banner.wav", APP / "meta/banner.wav")
    # SD版CIAをコード内データとして埋め込む(embedded_cia.h生成)
    cia_bytes = (CFW / "dist/SD/cia" / cia_file).read_bytes()
    with open(APP / "source/embedded_cia.h", "w") as fh:
        fh.write(f"// {cia_file} 埋め込み ({len(cia_bytes)} bytes)\n")
        fh.write("static const unsigned char embedded_cia[] = {")
        for i in range(0, len(cia_bytes), 16):
            fh.write("\n" + ",".join(str(b) for b in cia_bytes[i:i+16]) + ",")
        fh.write("\n};\n")
        fh.write(f"static const unsigned int embedded_cia_len = {len(cia_bytes)};\n")
    # 従来.appのアイコン/バナーをそのまま使う(HOMEの見た目維持)。
    # ExeFS再構築は行わない。
    old_files = exefs_entries(old_apps[app_file])
    (APP / "meta/icon.icn").write_bytes(old_files["icon"])
    (APP / "meta/banner.bnr").write_bytes(old_files["banner"])
    import time as _time
    future = _time.time() + 3600
    os.utime(APP / "meta/icon.icn", (future, future))
    os.utime(APP / "meta/banner.bnr", (future, future))
    (APP / "source" / "launcher_config.h").write_text(
        f'#define LAUNCHER_NAME "{name}"\n#define STORE_ID "{store_id}"\n'
        f'#define TARGET_TID 0x{sd_tid:016X}ULL\n#define CIA_FILE "{cia_file}"\n')
    r = subprocess.run(["bash", "-c",
                        f"source {CFW}/toolchain/env.sh && make clean >/dev/null && "
                        f"make LAUNCHER_TARGET={target} LAUNCHER_TITLE='{title}' "
                        f"LAUNCHER_DESC='{desc}' LAUNCHER_DEFS=''"],
                       cwd=APP, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout[-3000:], r.stderr[-3000:]); raise SystemExit(1)
    # 整列確認: socBuf静的配列が残っていないこと
    nm = subprocess.run([str(CFW / "toolchain/rootfs/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm"),
                         str(APP / f"{target}.elf")], capture_output=True, text=True)
    assert "socBuf" not in nm.stdout, "旧socBufが残っている"
    ncch = extract_ncch((APP / f"{target}.cia").read_bytes())
    old = old_apps[app_file]
    # 埋め込みCIAがコード内に入っていること(圧縮される場合があるため
    # サイズが旧.appよりCIA分近く大きいことで確認)
    assert len(ncch) > 700000, f"埋め込み不足 {len(ncch)}"
    for o in OFFS:
        ncch[o:o + 8] = struct.pack('<Q', inj_id)
    ncch[0x18F] = 0x05
    ncch[0x160:0x180] = hashlib.sha256(bytes(ncch[0x200:0x600])).digest()
    for o in OFFS:
        assert struct.unpack('<Q', ncch[o:o + 8])[0] == inj_id
    assert hashlib.sha256(bytes(ncch[0x200:0x600])).digest() == bytes(ncch[0x160:0x180])
    eo = struct.unpack('<I', ncch[0x1A0:0x1A4])[0] * 0x200
    assert hashlib.sha256(bytes(ncch[eo:eo + 0x200])).digest() == bytes(ncch[0x1C0:0x1E0])
    print(app_file, len(ncch), f"{len(ncch):06X}",
          hashlib.sha256(bytes(ncch)).hexdigest(), "old", len(old))
    return bytes(ncch)


def main():
    old_apps = {v[8]: (INJ / v[8]).read_bytes() for v in VARIANTS}
    new_apps = {}
    for v in VARIANTS:
        new_apps[v[8]] = build_variant(v, old_apps)
    for name, data in new_apps.items():
        (INJ / name).write_bytes(data)
        shutil.copy(APP / f"{[v[0] for v in VARIANTS if v[8] == name][0]}.cia",
                    ROOT / "dist" / f"{[v[0] for v in VARIANTS if v[8] == name][0]}.cia")

    # スクリプト: 注入パック1.9.0の個別版を土台に版数とTMDサイズ更新
    with zipfile.ZipFile(CFW / "inject-pack/InjectPack-1.9.0.zip") as z:
        scripts = {n: z.read(f"gm9/scripts/{n}").decode()
                   for n in ("LumaPlus-Inject.gm9", "LumaPlus-Restore.gm9")}
    # 洋平指示: ciaフォルダのファイルを見て、注入したいアプリと
    # 同名のCIAがあればそれを注入する形に(無ければ中止)
    CIA_CHECK = {
        "@menu_Inject_CheatStore_Only": "CheatStore.cia",
        "@menu_Inject_FBI-JP_ActivityLog_Only": "FBI-JP.cia",
        "@menu_Inject_LumaSwitcher_eShop_Only": "LumaSwitcher.cia",
        "@menu_Inject_FeatureDisable_Sound_Only": "FeatureDisable.cia",
        "@menu_Inject_WebBrowser_Browser_Only": "LumaBrowser.cia",
    }
    for name, t in scripts.items():
        assert "Both" not in t and "InjectAll" not in t
        if name == "LumaPlus-Inject.gm9":
            for menu, cia in CIA_CHECK.items():
                check = (f"{menu}\n"
                         f"if not find 0:/cia/{cia} NULL\n"
                         f'echo "エラー: cia/{cia} がありません。注入したいアプリと同名のCIAをciaフォルダに入れてください。中止しました。"\n'
                         f"goto done\nend\n"
                         f'echo "cia/{cia} を確認しました。これを注入します。"')
                assert menu in t, menu
                t = t.replace(menu, check, 1)
        t = t.replace("v1.9.0", f"v{VERSION}")
        for app_file in new_apps:
            old, new = len(old_apps[app_file]), len(new_apps[app_file])
            t = t.replace(f"0000000000{old:06X}", f"@@{app_file}@@")
        for app_file in new_apps:
            new = len(new_apps[app_file])
            t = t.replace(f"@@{app_file}@@", f"0000000000{new:06X}")
        for line in t.splitlines():
            assert line.count('"') % 2 == 0, line
        scripts[name] = t
        (CFW / "inject-pack/pack/gm9/scripts" / name).write_text(t)

    files = {}
    for name, data in new_apps.items():
        files[f"gm9/inject/{name}"] = data
    for name, t in scripts.items():
        files[f"gm9/scripts/{name}"] = t.encode()
    for v in VARIANTS:
        files[f"cia/{v[6]}"] = (CFW / "dist/SD/cia" / v[6]).read_bytes()
    files["README.md"] = README.encode()
    assert not any("InjectAll" in n or "RestoreAll" in n for n in files)
    out = CFW / f"inject-pack/InjectPack-{VERSION}.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for n, d in sorted(files.items()):
            z.writestr(n, d)
    data = out.read_bytes()
    print(out, len(data), hashlib.sha256(data).hexdigest())
    for n in sorted(files):
        print(" ", n, len(files[n]))


if __name__ == "__main__":
    main()
