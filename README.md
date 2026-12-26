# Luma+ 1.0.0

日本語まわりの使い勝手を強化した 3DS 向け CFW です。
**実機未確認の第1段ビルドです。** 導入前に NAND バックアップと、元の `boot.firm` の退避を必ず行ってください。
うまく起動しない場合は SD カードを抜けば本体側（CTRNAND）の従来 Luma で起動できます。

## 機能

- ブランド表記を Luma+ に統一（設定画面に `Luma+ 1.0.0` と表示）
- 日本語フォルダ対応：`/Luma+/` 配下の日本語サブフォルダを優先して読み、従来の `/luma/` も併読（両対応）
- Rosalina メニューの日本語化（日本語グリフ描画入り。収録外の漢字は豆腐「□」になります）
- 3GX プラグイン最新ローダー対応＋日本語化プラグイン同梱（`default.3gx`、チート txt の日本語名が文字化けしません）
- チート txt は `/チート/<タイトルID>.txt`（UTF-8、BOM 可）を最優先で読み込み
- eShop 無効化：設定画面で ON にすると eShop 本体とアプレットの起動をブロック（物理削除はしません。OFF＋再起動で元に戻ります。HOME のアイコンは残ります）
- アップデートを消す機能内蔵：Rosalina → その他の設定 →「アップデートを消す...」
  - システム更新の待機データ（更新催促）を削除
  - ゲームの更新データ（SD 内 `0004000E` 系のみ）を選んで削除。本体・DLC・システム必須タイトルは対象外、確認画面必須
- SD 保護：設定保存の原子化（tmp→同期→rename）と世代バックアップ（3世代、破損時自動復旧）、
  起動時 SD チェックと異常時の書き込み停止、ダンプ／ログの新規ファイル化とサイズ上限
- 日本語 FBI 同梱（CIA＋3dsx、アプリ内更新は無効化済み）

## 導入手順

1. SD カードの元の `boot.firm` を PC に退避する
2. この配布物の `SD/` の中身を SD カードのルートにそのままコピーする（上書き）
3. 3DS を起動し、SELECT を押しながら電源 ON で設定画面が `Luma+ 1.0.0` 表記か確認する
4. 日本語 FBI は、HOME メニューから使いたい場合は `FBI-JP.cia` を既存 FBI 等でインストール
   （既存 FBI を置き換えます。表示名「FBI 日本語版」）。
   インストールせず使う場合は Homebrew Launcher から `3ds/FBI-JP.3dsx` を起動
5. プラグインを使う場合は Rosalina（L＋下＋SELECT）でプラグインローダーを有効化し、
   ゲーム起動中に SELECT でプラグインメニューを開く

## SD カード配置（どこに何を入れるとどうなるか）

```
SD:/
├ boot.firm                 ← Luma+ 本体。名前固定（boot9strap が探すため変更不可）
├ boot.3dsx                 ← Homebrew Launcher（従来のものをそのまま使用。名前固定）
├ Luma+/
│  ├ 設定.ini               ← Luma+ の設定。初回起動・設定保存で自動生成される
│  ├ ペイロード/            ← .firm を入れると START 起動の chainloader で選んで実行できる（GodMode9 等）
│  ├ プラグイン/
│  │  ├ default.3gx        ← 全ゲームで自動起動するプラグイン（同梱の日本語版）
│  │  └ <タイトルID>/      ← そのゲームだけのプラグイン。default より優先
│  ├ タイトル別/<タイトルID>/ ← code.ips 等のパッチ・romfs 差し替え・cheats.txt。そのゲームにだけ効く
│  ├ システムモジュール/     ← .cxi/.ips のシステムモジュール差し替え（上級者向け）
│  ├ スクリーンショット/     ← Rosalina で撮った画像の保存先
│  ├ ダンプ/               ← 例外・メモリダンプの保存先
│  └ バックアップ/          ← 設定の世代バックアップ（設定-1〜3.ini）と必須ファイル退避
├ チート/<タイトルID>.txt   ← チートコード（UTF-8）。プラグインが最優先で読む
├ 3ds/                      ← Homebrew Launcher 用アプリ（.3dsx）。名前固定
└ Nintendo 3DS/             ← ゲームとセーブ。名前固定、触らない
```

- 従来の `/luma/` フォルダも読みます（日本語フォルダ優先）。既存の配置を移さなくても動きます。
  書き込み（設定・スクショ・ダンプ等）は日本語側に行われます。
- チートの読み順：`/チート/` → `/Luma+/タイトル別/<TID>/cheats.txt` → `/cheats/` → `/luma/titles/<TID>/cheats.txt`
- チート txt は UTF-8 で保存してください（Shift_JIS / UTF-16 は文字化けします。BOM 付きは可）。

## 注意

- arm9 の設定画面（SELECT 起動）は英語のままです（フォント制約のため。第2段で対応予定）。
- 日本語表示はサブセットフォントのため、収録外の漢字は豆腐になります。
- eShop 無効化は再起動後に反映されます。
- アップデート削除は元に戻せません。確認画面で対象をよく見てから実行してください。

## クレジット・ライセンス

- Luma3DS：LumaTeam ほか貢献者。GPLv3（`licenses/LICENSE-Luma3DS-GPLv3.txt`）
- CTRPluginFramework / libctrpf：Nanquitas、PabloMK7 ほか。独自ライセンス
  （無料配布での再配布・改変可。有料者限定配布は不可。`licenses/LICENSE-libctrpf.txt`）
- FBI：Steveice10、日本語化 yu_（Yu08083/FBI-JP）。MIT
  （`licenses/LICENSE-FBI-MIT.txt`、ほか stb_image / quirc のライセンス同梱）
- 日本語フォント：Noto 由来（OFL 表記はソース側に記載）
- Luma+ は LumaTeam および任天堂とは無関係の非公式フォークです。

## ソース構成とビルド

- リポジトリルート：Luma+ 本体（GPLv3）
- `plugin/libctrpf/`：日本語化した libctrpf フォーク
- `plugin/lumaplus-plugin/`：同梱プラグイン（default.3gx）のソース
- `fbi/FBI-JP/`：日本語 FBI（MIT、アプリ内更新無効化済み）

ビルドには devkitARM（3ds-dev）・libctru・firmtool・makerom・bannertool が必要です。
本体はリポジトリルート、プラグインと FBI は各フォルダで `make` すると成果物が生成されます。
配布ZIPには SD 配置一式＋FBI-JP.cia＋ライセンス＋README が入っています。

## 配布について

- 配布は無料です。libctrpf のライセンス条件により、有料者限定での配布はしません。
