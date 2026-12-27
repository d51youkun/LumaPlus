#!/usr/bin/env python3
"""復旧パック v1.2.0: 通常GodMode9 + CTRNAND boot.firm置き換え。"""
import hashlib, zipfile
from pathlib import Path
CFW = Path(__file__).resolve().parent.parent
VERSION = "1.2.0"
SCRIPT = r'''# Luma+ CTRNAND boot.firm fix v1.2.0
set SUCCESSMSG "完了しました。再起動してください。"
echo "================================\n  本体boot.firmをLuma+へ v1.2.0\n================================\n本体(CTRNAND)ルートのboot.firmを\nSDルートのLuma+ boot.firmで\n置き換えます。\nInjectAllが毎回出る問題用です。"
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
echo "本体boot.firmをLuma+に置き換えました。\nハッシュ確認OK:\n$[CTRSHA]\n再起動してInjectAllが出ないか\n確認してください。"
@done
'''
README = f"""# Luma+ 復旧パック v{VERSION}

Luma+ 1.5.16向け復旧パック(2026-12-27書き直し)。
Macの「書類/3DS復旧用」フォルダは、このZIPの中身で置き換えてください(日付が古いものは使わない)。
起動のたびにInjectAll(GodMode9)が出て失敗してHOMEへ行く問題用。
**実機未確認**

## 手順

1. ZIPを解凍し、中身全部をSDルートへ上書きコピー(フォルダごと入れない)
   - `boot.firm` = Luma+ 1.5.16
   - `Luma+/ペイロード/GodMode9.firm` = 通常のGodMode9(InjectAllではない)
2. STARTを押しながら電源ON → チェインローダーで **GodMode9** を選ぶ
   (InjectAll / RestoreAll は選ばない)
3. HOMEボタン → Scripts... → **LumaPlus-FixCtrnand** を実行
4. 「本体boot.firmをLuma+に置き換えました」が出たら再起動
5. InjectAllが出ずHOMEへ行けば完了。SELECT押しながら起動で
   Luma+ 1.5.16表記も確認。SDを抜いて起動してもHOMEへ行ければ本体側も正常

## 手動でやる場合

GodMode9で `[0:] SDCARD` の `boot.firm` でY(コピー) →
`[1:] SYSNAND CTRNAND` ルートでY(貼り付け・上書き)。

注意: SDの `Luma+/ペイロード/` に古いInjectAll.firmが残っている場合は
手で消してください(チェインローダーで間違えて選ばないため)。
本体の旧boot.firmは `gm9/backup-ctrnand-boot.firm` に退避されます。
"""
def main():
    boot = (CFW/"dist/SD/boot.firm").read_bytes()
    assert hashlib.sha256(boot).hexdigest().startswith("834b40da")
    gm9 = (CFW/"dist/SD/Luma+/ペイロード/GodMode9.firm").read_bytes()
    files = {
        "README.md": README.encode(),
        "バージョン.txt": "復旧パック v1.2.0 / Luma+ 1.5.16向け / 2026-12-27\n".encode(),
        "boot.firm": boot,
        "iderped.firm": boot,
        "Luma+/ペイロード/GodMode9.firm": gm9,
        "luma/payloads/GodMode9.firm": gm9,
        "gm9/scripts/LumaPlus-FixCtrnand.gm9": SCRIPT.encode(),
    }
    for p in ("gm9/languages/ja.frf","gm9/languages/ja.trf","gm9/languages/en.trf",
              "gm9/support/font.frf","gm9/support/language.trf"):
        files[p] = (CFW/"dist/SD"/p).read_bytes()
    # quote parity check per line
    for line in SCRIPT.splitlines():
        assert line.count('"') % 2 == 0, line
    out = CFW/f"recovery/RecoveryPack-{VERSION}.zip"
    with zipfile.ZipFile(out,"w",zipfile.ZIP_DEFLATED) as z:
        for n,d in files.items(): z.writestr(n,d)
    data = out.read_bytes()
    print(out, len(data), hashlib.sha256(data).hexdigest())
    with zipfile.ZipFile(out) as z:
        for n in z.namelist(): print(" ",n)
if __name__ == "__main__": main()
