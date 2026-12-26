# Luma+ Updater

HOMEメニューからLuma+を最新リリースへ更新するアプリです。
NANDタイトル（システムアプリ扱い、タイトルID `000400100F801000`）として
インストールされるため、SDカードが空でも・交換されてもHOMEに残ります。

## 仕組み

1. GitHub（d51youkun/LumaPlus）の最新リリースを確認し、現在のバージョン
   （SDの `Luma+/バージョン.txt`）と比較します。
2. 新版があれば配布ZIPをWi-Fi経由でダウンロードし、SHA256を検証します。
3. 旧 `boot.firm` を `Luma+/バックアップ/` へ退避してから、ZIPの中身
   （`boot.firm`、`Luma+/` 配下、`gm9/`、`boot.3dsx`、`config/`、`cia/`）を
   SDへ展開します。`チート/` とユーザーデータは上書きしません。
4. 本体側（CTRNAND `rw/luma/boot.firm`）も、確認のうえで更新できます
   （旧ファイルはSDへバックアップ）。
5. 失敗時は旧 `boot.firm` へ戻します。再試行もできます。

証明書検証は3DS標準の手段が無いため無効化し、代わりにGitHub APIの
SHA256ダイジェストでダウンロードファイルの完全性を検証しています。

## インストール（NANDへ入れる）

1. 配布パックの `cia/LumaPlusUpdater.cia` を日本語FBIで開く
2. 「NANDにインストール」を選ぶ（このCIAはNAND用に作られているため、
   SDではなく本体へ入ります）
3. HOMEメニューに「Luma+ Updater」が表示されます

### 注意

- システムアプリ扱いのタイトルです。本体設定のデータ管理からは消せません。
- 削除する場合は、日本語FBIの「タイトル」一覧（NAND側）で
  `000400100F801000` を選んで削除するか、GodMode9で削除してください。
- NANDへの書き込みを伴うため、導入前にNANDバックアップを取ってください。
- Updater自体の更新は、新しい配布パックの `cia/LumaPlusUpdater.cia` を
  FBIで再インストールしてください（上書きされます）。

## ビルド

devkitARM + libctru + portlibs（curl / mbedtls / jansson / minizip / citro2d）が
必要です。`make` で `LumaPlusUpdater.cia` と `.3dsx` が生成されます。

## ライセンス

GPL-3.0-or-later（Luma+本体と同一）。作者: 洋平
