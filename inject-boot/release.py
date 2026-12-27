#!/usr/bin/env python3
"""cheatstore-v1.8.1 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "cheatstore-v1.8.1"
TMP = "tmp-inject181"
WF = ".github/workflows/tmp-upload-inject181.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """置き換わらない問題の修正版。実機未確認。

- 原因: ZIPにトップフォルダがあり、フォルダごとSDへ入れると boot.firm がルートに来ない。autorunはペイロードfirm内蔵なので gm9/scripts 上書きだけでは変わらない。旧InjectAllペイロードも残っていた
- ZIPはルート構成に変更: 解凍して出てきたファイル全部をSDルートへコピー(フォルダごと入れない)
- ペイロードは InjectAll-1.8.1 / RestoreAll-1.8.1 のバージョン付き名でも同梱し、Luma+/ペイロード と luma/payloads 両方へ配置。無印名も新版で上書き
- 実行時に旧無印ペイロード(luma/payloads とCTRNAND側)を削除
- 5アプリ一括注入、終わりに boot.firm はLuma+ 1.5.16へ自動復帰、cia/ にSD版CIA5本同梱
"""

WORKFLOW = f"""name: tmp-upload-inject181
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
          GH_TOKEN: ${{{{ github.token }}}}
        run: |
          gh release create {TAG} {TMP}/InjectPack-1.8.1.zip {TMP}/InjectAll-1.8.1.firm {TMP}/RestoreAll-1.8.1.firm {TMP}/LumaPlus-Restore.gm9 --title "注入パック v1.8.1 置き換え確実化" --notes-file {TMP}/notes.md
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
    zip_path = CFW / "inject-pack/InjectPack-1.8.1.zip"
    with zipfile.ZipFile(zip_path) as z:
        restore_gm9 = z.read("gm9/scripts/LumaPlus-Restore.gm9")
    assets = {
        f"{TMP}/InjectPack-1.8.1.zip": zip_path.read_bytes(),
        f"{TMP}/InjectAll-1.8.1.firm": (ROOT / "dist/InjectAll.firm").read_bytes(),
        f"{TMP}/RestoreAll-1.8.1.firm": (ROOT / "dist/RestoreAll.firm").read_bytes(),
        f"{TMP}/LumaPlus-Restore.gm9": restore_gm9,
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    for src in ("build.py", "pack.py", "release.py", "README.md",
                "autorun-inject.gm9", "autorun-restore.gm9"):
        assets[f"inject-boot/{src}"] = (ROOT / src).read_bytes()
    assets["inject-launcher/app/source/main.c"] = (CFW / "inject-launcher/app/source/main.c").read_bytes()
    assets["inject-launcher/build.py"] = (CFW / "inject-launcher/build.py").read_bytes()
    for scr in ("LumaPlus-Inject.gm9", "LumaPlus-Restore.gm9"):
        assets[f"inject-pack/pack/gm9/scripts/{scr}"] = (CFW / "inject-pack/pack/gm9/scripts" / scr).read_bytes()
    for p, d in assets.items():
        print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "注入パック v1.8.1 ZIPルート構成・バージョン付きペイロード・旧ペイロード削除")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-inject181.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-inject181"), None)
        if run:
            print("run", run["status"], run.get("conclusion"))
            if run["status"] == "completed":
                assert run["conclusion"] == "success", run["html_url"]
                break
    else:
        raise SystemExit("workflow timeout")
    rel = call("GET", f"/repos/{REPO}/releases/tags/{TAG}")
    print("release", rel["html_url"])
    for a in rel["assets"]:
        print(" asset", a["name"], a["size"], a.get("digest"))
    commit_files({}, "一時workflow/tmp削除 (inject181)",
                 delete=[*assets.keys()] and [p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
