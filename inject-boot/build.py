#!/usr/bin/env python3
"""InjectAll / RestoreAll ペイロード生成 (注入パック v1.8.1)。

GodMode9 (GPL-3.0) の SCRIPT_RUNNER モードを使い、autorun.gm9 を
VRAM に埋め込んだ .firm を作る。起動するだけで5アプリ全部を
注入/復元する。個別選択・確認ask・書き込み許可コンボは無し
(許可は AUTO_UNLOCK + ui.h パッチで自動、echo は短時間表示のみ)。

boot.firm として SD ルートに置いた場合は、gm9/inject/bootmode.txt
があるときだけ、終わりに gm9/inject/LumaPlus-boot.firm を
0:/boot.firm へ戻してから再起動する(ループ防止)。
"""
import hashlib
import os
import re
import shutil
import subprocess
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
PACK = CFW / "inject-pack" / "pack"
SCR = PACK / "gm9" / "scripts"
INJ = PACK / "gm9" / "inject"
GM9SRC = CFW / "godmode9-ja" / "src"
VERSION = "1.8.1"

INJECT_SECTIONS = [
    # (label, 表示名, .appファイル)
    ("menu_Inject_CheatStore_Only", "チートストア", "CheatStore-DLPlay.app"),
    ("menu_Inject_FBI-JP_ActivityLog_Only", "日本語FBI", "FBI-JP-ActivityLog.app"),
    ("menu_Inject_LumaSwitcher_eShop_Only", "Luma Switcher", "LumaSwitcher-eShop.app"),
    ("menu_Inject_FeatureDisable_Sound_Only", "機能無効化", "FeatureDisable-Sound.app"),
    ("menu_Inject_WebBrowser_Browser_Only", "Webブラウザ", "WebBrowser-Browser.app"),
]
RESTORE_SECTIONS = [
    ("menu_Restore_DownloadPlay", "ダウンロードプレイ", None),
    ("menu_Restore_Activity_Log", "思い出記録帳", None),
    ("menu_Restore_eShop", "eShop", None),
    ("menu_Restore_Sound", "3DSサウンド", None),
    ("menu_Restore_Browser", "インターネットブラウザー", None),
]

BOOTMODE_RESTORE = """if find 0:/gm9/inject/bootmode.txt NULL
echo "boot.firmをLuma+に戻します。"
cp -w -n 0:/gm9/inject/LumaPlus-boot.firm 0:/boot.firm
shaget 0:/gm9/inject/LumaPlus-boot.firm BOOTSHA1
shaget 0:/boot.firm BOOTSHA2
if chk $[BOOTSHA1] $[BOOTSHA2]
echo "boot.firmの復帰を確認しました。\\nハッシュ: $[BOOTSHA2]"
else
echo "エラー: boot.firmの復帰確認に失敗しました。\\nSDルートのboot.firmを手動でLuma+に戻してください。"
end
rm -o -s 0:/gm9/inject/bootmode.txt
end
"""

CLEANUP_OLD = """rm -o -s 0:/luma/payloads/InjectAll.firm
rm -o -s 0:/luma/payloads/RestoreAll.firm
rm -o -s 1:/rw/luma/payloads/InjectAll.firm
rm -o -s 1:/rw/luma/payloads/RestoreAll.firm
"""

def extract_section(text: str, label: str) -> str:
    m = re.search(rf"^@{re.escape(label)}\n(.*?)(?=^@|\Z)", text, re.M | re.S)
    assert m, label
    return m.group(1).strip("\n")


def transform(body: str, idx: int, app_file, ok_marker: str) -> str:
    lines = []
    for line in body.splitlines():
        if line.startswith("ask "):
            continue  # 確認なしで一括実行
        line = line.replace("v1.7.0", f"v{VERSION}")
        if app_file and line.startswith("fset $[TMDPATH]@B0C:8 "):
            size = (INJ / app_file).stat().st_size
            line = f"fset $[TMDPATH]@B0C:8 {size:016X}"
        if line.strip() == "goto done":
            line = f"goto next{idx}"
        lines.append(line)
        if ok_marker in line and line.startswith("echo "):
            lines.append(f'set OK{idx} "OK"')
    return "\n".join(lines)


