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

次の順で探し、最初に見つかったファイルを使います
(編集した内容も同じファイルへ保存されます)。

1. `/チート/<タイトルID>.txt`(タイトルIDは16桁の大文字16進)
2. `/cheats/<タイトルID>.txt`
3. プラグインデータ内の `cheats.txt`

どれも無い場合は `/チート/` フォルダが作られ、
新規コードは `/チート/<タイトルID>.txt` へ保存されます。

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

成果物は `default.3gx`(メモリサイズ5MiB、バージョン1.0.0)。
バージョン表記は `lumaplus.plgInfo` と `Sources/main.cpp` で揃えてあります。
