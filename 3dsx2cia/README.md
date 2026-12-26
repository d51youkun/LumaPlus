# 3dsx→CIA変換

SDカード内の `.3dsx` ファイルを選ぶと、3DS本体上でCIAに変換して
`sdmc:/cia/<元の名前>.cia` に保存するアプリ。変換したCIAはFBIで
インストールするとHOMEメニューから起動できる。

## 使い方

1. FBIのQRコード読み取り等で `3dsx2CIA.cia` をインストールする
2. HOMEから「3dsx→CIA変換」を起動する
3. ファイルブラウザで変換したい `.3dsx` を選んでA
4. 確認画面でAを押すと変換が始まり、`cia` フォルダに保存される
5. FBIでそのCIAをインストールする

同名のCIAが既にある場合は上書き確認が出る。

## 仕組み

- 3dsxのコード/ロデータ/データセグメントを読み込み、hbloaderと
  同じ手順で再配置を適用してExeFS `.code`(無圧縮)にする
- ExHeaderは広い権限(全SVC、hbloader相当のサービス一覧、
  FSアクセス全許可)で生成する
- アイコン/名前は3dsx内蔵SMDHを流用。無い場合はファイル名で生成
- RomFSは3dsx内の生RomFSをIVFCハッシュツリーで包んで入れる
- タイトルIDはファイル名のCRC32から生成(`00040000-00F8xxxx`)。
  同じ名前の3dsxは同じタイトルIDになる(上書きインストール可能)
- 証明書/チケット/TMDはmakeromの偽署名テンプレート流用。
  Luma+等の署名パッチがあるCFW前提

## 限界

- 実機未確認(v1.0.0)
- セグメント合計96MB超の3dsxは変換できない(メモリ不足になる場合あり)
- hbloader経由で渡される引数(argv)やサービス上書きに依存する
  アプリは、CIA起動時に挙動が変わる場合がある
- バナーは共通テンプレート(変換元アプリ固有のバナーにはならない)
- タイトルIDが既存の自作アプリと衝突する可能性がある
  (ファイル名が違うのに同じIDになった場合は上書きになる)

## ビルド

devkitARM + libctru + citro2d/3d + makerom + bannertool が必要。

```bash
make        # 3dsx2CIA.3dsx と 3dsx2CIA.cia を生成
```

テンプレート(`source/templates.h`)は
`tools/gen_templates.py` で再生成できる。

ライセンス: GPL-3.0-or-later
