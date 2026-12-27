#!/usr/bin/env python3
"""復旧パック v1.5.0: Luma+ 1.5.16 + アプリ全部 + 個別注入のみ。一括注入(InjectAll)は含めない。"""
import hashlib, re, zipfile
from pathlib import Path
CFW = Path(__file__).resolve().parent.parent
VERSION = "1.5.0"

FIX_SCRIPT = r'''# Luma+ CTRNAND boot.firm fix v1.5.0
set SUCCESSMSG "完了しました。再起動してください。"
echo "================================\n  本体boot.firmをLuma+へ v1.5.0\n================================\n本体(CTRNAND)ルートのboot.firmを\nSDルートのLuma+ boot.firmで\n置き換えます。"
if not find 0:/boot.firm NULL
echo "エラー: SDルートにboot.firmがありません。中止しました。"
goto done
end
shaget 0:/boot.firm SDSHA
echo "SD boot.firmハッシュ:\n$[SDSHA]"
ask "本体(CTRNAND)のboot.firmをLuma+に置き換えますか？"
cp -n 1:/boot.firm 0:/gm9/backup-ctrnand-boot.firm
allow -a 1:/
cp -w -n 0:/boot.firm 1:/boot.firm
shaget 1:/boot.firm CTRSHA
if not chk $[SDSHA] $[CTRSHA]
echo "エラー: 書き込み確認に失敗しました。\nSD: $[SDSHA]\n本体: $[CTRSHA]"
goto done
end
for 0:/luma/payloads InjectAll*.firm
rm -o -s $[FORPATH]
next
for 0:/luma/payloads RestoreAll*.firm
rm -o -s $[FORPATH]
next
echo "本体boot.firmをLuma+に置き換えました。\nハッシュ確認OK:\n$[CTRSHA]\n再起動してください。"
@done
'''

README = f"""# Luma+ 復旧パック v{VERSION} (Luma+ 1.5.16向け・全部入り)

2026-12-27書き直し。これを入れれば前の状態に戻せる全部入り。
Macの「書類/3DS復旧用」フォルダは、このZIPの中身で置き換えてください
(日付が古いものは使わない)。
**一括注入(InjectAll)は廃止・含めていません。注入は1つ1つ個別に。**
**実機未確認**
v1.5.0: SD版CIA埋め込み注入ランチャー(注入パックv2.0.0)を反映。ネット取得なしで導入可。注入はciaフォルダの同名CIAを見て行う。

## 中身

- `boot.firm` / `boot.3dsx` = Luma+ 1.5.16 + Homebrew Launcher
- `Luma+/` プラグイン・GodMode9ペイロード・バージョン.txt
- `luma/payloads/GodMode9.firm` 通常GodMode9
- `3ds/` チートストア・日本語FBI (3dsx)
- `cia/` アプリ全部: 改造ストア / Luma+ Updater / チートストア /
  日本語FBI / 3dsx→CIA変換 / SpeedyFTP日本語版 / MK7 Mod /
  時刻同期 / Luma Switcher / 本体更新を消す / 機能無効化 /
  更新ブロックDNS / YouTube / Webブラウザ
- `gm9/inject/*.app` 注入用5種 + `gm9/scripts/` 個別注入・個別復元・
  本体boot.firm置き換えスクリプト
- `config/ssl/cacert.pem`

## 手順

1. ZIPを解凍し、中身全部をSDルートへ上書きコピー(フォルダごと入れない。
   `gm9`は結合で上書きし、`gm9/inject/backup/`は消さない)
2. 電源ONでHOMEへ行くか確認。SELECT押しながら起動でLuma+ 1.5.16表記確認
3. アプリは日本語FBIで `cia/` のCIAを1つずつインストール
4. 注入はSTART押しながら起動→GodMode9→HOME→Scripts...→
   LumaPlus-Inject で**1つずつ**選んで実行(終わるたび再起動して確認)
5. 起動のたびInjectAllが出る場合は、同じくGodMode9の
   LumaPlus-FixCtrnand を実行して本体boot.firmをLuma+に置き換え
6. 注入を戻す時は LumaPlus-Restore で1つずつ

注意: SDの `Luma+/ペイロード/` と `luma/payloads/` に古い
InjectAll/RestoreAllが残っていたら手で消してください。
"""

