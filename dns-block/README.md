# 更新ブロックDNS (DnsBlock) v1.0.3

WiFi設定3スロット全部のDNSを90DNSに書き換えて、「ソフト更新のおしらせ」を止めるアプリです。
DNSを変えるだけで、他の機能はそのままです。nim遮断と違い本体が固まりません。

## 使い方

1. 起動すると接続先ごとの現在のDNSが表示されます。
2. **Aボタン**で全接続先を90DNS(優先 `163.172.141.219` / 代替 `207.246.121.77`)に変更します。
3. 再起動してください。新しい更新のおしらせが来なくなります。
4. **Yボタン**でDNSを自動取得に戻せます。**Xボタン**でブロック確認(名前解決テスト)ができます。

90DNSは任天堂サーバーへの通信をブロックする公開DNSです。
eShop・オンライン対戦も止まります(通常の通信やhomebrewの通信はそのまま使えます)。
既に受け取った待機データがある場合は、先に「本体更新を消す」で消してください。

## 仕組み

ac:i サービスの LoadNetworkSetting / SetNetworkAutoDNSSetting /
SetNetworkIpPrimaryDNS / SetNetworkIpSecondaryDNS / UpdateNetworkSetting /
FlushNetworkSetting で書き換えます。

## ビルド

```sh
source ~/workspace/3ds-cfw/toolchain/env.sh
make -C app
```

成果物: `dist/DnsBlock.cia` / `dist/DnsBlock.3dsx`
(UniqueId `0xF80A0`、タイトルID `000400000F80A000`、ProductCode `CTR-P-CLDB`)

実機未確認です。

v1.0.3: IP設定のバッファ記述子修正(静的→マップド、0xD9001830対策)、
自動DNS取得の読み取り修正、失敗箇所表示と読み戻し検証を追加。
