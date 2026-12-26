注入パック v1.0.5。チートストア注入は実機確認済み、FBI側は実機未確認。

## 修正（HOMEがErrDispで落ちた問題）

v1.0.4適用後の再起動でHOMEメニュー（menu）が ErrDisp generic / 0xc8804478 で落ちました。原因は日本語FBI .app のID差し替え漏れで、AccessDescriptor内のACIコピー（0x800）が元のFBI（000400000F800100）のままでした。v1.0.5で注入先IDに統一しました（N3DS/O3DS両方）。あわせて content内の迷子 .app（TMDが参照する実ファイル以外）を注入／復元時に削除します。

## 復旧手順（HOMEが落ちる状態から）

1. START押しながら電源ONでGodMode9起動
2. v1.0.5の5ファイルをSDへ上書き（FTP不可ならSDをPC/iPadに挿してコピー）
3. GodMode9 → Scripts... → LumaPlus-Restore → Restore Health and Safety
4. 再起動してHOME起動を確認
5. GodMode9 → LumaPlus-Inject → Inject FBI-JP Only（v1.0.5表示を確認）
6. 再起動して日本語FBI起動を確認

上書きファイル: gm9/scripts/LumaPlus-Inject.gm9、gm9/scripts/LumaPlus-Restore.gm9、gm9/inject/CheatStore-DLPlay.app、gm9/inject/FBI-JP-HS-N3DS.app、gm9/inject/FBI-JP-HS-O3DS.app。gm9/inject/backup/ は触らないでください。
