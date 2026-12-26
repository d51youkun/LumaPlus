# Luma+ 標準プラグイン (default.3gx)

Luma+に同梱する空プラグインです。SELECTキーでメニューが開き、
アクションリプレイ形式のチートtxtを読み込んで実行できます。
メニューUIは日本語化されています。

このフォルダのソース(main.cpp / Makefile / lumaplus.plgInfo / 3gx.ld)は
Luma+用に書き起こしたもので、BlankTemplateのコードは使っていません。
リンクするライブラリは隣の `../libctrpf/`(CTRPluginFramework、
The Pixellizer Group)のLuma+フォークです。ライセンスは
`../libctrpf/LICENSE.txt` のとおりで、改変点は
`../libctrpf/LUMAPLUS_CHANGES.md` にまとめてあります。
無料配布のみ可(有料者限定配布は不可)という条件に注意してください。

## 配置

```
/Luma+/プラグイン/default.3gx
```

従来の `/luma/plugins/default.3gx` に置いても動きます。
プラグインのデータ(設定・背景・効果音)は、プラグイン自身の場所を
基準に `ActionReplay/<タイトルID>/` へ作られます。

## チートtxt

ゲームでプラグインが起動すると、そのゲーム用のフォルダが
自動で作られます(例: `/チート/マリオカート7 0004000000030600/`)。
ゲーム名はSMDHから取得します(日本語名優先。取れない場合は
タイトルIDだけのフォルダになります)。そこにチートのtxtを
入れるだけで読み込まれます。

次の順で探し、最初に見つかったファイルを使います
(編集した内容も同じファイルへ保存されます)。

1. `/チート/<ゲーム名> <タイトルID>/` 内のtxt
   (`cheats.txt` 優先、無ければ名前順で最初の `.txt`)
2. `/チート/<タイトルID>.txt`(タイトルIDは16桁の大文字16進)
3. `/cheats/<タイトルID>.txt`
4. プラグインデータ内の `cheats.txt`

どれも無い場合は、ゲーム用フォルダに使い方テンプレートの
`cheats.txt` が置かれ、新規コードはそこへ保存されます。
テンプレートのまま(チート未記入)の `cheats.txt` は、
従来の場所にあるチートファイルを覆い隠しません。
フォルダ名の末尾がタイトルIDと一致する既存フォルダがあれば、
名前が変わっていてもそのフォルダを再利用します。

文字コードは **UTF-8** で書いてください(BOM付きも読めます)。
Shift_JISやUTF-16は文字化けします。日本語のチート名・フォルダ名は
本体の共有システムフォントで表示されます。

書式の例:

```
[++フォルダ名++]
[チート名]
XXXXXXXX YYYYYYYY
{注釈}

[--]
```

## ビルド

```sh
source ../../toolchain/env.sh
# 先に libctrpf をビルドしておく
make -C ../libctrpf/Library lib/libctrpf.a
make
```

成果物は `default.3gx`(メモリサイズ5MiB、バージョン1.1.0)。
バージョン表記は `lumaplus.plgInfo` と `Sources/main.cpp` で揃えてあります。