def strip_both(script: bytes) -> bytes:
    text = script.decode()
    # Remove @menu_*_Both section up to next @menu_
    text = re.sub(r"@menu_\w*_Both\n.*?(?=@menu_)", "", text, flags=re.S)
    assert "Both" not in text
    text = text.replace("v2.0.0", "v1.5.0")
    for line in text.splitlines():
        assert line.count('"') % 2 == 0, line
    return text.encode()

def main():
    boot = (CFW/"dist/SD/boot.firm").read_bytes()
    assert hashlib.sha256(boot).hexdigest().startswith("834b40da"), "boot.firm is not Luma+ 1.5.16"
    files = {}
    # dist/SD 全部 (Luma+本体・プラグイン・GodMode9・3ds・cia一部・gm9言語)
    for p in sorted((CFW/"dist/SD").rglob("*")):
        if p.is_file():
            files[str(p.relative_to(CFW/"dist/SD"))] = p.read_bytes()
    # GodMode9 を luma/payloads にも
    files["luma/payloads/GodMode9.firm"] = files["Luma+/ペイロード/GodMode9.firm"]
    # cia 全部
    cias = {
        "cia/AppStore.cia": "app-store/dist/AppStore.cia",
        "cia/LumaPlusUpdater.cia": "updater/LumaPlusUpdater.cia",
        "cia/3dsx2CIA.cia": "3dsx2cia/3dsx2CIA.cia",
        "cia/SpeedyFTP-JP.cia": "speedyftp-ja/dist/SpeedyFTP-JP.cia",
        "cia/MK7Mod.cia": "mk7mod/dist/MK7Mod.cia",
        "cia/TimeSync.cia": "timesync/dist/TimeSync.cia",
        "cia/UpdateDelete.cia": "update-delete/dist/UpdateDelete.cia",
        "cia/YouTube.cia": "youtube/dist/YouTube.cia",
    }
    for dst, src in cias.items():
        files[dst] = (CFW/src).read_bytes()
    # 個別注入用 .app + スクリプト (InjectPack 2.0.0 から、個別のみ・CIA埋め込み)
    with zipfile.ZipFile(CFW/"inject-pack/InjectPack-2.0.0.zip") as z:
        for n in z.namelist():
            if n.startswith("gm9/inject/") and n.endswith(".app"):
                files[n] = z.read(n)
        files["gm9/scripts/LumaPlus-Inject.gm9"] = strip_both(z.read("gm9/scripts/LumaPlus-Inject.gm9"))
        files["gm9/scripts/LumaPlus-Restore.gm9"] = strip_both(z.read("gm9/scripts/LumaPlus-Restore.gm9"))
    files["gm9/scripts/LumaPlus-FixCtrnand.gm9"] = FIX_SCRIPT.encode()
    for line in FIX_SCRIPT.splitlines():
        assert line.count('"') % 2 == 0, line
    files["README.md"] = README.encode()
    files["バージョン.txt"] = f"復旧パック v{VERSION} / Luma+ 1.5.16向け全部入り / 個別注入のみ / 2026-12-27\n".encode()
    assert not any("InjectAll" in n or "RestoreAll" in n for n in files), [n for n in files if "All" in n]
    out = CFW/f"recovery/RecoveryPack-{VERSION}.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for n, d in sorted(files.items()):
            z.writestr(n, d)
    data = out.read_bytes()
    print(out, len(data), hashlib.sha256(data).hexdigest())
    for n in sorted(files):
        print(" ", n, len(files[n]))

if __name__ == "__main__":
    main()
