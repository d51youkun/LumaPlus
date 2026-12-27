InjectAll起動時にautorun.gm9 line 7 unclosed quotesで止まる問題を修正。実機未確認。

- 原因: 冒頭echoの引用符内に実改行が入っていた(GM9文字列は1行、改行は
)
- 修正: 
エスケープに統一、引用符が奇数個の行があるとビルドが落ちるチェック追加。RestoreAllも同じ修正

- InjectPack-1.7.1.zip の中身をまるごとSDルートへコピーして電源ON
- 冒頭に「Luma+ 一括注入 v1.7.1」と出て自動で全部注入
- 終わりに boot.firm は自動でLuma+ 1.5.16に戻って再起動
- cia/ にSD版CIA4本同梱
