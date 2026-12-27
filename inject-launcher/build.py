#!/usr/bin/env python3
"""注入ランチャー4種をビルドし、注入パック v1.7.0 を生成する。

注入側は薄いランチャーにし、実体はSD版CIA。起動時に改造ストアを確認して
未導入/旧版ならCIAを入れてからSD版を起動するので、以後の更新は
CIAを入れるだけ(注入やり直し不要)になる。
アイコン/バナー/ロゴは従来の注入.appから移植し、HOMEの見た目を維持する。
"""
import hashlib, os, shutil, struct, subprocess, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
APP = ROOT / "app"
INJ = CFW / "inject-pack" / "pack" / "gm9" / "inject"
SCR = CFW / "inject-pack" / "pack" / "gm9" / "scripts"
OFFS = (0x108, 0x118, 0x3C8, 0x400, 0x800)

VARIANTS = [
    # target, title, desc, name, store_id, sd_tid, cia_file, inject_id, app_file, meta_dir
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
]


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
    """ExeFSを再構築する(.code/banner/icon/logo)。RomFSは無い前提。"""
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


def build_variant(v):
    target, title, desc, name, store_id, sd_tid, cia_file, inj_id, app_file, meta = v
    # アイコン/バナー素材を配置(FBIは移植で上書きされるので仮素材)
    if meta:
        for f in ("icon.png", "banner.png", "banner.wav"):
            shutil.copy(meta / f, APP / "meta" / f)
    else:
        shutil.copy(CFW / "fbi/FBI-JP/meta/icon_3ds.png", APP / "meta/icon.png")
        shutil.copy(CFW / "cheat-store/app/meta/banner.png", APP / "meta/banner.png")
        shutil.copy(CFW / "cheat-store/app/meta/banner.wav", APP / "meta/banner.wav")
    for f in ("icon.icn", "banner.bnr"):
        p = APP / "meta" / f
        if p.exists():
            p.unlink()
    (APP / "source" / "launcher_config.h").write_text(
        f'#define LAUNCHER_NAME "{name}"\n#define STORE_ID "{store_id}"\n'
        f'#define TARGET_TID 0x{sd_tid:016X}ULL\n#define CIA_FILE "{cia_file}"\n')
    defs = ""
    env = dict(os.environ)
    _ = subprocess.run(["bash", "-c",
                    f"source {CFW}/toolchain/env.sh && make clean >/dev/null && "
                    f"make LAUNCHER_TARGET={target} LAUNCHER_TITLE='{title}' "
                    f"LAUNCHER_DESC='{desc}' LAUNCHER_DEFS='{defs}'"],
                   cwd=APP, env=env, capture_output=True, text=True)
    if _.returncode != 0:
        print(_.stdout[-3000:], _.stderr[-3000:]); raise SystemExit(1)
    cia = (APP / f"{target}.cia").read_bytes()
    ncch = extract_ncch(cia)
    # 従来.appからアイコン/バナー/ロゴを移植(HOMEの見た目維持)
    with zipfile.ZipFile(CFW / "inject-pack" / "InjectPack-1.4.0.zip") as z:
        old = z.read(f"InjectPack-1.4.0/gm9/inject/{app_file}")
    old_files = exefs_entries(old)
    files = exefs_entries(bytes(ncch))
    for k in ("banner", "icon", "logo"):
        if k in old_files:
            files[k] = old_files[k]
    ncch = rebuild_exefs(ncch, files)
    # 注入先IDへ差し替え
    for o in OFFS:
        ncch[o:o + 8] = struct.pack('<Q', inj_id)
    ncch[0x18F] = 0x05
    ncch[0x160:0x180] = hashlib.sha256(bytes(ncch[0x200:0x600])).digest()
    for o in OFFS:
        assert struct.unpack('<Q', ncch[o:o + 8])[0] == inj_id
    assert hashlib.sha256(bytes(ncch[0x200:0x600])).digest() == bytes(ncch[0x160:0x180])
    eo = struct.unpack('<I', ncch[0x1A0:0x1A4])[0] * 0x200
    assert hashlib.sha256(bytes(ncch[eo:eo + 0x200])).digest() == bytes(ncch[0x1C0:0x1E0])
    old_size = len(old)
    (INJ / app_file).write_bytes(bytes(ncch))
    print(app_file, len(ncch), f"{len(ncch):06X}",
          hashlib.sha256(bytes(ncch)).hexdigest(), "old", old_size)
    return old_size, len(ncch)


