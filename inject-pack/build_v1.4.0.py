#!/usr/bin/env python3
"""Inject Pack v1.4.0: FeatureDisable v1.1.0 (no effective items; empty menu)
into 3DS Sound. Other injections kept."""
import hashlib, struct, shutil, zipfile
from pathlib import Path
ROOT=Path(__file__).resolve().parent; PACK=ROOT/"pack"
INJ=PACK/"gm9"/"inject"; SCR=PACK/"gm9"/"scripts"
SOUND_ID=0x0004001000020500; OFFS=(0x108,0x118,0x3C8,0x400,0x800)
data=(ROOT.parent/"feature-disable"/"dist"/"FeatureDisable.cia").read_bytes()
hdr,typ,ver,cert,ticket,tmd,meta,content=struct.unpack('<IHHIIIIQ',data[:0x20])
al=lambda x:(x+63)//64*64
off=al(hdr)+al(cert)+al(ticket)+al(tmd)
ncch=bytearray(data[off:off+content]); assert ncch[0x100:0x104]==b'NCCH'
for o in OFFS: ncch[o:o+8]=struct.pack('<Q',SOUND_ID)
ncch[0x18F]=0x05
ncch[0x160:0x180]=hashlib.sha256(bytes(ncch[0x200:0x600])).digest()
for o in OFFS: assert struct.unpack('<Q',ncch[o:o+8])[0]==SOUND_ID
assert hashlib.sha256(bytes(ncch[0x200:0x600])).digest()==bytes(ncch[0x160:0x180])
(INJ/"FeatureDisable-Sound.app").write_bytes(bytes(ncch))
size=len(ncch); print("app",size,f"{size:06X}",hashlib.sha256(bytes(ncch)).hexdigest())
for name in ["LumaPlus-Inject.gm9","LumaPlus-Restore.gm9"]:
    lines=(SCR/name).read_text().splitlines(True)
    out=[]
    for ln in lines:
        if "abandoned in v1.3.1" in ln or "removed in v1.3.1" in ln:
            out.append(ln)
        else:
            out.append(ln.replace("v1.3.1","v1.4.0"))
    t="".join(out)
    t=t.replace("fset $[TMDPATH]@B0C:8 0000000000024400",
                f"fset $[TMDPATH]@B0C:8 0000000000{size:06X}")
    (SCR/name).write_text(t)
# README head
readme=(PACK/"README.md").read_text()
head="""# Luma+ 注入パック v1.4.0

- **機能無効化 v1.1.0** → HOMEの「ニンテンドー3DSサウンド」アイコンから起動（日本版3DSサウンド `0004001000020500`）
- **Luma Switcher** → 「ニンテンドーeShop」から起動（変更なし）
- **チートストア** → 「ダウンロードプレイ」から起動（変更なし）
- **日本語FBI** → 「思い出記録帳」から起動（変更なし）

## v1.4.0の変更（効かない項目を削除）

Luma+ 1.5.6で「安全に使用するために」非表示も削除され、無効化系の機能は
全て無くなりました。機能無効化アプリは切り替え項目が空になり、その旨だけを
表示します（設定ファイルには触りません）。注入手順・復元（Restore Sound）は
従来通り。**実機未確認**

### FTPで上書きすべきファイル一覧（v1.4.0）

- `gm9/scripts/LumaPlus-Inject.gm9`
- `gm9/scripts/LumaPlus-Restore.gm9`
- `gm9/inject/FeatureDisable-Sound.app`
- `gm9/inject/LumaSwitcher-eShop.app`
- `gm9/inject/CheatStore-DLPlay.app`
- `gm9/inject/FBI-JP-ActivityLog.app`

`gm9/inject/backup/` は上書き・削除しないでください。

### 手順（機能無効化だけ・3DSサウンドへ）

1. 上記6ファイルをFTPで上書き
2. START押しながら電源ONでGodMode9 → HOME → Scripts... → **LumaPlus-Inject**（冒頭に v1.4.0 表示を確認）
3. **Inject FeatureDisable Sound Only** → 注入先（0004001000020500）を確認してA
4. 「機能無効化の書き込みを確認しました」を確認して再起動
5. HOMEの3DSサウンドアイコンから起動し、「切り替えられる項目はありません」と出るか確認

---

"""
if not readme.startswith("# Luma+ 注入パック v1.4.0"):
    (PACK/"README.md").write_text(head+readme)
    (ROOT/"README.md").write_text(head+readme)
dist=ROOT/"dist"/"InjectPack-1.4.0"
if dist.exists(): shutil.rmtree(dist)
shutil.copytree(PACK,dist)
zpath=ROOT/"InjectPack-1.4.0.zip"
with zipfile.ZipFile(zpath,"w",zipfile.ZIP_DEFLATED) as z:
    for p in sorted(dist.rglob("*")):
        if p.is_file(): z.write(p,Path("InjectPack-1.4.0")/p.relative_to(dist))
print(zpath,zpath.stat().st_size,hashlib.sha256(zpath.read_bytes()).hexdigest())
