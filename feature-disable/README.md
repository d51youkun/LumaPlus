# 機能無効化 (Luma+用)

システム機能の無効化/有効化を切り替えるCIAアプリ。日本語UI。

- 表示名「機能無効化」、タイトルID `000400000F809000`
- ライセンス: GPL-3.0-or-later
- **実機未確認**

## 切り替え項目

SDの `Luma+/設定.ini`（無ければ `luma/config.ini` を確認）の `[misc]` キーを
読み書きします。設定ファイルがどちらも無ければ `Luma+/設定.ini` を新規作成します。
保存前の内容は同じ場所の `.bak` に残ります。**変更は再起動後に反映されます。**

| 項目 | キー | キーが無い場合の既定 |
|---|---|---|
| eShopを無効化 | `disable_eshop` | OFF |
| ソフト更新のおしらせを受け取らない | `block_update_notification` | ON |
| 本体更新の待機データを自動で消す | `auto_delete_system_update` | ON |
| 「安全に使用するために」を非表示 | `hide_health_and_safety` | OFF |

注意: eShopへLuma Switcherを注入している場合、「eShopを無効化」をONにすると
Luma Switcherが起動しません。OFFのままにしてください。

## 使い方

1. FBIのQR読み取り等で `FeatureDisable.cia` をインストールし、HOMEから起動
   （注入パックでは「ニンテンドー3DSサウンド」アイコンから起動）
2. 上下で項目を選んでAでON/OFF切替（すぐ保存されます）
3. 終了して再起動すると反映されます

## ビルド

```bash
source ~/workspace/3ds-cfw/toolchain/env.sh
cd app && python3 tools/make_assets.py && make
```

成果物は `dist/FeatureDisable.cia` と `dist/FeatureDisable.3dsx`。
