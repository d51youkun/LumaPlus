# YouTube (3DS用自作アプリ) v1.0.0

本家3DS YouTubeはサービス終了しているため、自作で再生できる形にしたアプリです。
**実機未確認。**

## 使い方

- 起動すると急上昇を表示
- 上下: 選択 / **A: 再生** / **Y: 検索** / **R: 急上昇** / **SELECT: ホーム**
- **X: ログイン** — QRコードを読むか、スマホで google.com/device を開いて
  表示されたコードを入力。ログイン後は **L: 登録チャンネル** が使えます
- 再生中: **A: 一時停止/再開** / **B: 戻る**
- START: 終了

## 仕組み

- 検索・急上昇・登録チャンネル: Innertubeを本体から直接取得し、
  失敗時は中継Worker / Pipedへフォールバック
- ログイン: google.com/device方式 (OAuthデバイスフロー)。トークンは
  `sdmc:/YouTube/token.txt` に保存
- 再生: Piped経由の360p MP4 (H.264+AAC) をダウンロードして、
  映像はMVDハードウェアデコード (New 3DS)、音声はFAAD2でAACデコード。
  予備経路としてInnertube adaptive (H.264映像+Opus音声) もあります
- ダウンロードした動画は `sdmc:/YouTube/cache/` に保存され再利用されます
- 音声再生には `sdmc:/3ds/dspfirm.cdc` が必要です (無い場合は映像のみ)

## 注意

- New 3DS / New 3DS LL向けです (MVDはNew 3DS専用)
- 再生前に動画を全編ダウンロードするため、長い動画は待ち時間が長くなります
- YouTube側の仕様変更で取得・再生できなくなる場合があります

## ビルド

```sh
source ~/workspace/3ds-cfw/toolchain/env.sh
python3 app/tools/make_assets.py
make -C app   # dist/YouTube.cia / dist/YouTube.3dsx
```

UniqueId `0xF80D0`、ProductCode `CTR-P-CLYT`

## ライセンス

GPL-3.0-or-later。AACデコードにFAAD2 (GPLv2) を同梱しています
(`app/source/faad/COPYING.faad2`)。
