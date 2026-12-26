# Luma+ Updater

HOMEメニューからLuma+を最新版へ更新するアプリです。

## 仕組み

1. GitHub（d51youkun/LumaPlus）のリリース一覧から、本体タグ（`vX.Y.Z`）の
   最新版を確認し、現在のバージョン（SDの `Luma+/バージョン.txt`）と比較します。
   Updater自身のリリース（`updater-vX.Y.Z`）は対象にしません。
2. 現在のLuma+が初代（1.0.0）またはバージョン不明（旧パックで
   `バージョン.txt` が無い）のときは、バージョン比較で弾かず
   強制的に最新版へアップデートできます。
3. 新版があれば配布ZIPをWi-Fi経由でダウンロードし、SHA256を検証します。
4. 旧 `boot.firm` を `Luma+/バックアップ/` へ退避してから、ZIPの中身
   （`boot.firm`、`Luma+/` 配下、`gm9/`、`boot.3dsx`、`config/`、`cia/`）を
   SDへ展開します。`チート/` とユーザーデータは上書きしません。
5. 本体側（CTRNANDルート `/boot.firm`）も更新します
   （旧ファイルはSDへバックアップ）。
6. 失敗時は旧 `boot.firm` へ戻します。再試行もできます。

証明書検証は3DS標準の手段が無いため無効化し、代わりにGitHub APIの
SHA256ダイジェストでダウンロードファイルの完全性を検証しています。

## インストール

日本語FBIの「ネットワークインストール」→「QRコードを読み取る」で、
リリースのQRコードを読み取るのが簡単です。`LumaPlusUpdater.cia` を
SDに入れてFBIでインストールしても同じです。HOMEに「Luma+ Updater」が
表示されます。

`LumaPlusUpdater-NAND.cia` はNANDタイトル版です。未暗号化のままでは
HOMEに表示されないため、通常はSD版（`LumaPlusUpdater.cia`）を使ってください。

## ビルド

devkitARM + libctru + portlibs（curl / mbedtls / jansson / minizip / citro2d）が
必要です。`make` でNAND版CIAと `.3dsx` が生成されます。SD版CIAは
`meta/updater-sd.rsf` を使ってmakeromで生成します。


## フォールバック: boot.firmだけSDルートへ（v1.0.8）

自動更新で表示が変わらない場合の予備方式です。起動画面で **Xボタン** を
押すと、最新リリースの `boot.firm` 単体だけをダウンロードして
SDルートの `sdmc:/boot.firm` を直接置換します（旧ファイルは
`Luma+/バックアップ/` へ残します）。本体（CTRNAND）へはGodMode9で
入れてください（手順はアプリ画面にも表示されます）。

1. 電源を切り、STARTを押しながら電源ON → GodMode9を選んで起動
   （ペイロードは `Luma+/ペイロード/GodMode9.firm`）
2. `[0:] SDCARD` の `boot.firm` でY（コピー）
3. `[1:] SYSNAND CTRNAND` のルートでY（貼り付け→上書き。
   書き込みロック解除は画面の指示通り）
4. STARTで再起動し、SELECT起動でバージョン表記を確認

## ライセンス

GPL-3.0-or-later（Luma+本体と同一）。作者: 洋平
