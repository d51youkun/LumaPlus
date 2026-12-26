# アプリストア (AppStore)

洋平の自作3DSアプリを、3DSだけで探して落とせるストア。

- ソース(一覧): https://app-store.by-youhei.workers.dev/ (index: `/index.json`)
- アプリ: 表示名「アプリストア」、タイトルID `000400000F804000`
- ライセンス: GPL-3.0-or-later

## 使い方(実機)

1. FBIのQR読み取り等で `AppStore.cia` をインストールし、HOMEから「アプリストア」を起動
2. 一覧からアプリを選んでAで詳細
3. **A: ダウンロードしてインストール** — そのままインストール完了し、HOMEにアイコンが出る(FBI不要)
4. Y: `sdmc:/cia/` へ保存のみ / X: アンインストール / 一覧でX: 検索、Y: 更新チェック

導入済み・更新ありはAMの実測(タイトルID+バージョン)で表示する。
パック(ZIP)はインストール対象外で保存のみ。

## 構成

- `app/` — 3DSアプリ本体(CIA+3dsx)。ビルド: `source ~/workspace/3ds-cfw/toolchain/env.sh && cd app && make`
- `source/` — 配布ソース(Cloudflare Worker)。`data/apps.json` が台帳
- `dist/` — ビルド成果物

## アプリの追加・公開手順(メタモン運用)

1. アプリをビルドし、GitHubリリース(別タグ推奨)にCIA単体資産を添付、QRも出す
2. ソースへ登録して公開:

```bash
cd ~/workspace/3ds-cfw/app-store/source
python3 publish.py add --id <id> --name "<アプリ名>" --description "<説明>" \
  --version 1.0.0 --url <CIA直接URL> --title-id <16桁> \
  --cia-version <(major<<10)|(minor<<4)|micro> --publish
```

既存id指定で更新になる。sha256/sizeはURL先を実際に取得して自動計算・検証される。
Workerは一覧JSONと案内ページのみ配信(KV不使用)。
