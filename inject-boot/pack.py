#!/usr/bin/env python3
"""注入パック v1.8.1 ZIP 組み立て。"""
import hashlib
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
PACK = CFW / "inject-pack" / "pack"
VERSION = "1.8.1"
TOP = f"InjectPack-{VERSION}"

README = f"""# Luma+ 注入パック v{VERSION} 一括注入 boot.firm

**起動するだけで5アプリ全部の注入が終わります。** GodMode9スクリプトの
個別選択はありません。**実機未確認**

- チートストア → ダウンロードプレイ
- 日本語FBI → 思い出記録帳
- Luma Switcher → eShop
- 機能無効化 → ニンテンドー3DSサウンド
- Webブラウザ → インターネットブラウザー

## 手順(boot.firm方式・推奨)

1. ZIPを解凍し、出てきたファイル全部をSDルートへコピー
   (フォルダごと入れない。SDルートに直接 boot.firm が来る形。
   `boot.firm` が一括注入ペイロードに置き換わります)
   ※解凍フォルダをそのままSDに入れると動きません
2. 電源ON。冒頭に「Luma+ 一括注入 v{VERSION}」と出て、自動で全部注入します
   (確認・許可コンボなし。最後の結果表示はAで進むか、3秒で自動再起動)
3. 終わりに `boot.firm` は自動でLuma+ 1.5.16に戻り、再起動してHOMEが出ます
4. HOMEの各アイコンから起動するか確認してください

注意: SDの `boot.firm` はLuma+ 1.5.16に戻ります。それより新しい版を
使っていた場合は、注入後にUpdater等で更新し直してください。
本体(CTRNAND)の `boot.firm` は触りません。

## 手順(チェインローダー方式)

SDルートの `boot.firm` を置き換えたくない場合は、パック内の
`boot.firm` と `gm9/inject/bootmode.txt` をコピーせず、
START押しながら電源ON → **InjectAll-1.8.1** を選んでください。
(バージョンなしの InjectAll が出る場合は古いペイロードです。選ばないでください)
同じく自動で全部注入して再起動します。

## バックアップと復元

- 注入前に元の `.app` / `.tmd` を `gm9/inject/backup/` へ自動保存
  (既存バックアップは上書きしません)
- 書き込み後はハッシュ照合し、結果を最後に表示します
- 全部戻す: START押しながら電源ON → **RestoreAll-1.8.1**
  (バックアップから5アプリ全部を自動復元)
- 個別に戻す: GodMode9 → Scripts... → LumaPlus-Restore

## 同梱物

- `boot.firm` / `Luma+/ペイロード/InjectAll.firm`: 一括注入ペイロード
- `Luma+/ペイロード/RestoreAll.firm`: 一括復元ペイロード
- `gm9/inject/*.app`: 注入ランチャー5種
- `gm9/inject/LumaPlus-boot.firm`: 注入後に戻すLuma+ 1.5.16
- `gm9/scripts/`: 従来の個別注入/復元スクリプト(予備)
- `cia/`: SD版CIA5本(チートストア / FBI-JP / LumaSwitcher / FeatureDisable / LumaBrowser)

注入側は薄いランチャーで、実体はSD版CIAです。以後の更新はCIAを
入れるだけです。更新確認は起動直後の画面でL+十字キー↑(受付表示・結果画面はAで進む)。

ペイロードはGodMode9 (GPL-3.0) のスクリプト自動実行モードを
基にしています。
"""


def luma_plus_boot() -> bytes:
    z = zipfile.ZipFile(CFW / "LumaPlus-1.5.16.zip")
    name = [n for n in z.namelist() if n.endswith("/boot.firm")][0]
    data = z.read(name)
    assert hashlib.sha256(data).hexdigest().startswith("834b40da")
    return data


def main():
    inject = (ROOT / "dist/InjectAll.firm").read_bytes()
    restore = (ROOT / "dist/RestoreAll.firm").read_bytes()
    files = {
        "README.md": README.encode(),
        "boot.firm": inject,
        "Luma+/ペイロード/InjectAll.firm": inject,
        "Luma+/ペイロード/RestoreAll.firm": restore,
        f"Luma+/ペイロード/InjectAll-{VERSION}.firm": inject,
        f"Luma+/ペイロード/RestoreAll-{VERSION}.firm": restore,
        "luma/payloads/InjectAll.firm": inject,
        "luma/payloads/RestoreAll.firm": restore,
        f"luma/payloads/InjectAll-{VERSION}.firm": inject,
        f"luma/payloads/RestoreAll-{VERSION}.firm": restore,
        "gm9/inject/LumaPlus-boot.firm": luma_plus_boot(),
        "gm9/inject/bootmode.txt": b"bootmode\n",
    }
    for app in ("CheatStore-DLPlay.app", "FBI-JP-ActivityLog.app",
                "LumaSwitcher-eShop.app", "FeatureDisable-Sound.app",
                "WebBrowser-Browser.app"):
        files[f"gm9/inject/{app}"] = (PACK / "gm9/inject" / app).read_bytes()
    for scr in ("LumaPlus-Inject.gm9", "LumaPlus-Restore.gm9"):
        text = (PACK / "gm9/scripts" / scr).read_text(encoding="utf-8")
        files[f"gm9/scripts/{scr}"] = text.replace("v1.7.0", f"v{VERSION}").replace("v1.8.0", f"v{VERSION}").encode()
    for cia in ("CheatStore.cia", "FBI-JP.cia", "LumaSwitcher.cia", "FeatureDisable.cia", "LumaBrowser.cia"):
        files[f"cia/{cia}"] = (CFW / "dist/SD/cia" / cia).read_bytes()
    out = CFW / "inject-pack" / f"InjectPack-{VERSION}.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in files.items():
            z.writestr(name, data)
    data = out.read_bytes()
    print(out, len(data), hashlib.sha256(data).hexdigest())
    with zipfile.ZipFile(out) as z:
        for n in z.namelist():
            print(" ", n)


if __name__ == "__main__":
    main()