def make_autorun(kind: str) -> str:
    if kind == "inject":
        src = (SCR / "LumaPlus-Inject.gm9").read_text(encoding="utf-8")
        sections = INJECT_SECTIONS
        ok_marker = "書き込みを確認しました"
        title = "Luma+ 一括注入"
        head = (
            "5アプリ全部を注入します。\\n"
            "チートストア→ダウンロードプレイ\\n"
            "日本語FBI→思い出記録帳\\n"
            "Luma Switcher→eShop\\n"
            "機能無効化→3DSサウンド\\n"
            "Webブラウザ→インターネットブラウザー\\n"
            "バックアップは gm9/inject/backup/ に保存します。"
        )
    else:
        src = (SCR / "LumaPlus-Restore.gm9").read_text(encoding="utf-8")
        sections = RESTORE_SECTIONS
        ok_marker = "復元を確認しました"
        title = "Luma+ 一括復元"
        head = (
            "5アプリ全部を元に戻します。\\n"
            "ダウンロードプレイ / 思い出記録帳\\n"
            "eShop / 3DSサウンド / ブラウザ\\n"
            "バックアップ gm9/inject/backup/ から復元します。"
        )
    out = [f"# {title} v{VERSION} autorun (GodMode9 scriptrunner)"]
    out.append(f'set SUCCESSMSG "完了しました。再起動します。"')
    for i in range(1, 6):
        out.append(f'set OK{i} "NG"')
    out.append(
        f'echo "================================\\n  {title} v{VERSION}\\n'
        f'================================\\n{head}"'
    )
    for i, (label, name, app_file) in enumerate(sections, 1):
        body = extract_section(src, label)
        # DLプレイ注入/復元には注入元・バックアップ存在確認を補う
        if kind == "inject" and i == 1:
            body = (
                "if not find 0:/gm9/inject/CheatStore-DLPlay.app NULL\n"
                'echo "エラー: 注入元 CheatStore-DLPlay.app がありません。中止しました。"\n'
                "goto done\nend\n" + body
            )
        if kind == "restore" and i == 1:
            body = (
                "if not find 0:/gm9/inject/backup/DLPlay-orig.app NULL\n"
                'echo "エラー: バックアップ DLPlay-orig.app がありません。復元を中止しました。"\n'
                "goto done\nend\n"
                "if not find 0:/gm9/inject/backup/DLPlay-orig.tmd NULL\n"
                'echo "エラー: バックアップ DLPlay-orig.tmd がありません。復元を中止しました。"\n'
                "goto done\nend\n" + body
            )
        out.append(f"@step{i}")
        out.append(transform(body, i, app_file, ok_marker))
        out.append(f"@next{i}")
    names = " / ".join(f"{name}: $[OK{i}]" for i, (_, name, _) in enumerate(sections, 1))
    out.append(CLEANUP_OLD.rstrip())
    out.append(BOOTMODE_RESTORE.rstrip())
    out.append(
        f'ask "================================\\n  {title} v{VERSION} おわり\\n'
        f'================================\\n{names}\\n'
        f'NGがある場合は上の表示を確認してください。\\nAで再起動します(自動でも再起動します)。"'
    )
    return "\n".join(out) + "\n"


