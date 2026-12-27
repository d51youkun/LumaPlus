#!/usr/bin/env python3
"""cheatstore-v1.9.0 + recovery-v1.4.0 リリース: 一時workflow経由。"""
import base64, hashlib, importlib.util, re, time, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TMP = "tmp-inject190"
WF = ".github/workflows/tmp-upload-inject190.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

# 既存release.pyからトークン行の書式だけ引き継ぐ(値は表示しない)
old = (CFW / "recovery/release.py").read_text()
token_line = next(l for l in old.splitlines() if "GH_TOKEN:" in l)
token_line = token_line.replace("{", "{{").replace("}", "}}")

NOTES_INJ = """Luma+ 注入パック v1.9.0(個別注入のみ)。実機未確認。

- 修正: 注入ランチャーの通信初期化バッファ整列不良で、Wi-FiがあってもSD版CIAを自動取得できなかった問題(Luma Switcher・機能無効化で実機報告)。全5アプリ共通コードを修正
- 取得は3回まで再試行、失敗時はSDの cia/ 内CIAから導入、失敗理由を画面表示
- 一括注入(InjectAll)は廃止・含めない。注入はGodMode9スクリプトで1つ1つ個別に
- ZIPはルート構成(中身全部をSDルートへ、gm9は結合上書き・backupは消さない)
- cia/にSD版CIA5本同梱
"""
NOTES_REC = """Luma+ 復旧パック v1.4.0(Luma+ 1.5.16向け全部入り・個別注入のみ)。実機未確認。

- 注入ランチャー通信初期化修正(注入パックv1.9.0)を反映。Wi-FiがあってもSD版CIAが入らなかった問題の修正
- Luma+ 1.5.16本体・アプリCIA全部14本・個別注入.app5種+個別注入/復元/FixCtrnandスクリプト
- 一括注入(InjectAll)は廃止・含めない
- ZIPはルート構成(中身全部をSDルートへ、gm9は結合上書き・backupは消さない)
"""

WORKFLOW = f"""name: tmp-upload-inject190
on: workflow_dispatch
permissions:
  contents: write
jobs:
  upload:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - name: release
        env:
{token_line}
        run: |
          gh release create cheatstore-v1.9.0 {TMP}/InjectPack-1.9.0.zip {TMP}/LumaPlus-Restore.gm9 --title "注入パック v1.9.0 個別注入のみ・通信初期化修正" --notes-file {TMP}/notes-inj.md
          gh release create recovery-v1.4.0 {TMP}/RecoveryPack-1.4.0.zip --title "復旧パック v1.4.0 Luma+ 1.5.16向け全部入り・個別注入のみ" --notes-file {TMP}/notes-rec.md
"""


def blob(data: bytes) -> str:
    return call("POST", f"/repos/{REPO}/git/blobs",
                {"content": base64.b64encode(data).decode(), "encoding": "base64"})["sha"]


def commit_files(files: dict, message: str, delete=()):
    ref = call("GET", f"/repos/{REPO}/git/ref/heads/main")
    parent = ref["object"]["sha"]
    base_tree = call("GET", f"/repos/{REPO}/git/commits/{parent}")["tree"]["sha"]
    tree = [{"path": p, "mode": "100644", "type": "blob", "sha": blob(d)}
            for p, d in files.items()]
    tree += [{"path": p, "mode": "100644", "type": "blob", "sha": None} for p in delete]
    new_tree = call("POST", f"/repos/{REPO}/git/trees",
                    {"base_tree": base_tree, "tree": tree})["sha"]
    commit = call("POST", f"/repos/{REPO}/git/commits",
                  {"message": message, "tree": new_tree, "parents": [parent]})["sha"]
    call("PATCH", f"/repos/{REPO}/git/refs/heads/main", {"sha": commit})
    print("commit", commit, message)
    return commit


def main():
    inj_zip = CFW / "inject-pack/InjectPack-1.9.0.zip"
    rec_zip = CFW / "recovery/RecoveryPack-1.4.0.zip"
    with zipfile.ZipFile(inj_zip) as z:
        restore = z.read("gm9/scripts/LumaPlus-Restore.gm9")
    assets = {
        f"{TMP}/InjectPack-1.9.0.zip": inj_zip.read_bytes(),
        f"{TMP}/RecoveryPack-1.4.0.zip": rec_zip.read_bytes(),
        f"{TMP}/LumaPlus-Restore.gm9": restore,
        f"{TMP}/notes-inj.md": NOTES_INJ.encode(),
        f"{TMP}/notes-rec.md": NOTES_REC.encode(),
        WF: WORKFLOW.encode(),
        "inject-launcher/app/source/main.c": (ROOT / "app/source/main.c").read_bytes(),
        "inject-launcher/build_v190.py": (ROOT / "build_v190.py").read_bytes(),
        "inject-launcher/release_v190.py": (ROOT / "release_v190.py").read_bytes(),
        "recovery/pack.py": (CFW / "recovery/pack.py").read_bytes(),
    }
    for p, d in assets.items():
        if p != WF:
            print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "注入パック v1.9.0+復旧パック v1.4.0 ランチャー通信初期化修正・個別注入のみ")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-inject190.yml/dispatches", {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-inject190"), None)
        if run:
            print("run", run["status"], run.get("conclusion"))
            if run["status"] == "completed":
                assert run["conclusion"] == "success", run["html_url"]
                break
    else:
        raise SystemExit("workflow timeout")
    for tag in ("cheatstore-v1.9.0", "recovery-v1.4.0"):
        rel = call("GET", f"/repos/{REPO}/releases/tags/{tag}")
        print("release", rel["html_url"])
        for a in rel["assets"]:
            print(" asset", a["name"], a["size"], a.get("digest"))
    commit_files({}, "一時workflow/tmp削除 (inject190)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
