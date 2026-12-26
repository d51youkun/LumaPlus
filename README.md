# Luma+ 1.4.0

日本語まわりの使い勝手を強化した 3DS 向け CFW です。
**1.0.0は実機で設定画面・メニューの起動確認済み。1.1.0〜1.4.0自体は実機未確認です。** 導入前に NAND バックアップを必ず行ってください。
うまく起動しない場合は SD カードを抜けば本体側（CTRNAND）の従来 Luma で起動できます。

配布 ZIP は「空の SD でもそのまま使える完全パック」です。
Homebrew Launcher（`boot.3dsx`）、GodMode9、日本語 FBI まで同梱しています。

## 置き方（これだけ）

1. `LumaPlus-1.4.0.zip` を展開する（`LumaPlus-1.4.0` フォルダが1つ出てきます）
2. そのフォルダを開いて、**中身をまるごと SD カードのルートにコピー**する
   （`boot.firm`、`boot.3dsx`、`Luma+/`、`チート/`、`3ds/`、`cia/`、`config/`、
   `README.md`、`licenses/` が並んでいます。`README.md` と `licenses/` は SD に置かれても無害です）
3. 3DS を起動する。SELECT を押しながら電源 ON で設定画面が `Luma+ 1.4.0` 表記か確認する

- SD が空（`Nintendo 3DS` フォルダだけ）でもこれで使えます。
- **`Nintendo 3DS` フォルダは消さない・触らないでください。** ゲームとセーブが入っています。
  コピーで上書きされることはありません（同名のものが ZIP に入っていないため）。
- 既に `boot.firm` 等がある SD では上書きになります。元の `boot.firm` は先に PC へ退避してください。
- 従来の `/luma/` フォルダも読みます（日本語フォルダ優先）。既存の配置を移さなくても動きます。

## 同梱物と使い方

- `boot.firm`：Luma+ 本体。名前固定（boot9strap が探すため変更不可）
- `boot.3dsx`：Homebrew Launcher v2.4.4。Luma+メニューの「Homebrew Launcher」から起動。
  `config/ssl/cacert.pem` はその付属ファイルです
- `Luma+/ペイロード/GodMode9.firm`：GodMode9 v2.2.3（日本語化済み）。START を押しながら電源 ON で選んで起動。`gm9/` 配下は日本語言語ファイル・フォントです（既に言語設定があるSDでは上書きで日本語に置き換わります）
- `3ds/FBI-JP.3dsx`：日本語 FBI（Homebrew Launcher から起動）
- `cia/FBI-JP.cia`：日本語 FBI の CIA。FBI からインストールすると HOME メニューに入ります
  （既存 FBI を置き換えます。表示名「FBI 日本語版」、アプリ内更新は無効化済み）
- `Luma+/プラグイン/default.3gx`：日本語化プラグイン。Luma+メニュー（L＋下＋SELECT）で
  プラグインローダーを有効化し、ゲーム起動中に SELECT でメニューを開きます
- `cia/CheatStore.cia` / `3ds/CheatStore.3dsx`：チートストア。洋平のチート配布ソースから
  チートを検索してダウンロードし、Luma+本体側チート機能で読める場所へ配置します
- `cia/LumaPlusUpdater.cia`：Luma+ Updater。HOMEメニューからLuma+を最新版へ更新できるアプリ。
  **NANDに入れる方式**です（下記「Luma+ Updater」参照）
- `チート/<タイトルID>.txt`：チートコード（UTF-8、BOM 可）を置くとプラグインが読みます
- ゲーム別チートフォルダ：プラグインがゲームで起動すると `/チート/<ゲーム名> <タイトルID>/` を自動作成します。そこに `cheats.txt`（または任意の .txt）を入れれば最優先で読み込まれます。初回は使い方テンプレートが置かれます

## 機能

- ブランド表記を Luma+ に統一（設定画面に `Luma+ 1.4.0 設定` と表示）
- 日本語フォルダ対応：`/Luma+/` 配下の日本語サブフォルダを優先して読み、従来の `/luma/` も併読（両対応）
- 設定画面（SELECT起動）・チェインローダー（START起動）・例外画面・PIN画面・警告文まで日本語化
- Luma+メニュー（旧Rosalina）の全サブメニュー・ダイアログ・説明文を日本語化。クレジットは作者・洋平中心に書き直し
- 3GX プラグイン最新ローダー対応＋日本語化プラグイン同梱（`default.3gx`、チート txt の日本語名が文字化けしません）
- チート txt は `/チート/<タイトルID>.txt`（UTF-8、BOM 可）を最優先で読み込み
- eShop 無効化：設定画面で ON にすると eShop 本体とアプレットの起動をブロックし、HOME のアイコンも非表示にします（物理削除はしません。OFF＋再起動で元に戻ります。アイコン非表示が効かない場合は起動ブロックのみになります）
- 「安全に使用するために」を非表示：設定画面で ON にすると HOME から隠します（注入した古い FBI も見えなくなります。OFF＋再起動で復帰）
- アップデートを消す機能内蔵：Luma+メニュー → その他の設定 →「アップデートを消す...」
  - システム更新の待機データ（更新催促）を削除
  - ゲームの更新データ（SD 内 `0004000E` 系のみ）を選んで削除。本体・DLC・システム必須タイトルは対象外、確認画面必須