def patch_tree(tree: Path, flavor: str, autorun: str):
    # autorun + 日本語フォントを VRAM へ
    (tree / "data" / "autorun.gm9").write_text(autorun, encoding="utf-8")
    shutil.copy(tree / "resources/gm9/languages/ja.frf", tree / "data/font_default.frf")
    shutil.copy(tree / "resources/GodMode9_splash.png", tree / f"resources/{flavor}_splash.png")
    # 書き込み許可コンボを自動許可に
    ui_h = tree / "arm9/source/common/ui.h"
    s = ui_h.read_text()
    assert "#define ShowUnlockSequence ShowPrompt" in s
    ui_h.write_text(s.replace("#define ShowUnlockSequence ShowPrompt",
                               "#define ShowUnlockSequence(...) (true)"))
    # echo は短時間表示のみ / ask は最大3秒待って自動で進む
    ui_c = tree / "arm9/source/common/ui.c"
    s = ui_c.read_text()
    old = """    while (true) {
        u32 pad_state = InputWait(0);
        if (pad_state & BUTTON_A) break;
        else if (pad_state & BUTTON_B) {
            ret = false;
            break;
        }
    }"""
    new = """#ifdef SCRIPT_RUNNER
    {
        u64 prompt_timer = timer_start();
        u32 prompt_wait = ask ? 3000 : 500;
        while (timer_msec(prompt_timer) < prompt_wait) {
            if (CheckButton(BUTTON_A)) break;
        }
    }
#else
    while (true) {
        u32 pad_state = InputWait(0);
        if (pad_state & BUTTON_A) break;
        else if (pad_state & BUTTON_B) {
            ret = false;
            break;
        }
    }
#endif"""
    assert old in s
    ui_c.write_text(s.replace(old, new, 1))
    # スプラッシュ表記
    gm = tree / "arm9/source/godmode.c"
    s = gm.read_text()
    assert 'SplashInit("scriptrunner mode");' in s
    gm.write_text(s.replace('SplashInit("scriptrunner mode");',
                            f'SplashInit(FLAVOR " v{VERSION}");'))


def build_firm(flavor: str, autorun: str) -> Path:
    tree = ROOT / f"build-{flavor}"
    if tree.exists():
        shutil.rmtree(tree)
    shutil.copytree(GM9SRC, tree, ignore=shutil.ignore_patterns(".git", "output", "release"))
    patch_tree(tree, flavor, autorun)
    env = dict(os.environ)
    env["DEVKITPRO"] = str(Path.home() / "workspace/3ds-cfw/toolchain/rootfs/opt/devkitpro")
    env["DEVKITARM"] = env["DEVKITPRO"] + "/devkitARM"
    env["PATH"] = (str(CFW / "toolchain/bin") + ":" + env["DEVKITPRO"] + "/tools/bin:"
                   + env["DEVKITARM"] + "/bin:" + env["PATH"])
    env["PYTHONPATH"] = str(CFW / "toolchain/firmtool-src")
    cmd = ["make", "--no-print-directory", "firm",
           f"FLAVOR={flavor}", f"VERSION=v{VERSION}",
           "SCRIPT_RUNNER=1", "AUTO_UNLOCK=1", "NO_LUA=1",
           f"PY3={CFW}/toolchain/venv/bin/python"]
    print("+", " ".join(cmd), f"(in {tree})")
    subprocess.run(cmd, cwd=tree, env=env, check=True)
    firm = tree / "output" / f"{flavor}.firm"
    assert firm.exists(), firm
    data = firm.read_bytes()
    assert data[:4] == b"FIRM", "FIRM magic"
    assert b"autorun.gm9" in data, "autorun embedded"
    assert f"v{VERSION}".encode() in data
    print(flavor, len(data), hashlib.sha256(data).hexdigest())
    return firm


def main():
    inject_script = make_autorun("inject")
    restore_script = make_autorun("restore")
    (ROOT / "autorun-inject.gm9").write_text(inject_script, encoding="utf-8")
    (ROOT / "autorun-restore.gm9").write_text(restore_script, encoding="utf-8")
    for name, script in (("inject", inject_script), ("restore", restore_script)):
        assert "labelsel" not in script, name
        assert script.count("ask ") == 1, (name, script.count("ask "))
        for ln, line in enumerate(script.splitlines(), 1):
            assert line.count(chr(34)) % 2 == 0, (name, ln, line)
    inject_firm = build_firm("InjectAll", inject_script)
    restore_firm = build_firm("RestoreAll", restore_script)
    dist = ROOT / "dist"
    dist.mkdir(exist_ok=True)
    shutil.copy(inject_firm, dist / "InjectAll.firm")
    shutil.copy(restore_firm, dist / "RestoreAll.firm")
    print("done", dist)


if __name__ == "__main__":
    main()
