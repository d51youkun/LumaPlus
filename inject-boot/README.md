# InjectAll / RestoreAll 一括注入ペイロード

注入パック v1.6.0。GodMode9 (GPL-3.0) のスクリプト自動実行モード
(SCRIPT_RUNNER) を基に、起動するだけで4アプリ全部を注入/復元する
`.firm` ペイロードを作る。

- `build.py`: 既存の注入/復元スクリプトから autorun を生成し、
  GodMode9 ソースに最小パッチ(書き込み許可の自動化、echo短時間表示、
  日本語フォント埋め込み、スプラッシュ表記)を当てて
  InjectAll.firm / RestoreAll.firm をビルドする
- `pack.py`: InjectPack-1.6.0.zip を組み立てる
  (boot.firm + ペイロード + .app 4種 + cia/ 4本 + 個別スクリプト)
- `autorun-inject.gm9` / `autorun-restore.gm9`: 生成された一括スクリプト

boot.firm として置いた場合は `gm9/inject/bootmode.txt` があるときだけ、
終わりに `gm9/inject/LumaPlus-boot.firm` を SD ルートへ戻す。
