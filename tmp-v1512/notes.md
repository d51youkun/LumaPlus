画面共有&WEB操作を追加しました。実機未確認。

- どのソフトでも **L+R+十字キー下** で開始/停止(HOME・ゲーム中OK)
- ブラウザで https://3dsweb.by-youhei.workers.dev/ を開くと両画面が見えて操作できます(パスワードなし)
- Joy-Con/コントローラー、キーボード(A/B/X/Y/L/Rキー=同名ボタン、矢印=十字キー、QWSD=スライドパッド、Enter=START、Backspace=SELECT、H=HOME)、画面ボタン、下画面タップ=タッチ
- 開始時にURLとQRコードを表示(Bで閉じても共有は続きます、Xで停止)。30分で自動停止
- 注意: 共有中はURLを知っている人なら誰でも操作できます。終わったら必ず停止してください
- Muse用API: GET /api/frame.jpg、GET /api/status、POST /api/input {"press":"A","ms":200}
- その他メニュー「画面共有(WEB操作)」からも開始できます
- 手動更新は boot.firm をSDルートとCTRNANDルート両方へ置き換え