def main():
    sizes = {}
    for v in VARIANTS:
        sizes[v[8]] = build_variant(v)
    # スクリプト更新: バージョン+ TMDサイズ(旧サイズ文字列を一括置換、二段)
    for name in ("LumaPlus-Inject.gm9", "LumaPlus-Restore.gm9"):
        t = (SCR / name).read_text()
        t = t.replace("v1.5.0", "v1.7.0")
        for app_file, (old, new) in sizes.items():
            t = t.replace(f"0000000000{old:06X}", f"@@{app_file}@@")
        for app_file, (old, new) in sizes.items():
            t = t.replace(f"@@{app_file}@@", f"0000000000{new:06X}")
        (SCR / name).write_text(t)
    # README冒頭
    pack_readme = CFW / "inject-pack" / "pack" / "README.md"
    readme = pack_readme.read_text()
    head = """# Luma+ 注入パック v1.7.0

- **注入側は薄いランチャーになりました**。実体はSD版CIAで、HOMEのアイコン
  (ダウンロードプレイ=チートストア / 思い出記録帳=日本語FBI /
  eShop=Luma Switcher / 3DSサウンド=機能無効化)から起動すると、
  改造ストアを確認して未導入・旧版ならCIAを自動で入れてから起動します。
- **以後の更新はCIAを入れるだけ**です(改造ストア / FBIのQR / アプリストア)。
  注入のやり直しは不要です。オフラインでも導入済みならそのまま起動します。
- **L+十字キー↑**でアップデート確認と強制更新ができます(起動直後の画面で押してもOK、受付表示が出ます)。結果画面はAで進みます。
- 初回だけ、このパックで注入し直してください(従来通りGodMode9スクリプト)。
  復元(Restore)も従来通りです。**実機未確認**

### FTPで上書きすべきファイル一覧（v1.7.0）

- `gm9/scripts/LumaPlus-Inject.gm9`
- `gm9/scripts/LumaPlus-Restore.gm9`
- `gm9/inject/FeatureDisable-Sound.app`
- `gm9/inject/LumaSwitcher-eShop.app`
- `gm9/inject/CheatStore-DLPlay.app`
- `gm9/inject/FBI-JP-ActivityLog.app`

`gm9/inject/backup/` は上書き・削除しないでください。

### 手順

1. 上記6ファイルをFTPで上書き
2. START押しながら電源ONでGodMode9 → HOME → Scripts... → **LumaPlus-Inject**
   （冒頭に v1.7.0 表示を確認）→ 注入したい項目を実行
3. 再起動してHOMEのアイコンから起動。初回はSD版CIAを自動取得して起動します

---

"""
    if readme.startswith("# Luma+ 注入パック"):
        readme = readme.split("\n---\n", 1)[-1].lstrip("\n")
    if True:
        pack_readme.write_text(head + readme)
        (CFW / "inject-pack" / "README.md").write_text(head + readme)
    dist = CFW / "inject-pack" / "dist" / "InjectPack-1.7.0"
    if dist.exists():
        shutil.rmtree(dist)
    shutil.copytree(CFW / "inject-pack" / "pack", dist)
    zpath = CFW / "inject-pack" / "InjectPack-1.7.0.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(dist.rglob("*")):
            if p.is_file():
                z.write(p, Path("InjectPack-1.7.0") / p.relative_to(dist))
    print(zpath, zpath.stat().st_size, hashlib.sha256(zpath.read_bytes()).hexdigest())


if __name__ == "__main__":
    main()
