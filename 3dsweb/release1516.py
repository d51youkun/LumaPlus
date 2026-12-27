#!/usr/bin/env python3
"""Luma+ v1.5.16 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "v1.5.16"
TMP = "tmp-v1516"
WF = ".github/workflows/tmp-upload-v1516.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """画面共有が表示されない問題の修正と、開始コマンドの変更です。実機未確認。

- 中継サーバーの名前解決(DNS応答解析)が圧縮ポインタ形式で1バイトずれて常に失敗していたのを修正
- 開始時の案内画面を表示している間もフレームを送るようにしました(以前はBで閉じるまでWeb側が真っ黒でした)
- 失敗時は案内画面に理由(名前解決失敗/接続失敗)を表示します
- 画面共有の開始/停止コマンドを **L+X+十字キー下** に変更
- 手動更新は boot.firm をSDルートとCTRNANDルート両方へ置き換え
"""

WORKFLOW = f"""name: tmp-upload-v1516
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
          gh release create {TAG} {TMP}/LumaPlus-1.5.16.zip {TMP}/boot.firm {TMP}/FBI-JP.cia --title "Luma+ 1.5.16 画面共有 表示修正+L+X+下" --notes-file {TMP}/notes.md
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
    assets = {
        f"{TMP}/LumaPlus-1.5.16.zip": (CFW / "LumaPlus-1.5.16.zip").read_bytes(),
        f"{TMP}/boot.firm": (CFW / "dist/SD/boot.firm").read_bytes(),
        f"{TMP}/FBI-JP.cia": (CFW / "dist/FBI-JP.cia").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    src = {
        "sysmodules/rosalina/source/screenshare.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/screenshare.c",
        "LUMAPLUS_VERSION.txt": CFW / "Luma3DS/LUMAPLUS_VERSION.txt",
        "README.md": CFW / "dist/README.md",
        "3dsweb/worker.mjs": ROOT / "worker.mjs",
        "3dsweb/release1516.py": ROOT / "release1516.py",
    }
    for p, f in src.items():
        assets[p] = f.read_bytes()
    for p, d in assets.items():
        print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "Luma+ 1.5.16 画面共有 表示修正(名前解決/案内画面中送信)+コマンドL+X+下")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-v1516.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-v1516"), None)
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
    commit_files({}, "一時workflow/tmp削除 (v1516)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