- 本体更新の待機データを自動で消す（1.3.0、既定ON）：ダウンロード済みのシステム更新
  待機データを起動後と定期的に自動削除し、更新催促が出ないようにします。
  設定画面「本体更新の待機データを自動で消す」でOFFにできます。ゲーム本体・セーブは対象外
- ソフト更新のおしらせを受け取らない（1.3.0、既定ON）：更新チェック担当（nim）を
  起動させず、更新サーバーやeショップへそもそも接続させません。「ソフト更新のおしらせ」
  自体が来なくなります。代わりにeショップからのダウンロード・本体更新もできなくなります。
  設定画面「ソフト更新のおしらせを受け取らない」でOFF＋再起動で元に戻ります
  （eShop無効化とは別項目です。あちらはeショップアプリの起動ブロック、こちらは背景の更新チェック遮断）
- 画面録画内蔵（1.4.0、既定ON）：プラグインローダー不要で、どのゲームでも
  L+十字キー下+START で録画開始、もう一度同じ入力で停止。動画はSD直下の
  `video/rec_日時.avi` に保存（両画面・15fps・MJPEG AVI・音声なし）。
  録画中は上画面右上に小さい赤マークが点滅します（動画には入りません）。
  設定画面「画面録画を有効化」でOFFにできます
- 起動高速化（1.3.0）：SDチェックでFAT全体を走査していた処理を廃止（大きいSDで数秒短縮見込み）、
  起動画面の表示待ちを最大0.5秒に制限（従来既定3秒）、警告・PIN後の固定待ちを短縮。
  nim遮断によりHOME起動時の更新チェック待ちも無くなります
- SD 保護：設定保存の原子化（tmp→同期→rename）と世代バックアップ（3世代、破損時自動復旧）、
  起動時 SD チェックと異常時の書き込み停止、ダンプ／ログの新規ファイル化とサイズ上限
- 日本語 FBI 同梱（CIA＋3dsx、アプリ内更新は無効化済み）
- Luma+ Updater 同梱：HOMEから最新リリースを確認して更新（SD側＋CTRNAND側、旧boot.firmは自動バックアップ、SHA256検証付き）

## SD カード配置（どこに何を入れるとどうなるか）

```
SD:/
├ boot.firm                 ← Luma+ 本体。名前固定
├ boot.3dsx                 ← Homebrew Launcher。名前固定
├ config/ssl/cacert.pem     ← Homebrew Launcher の付属ファイル
├ Luma+/
│  ├ 設定.ini               ← Luma+ の設定。初回起動・設定保存で自動生成される
│  ├ ペイロード/            ← .firm を入れると START 起動で選んで実行できる（GodMode9 同梱）
│  ├ プラグイン/
│  │  ├ default.3gx        ← 全ゲームで自動起動するプラグイン（同梱の日本語版）
│  │  └ <タイトルID>/      ← そのゲームだけのプラグイン。default より優先
│  ├ タイトル別/<タイトルID>/ ← code.ips 等のパッチ・romfs 差し替え・cheats.txt。そのゲームにだけ効く
│  ├ システムモジュール/     ← .cxi/.ips のシステムモジュール差し替え（上級者向け）
│  ├ スクリーンショット/     ← Luma+メニューで撮った画像の保存先
│  ├ ダンプ/               ← 例外・メモリダンプの保存先
│  └ バックアップ/          ← 設定の世代バックアップ（設定-1〜3.ini）と必須ファイル退避
├ チート/<タイトルID>.txt   ← チートコード（UTF-8）。プラグインが最優先で読む
├ cia/FBI-JP.cia            ← 日本語 FBI の CIA（インストール用）
├ cia/LumaPlusUpdater.cia   ← Luma+ Updater の CIA（NANDへインストール用）
├ cia/CheatStore.cia        ← チートストアの CIA（インストール用）
├ README.md / licenses/     ← この説明とライセンス一式（SD に置かれても無害）
├ 3ds/                      ← Homebrew Launcher 用アプリ（.3dsx）。名前固定
└ Nintendo 3DS/             ← ゲームとセーブ。名前固定、消さない・触らない
```

