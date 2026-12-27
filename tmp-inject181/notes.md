置き換わらない問題の修正版。実機未確認。

- 原因: ZIPにトップフォルダがあり、フォルダごとSDへ入れると boot.firm がルートに来ない。autorunはペイロードfirm内蔵なので gm9/scripts 上書きだけでは変わらない。旧InjectAllペイロードも残っていた
- ZIPはルート構成に変更: 解凍して出てきたファイル全部をSDルートへコピー(フォルダごと入れない)
- ペイロードは InjectAll-1.8.1 / RestoreAll-1.8.1 のバージョン付き名でも同梱し、Luma+/ペイロード と luma/payloads 両方へ配置。無印名も新版で上書き
- 実行時に旧無印ペイロード(luma/payloads とCTRNAND側)を削除
- 5アプリ一括注入、終わりに boot.firm はLuma+ 1.5.16へ自動復帰、cia/ にSD版CIA5本同梱
