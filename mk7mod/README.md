# MK7 Modランチャー (Luma+用)

マリオカート7向けの自作Modランチャー/パック基盤。CTGP-7のコード・素材・
コースデータは使っていない。任天堂の著作物(ROM・コース・音楽等)も同梱しない。
ユーザーが自分で置いたModファイルをSDから読み込み、Luma+の
ゲームパッチ/LayeredFS/プラグイン配置へ適用して起動する。
Luma+のビルド判定で弾く処理はない。オンライン対戦・チート防止回避も入れていない。

- 表示名「MK7 Modランチャー」、タイトルID `000400000F805000`
- ライセンス: GPL-3.0-or-later

## 使い方

1. FBIのQR読み取り等で `MK7Mod.cia` をインストールし、HOMEから起動
2. SDカードにModを置く:

   ```
   MK7Mod/mods/<Mod名>/romfs/...        LayeredFS差し替え
   MK7Mod/mods/<Mod名>/code.ips          (code.ups/code.bps/exheader.bin/locale.txtも可)
   MK7Mod/mods/<Mod名>/plugin/*.3gx      プラグイン
   MK7Mod/mods/<Mod名>/説明.txt          任意。1行目が画面に出る
   ```

3. A: 有効/無効(プロファイルに自動保存) / L・R: プロファイル1〜3切替
4. X: 適用のみ / Y: 適用してマリオカート7を起動
5. SELECT: 適用を全部解除(退避した元ファイルは復元される)

前提: Luma+の設定で「ゲームパッチを有効化」をONにすること。
プラグインを使うModはLuma+メニューでプラグインローダーもONにする。

## 仕組み

- 適用先は両対応で2か所に書く:
  `Luma+/タイトル別/<タイトルID>/` と `luma/titles/<タイトルID>/`
  (プラグインは `Luma+/プラグイン/<タイトルID>/` と `luma/plugins/<タイトルID>/`)
- 有効Modを一覧の順に重ねる。同じファイルを複数Modが持つ場合は後のModが勝つ
- 適用前に前回分を消し、元からあったファイルは `MK7Mod/backup/` へ退避して
  解除時に戻す。適用したファイルは `MK7Mod/applied.txt` に記録
- プロファイルは `MK7Mod/profile1.txt`〜`profile3.txt`(有効Mod名のリスト)
- マリオカート7は日本版/北米版/欧州版を自動検出する

## ビルド

```bash
source ~/workspace/3ds-cfw/toolchain/env.sh
cd app && python3 tools/make_assets.py && make
```

成果物は `dist/MK7Mod.cia` と `dist/MK7Mod.3dsx`。