- 書き込み（設定・スクショ・ダンプ等）は日本語フォルダ側に行われます。
- チートの読み順：`/チート/` → `/Luma+/タイトル別/<TID>/cheats.txt` → `/cheats/` → `/luma/titles/<TID>/cheats.txt`
- チート txt は UTF-8 で保存してください（Shift_JIS / UTF-16 は文字化けします。BOM 付きは可）。

## Luma+ Updater（HOMEから更新）

HOMEメニューからLuma+を最新版へ更新できるアプリです。**NANDに入れる方式**なので、
SDカードが空でも・交換されてもHOMEに残ります。

### 入れ方

1. 日本語FBIで `cia/LumaPlusUpdater.cia` を開く
2. 「NANDにインストール」を選ぶ（このCIAはNAND用に作られています）
3. HOMEメニューに「Luma+ Updater」が表示されます

### 使い方

1. HOMEから「Luma+ Updater」を起動し、Aボタンで最新バージョンを確認
2. 新版があればAボタンで更新（Wi-Fi必須。ダウンロード進捗表示あり、Bで中断可）
3. 旧 `boot.firm` は `Luma+/バックアップ/` へ自動退避され、失敗時は元に戻ります
4. 本体側（CTRNAND）も更新するか確認が出ます。SDなしで起動する場合は「更新する」を選んでください
5. 再起動すると新しいLuma+になります

`チート/` とユーザーデータは上書きされません。Updater自体の更新は、
新しい配布パックの `cia/LumaPlusUpdater.cia` をFBIで再インストールしてください。

### 注意（NANDインストールについて）

- システムアプリ扱いのタイトル（`000400100F801000`）です。
  本体設定のデータ管理からは消せません。
- 削除する場合は、日本語FBIの「タイトル」一覧（NAND側）で
  `000400100F801000` を選んで削除するか、GodMode9で削除してください。
- NANDへの書き込みを伴うため、導入前にNANDバックアップを取ってください。

## 注意

- 日本語表示はサブセットフォントのため、収録外の漢字は豆腐になります。
- eShop 無効化は再起動後に反映されます。
- アップデート削除は元に戻せません。確認画面で対象をよく見てから実行してください。

## クレジット・ライセンス

- Luma3DS：LumaTeam ほか貢献者。GPLv3（`licenses/LICENSE-Luma3DS-GPLv3.txt`）
- Homebrew Launcher（hbmenu）v2.4.4：fincs / devkitPro。公式リリース
  （https://github.com/devkitPro/3ds-hbmenu ）の無改変同梱
- GodMode9 v2.2.3：d0k3。GPLv3（公式リリース https://github.com/d0k3/GodMode9 の無改変同梱。
  `licenses/LICENSE-GodMode9-GPLv3.txt`）
- CTRPluginFramework / libctrpf：Nanquitas、PabloMK7 ほか。独自ライセンス
  （無料配布での再配布・改変可。有料者限定配布は不可。`licenses/LICENSE-libctrpf.txt`）
- FBI：Steveice10、日本語化 yu_（Yu08083/FBI-JP）。MIT
  （`licenses/LICENSE-FBI-MIT.txt`、ほか stb_image / quirc のライセンス同梱）
- 日本語フォント：Noto 由来（OFL 表記はソース側に記載）
- Luma+ は LumaTeam および任天堂とは無関係の非公式フォークです。

## ソース構成とビルド

- CFW 本体：リポジトリルート（GPLv3）
- `plugin/libctrpf/`：日本語化した libctrpf フォーク
- `plugin/lumaplus-plugin/`：同梱プラグイン（default.3gx）のソース
- `fbi/FBI-JP/`：日本語 FBI（MIT、アプリ内更新無効化済み）
- `updater/`：Luma+ Updater（HOMEから更新するNANDタイトルアプリ、GPLv3）
- `licenses/`：同梱物のライセンス一式

ビルドには devkitARM（3ds-dev）・libctru・firmtool・makerom・bannertool が必要です。
各コンポーネントのフォルダで `make` すると成果物が生成されます。
リリース資産 `LumaPlus-1.4.0.zip` は、展開すると `LumaPlus-1.4.0` フォルダが1つ出てきて、
その中身をまるごと SD ルートにコピーすれば使える完全パックです。
Homebrew Launcher と GodMode9 は公式リリースの無改変同梱です。

## 公開について

- 配布は無料です。libctrpf のライセンス条件により、有料者限定での配布はしません。
