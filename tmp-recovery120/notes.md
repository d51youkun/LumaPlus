Luma+ 1.5.16向けに書き直し(2026-12-27)。Macの「書類/3DS復旧用」はこの中身で置き換え。起動のたびInjectAllが出る問題用。実機未確認。

- 通常のGodMode9ペイロードを Luma+/ペイロード と luma/payloads 両方へ同梱(START→チェインローダーでGodMode9を選べる)
- gm9/scripts/LumaPlus-FixCtrnand.gm9: 本体(CTRNAND)ルートのboot.firmをSDのLuma+ 1.5.16で置き換え、旧本体boot.firm退避+ハッシュ照合
- boot.firm/iderped.firm = Luma+ 1.5.16、ZIPはルート構成(中身全部をSDルートへ)
- 手順はREADME参照
