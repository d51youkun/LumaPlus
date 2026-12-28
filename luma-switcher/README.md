# Luma Switcher

Luma+ と本家Luma3DS の `boot.firm` を切り替える、3DS向けの
ファイル切り替えツール。

公式Lumaの `boot.firm` は同梱・再配布しない。公式配布元
(Luma3DS/Luma3DS)からその場でダウンロードするか、ユーザーが自分で
SDカードに置いたファイルを使う。CTGP-7等の判定回避や
公式ビルド偽装はしない。あくまで、置いた `boot.firm` ファイルを
差し替えるだけのツールである。

- 表示名「Luma Switcher」、タイトルID `000400000F807000`、
  ProductCode `CTR-P-CLSW`、バージョン 1.1.1
- ライセンス: GPL-3.0-or-later

## 使い方

1. `LumaSwitcher.cia` をFBI等でインストールし、HOMEから起動
   (3dsx版はHomebrew Launcherから)
2. **L**: Luma+最新版を取得 / **R**: 本家Luma最新版を取得 /
   **SELECT**: 両方取得 (Wi-Fi必須。ダウンロード進捗表示、SHA256検証つき。
   スロットへ自動配置されるので手動配置は不要)
   手動で置く場合はSDカードにスロット用ファイルを置く
   (`LumaSwitcher-sample-1.1.0.zip` をSDルートに展開すると
   フォルダ構成ができる。アプリ起動時にもフォルダは自動作成される):

   ```
   LumaSwitcher/luma-plus/boot.firm   Luma+用スロット
   LumaSwitcher/luma/boot.firm        本家Luma用スロット
   ```

   どちらか一方だけでも使える。本家Lumaの `boot.firm` は
   公式配布物から自分で用意すること。
3. 起動すると現在の状態が表示される:
   SDルート `boot.firm` と本体(CTRNAND)ルート `/boot.firm` の
   SHA256を各スロットと比較し、「現在: Luma+ / 本家Luma / 不明」を
   SD・本体別に表示する。スロット未配置なら置き場所を案内する。
4. **A**: Luma+へ切り替え / **Y**: 本家Lumaへ切り替え
   (確認画面あり。**B**でキャンセル)
5. **X**: 再判定 / **START**: 終了
6. 切り替え後は再起動すると反映される。

## 仕組み・安全性

- 切り替え前に現在のSD・本体 `boot.firm` を
  `LumaSwitcher/backup/boot-sd-日時.firm` /
  `boot-ctrnand-日時.firm` へバックアップする。
  バックアップできない場合は切り替えに入らない。
- スロットの `boot.firm` は先頭 `FIRM` マジックと
  サイズ100KB〜4MBを検証し、異常なら切り替えを中止する。
- SDルートとCTRNANDルートの両方を
  tmpファイル書き込み → 読み戻しSHA256検証 → rename置換 →
  commit → 読み戻しSHA256検証、の順で置き換える。
- 途中で失敗したらバックアップから自動でロールバックし、
  日本語でエラーを表示する。ロールバックにも失敗した場合は
  `backup/` から手動で戻すよう案内する。

注意: 切り替えるのは `boot.firm` 本体だけ。設定フォルダ
(`luma/` / `Luma+/`) はそのまま残る。

## ビルド

```bash
source ~/workspace/3ds-cfw/toolchain/env.sh
cd app && python3 tools/make_assets.py && make
```

成果物は `dist/LumaSwitcher.cia` と `dist/LumaSwitcher.3dsx`。
