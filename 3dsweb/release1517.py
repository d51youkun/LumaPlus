#!/usr/bin/env python3
"""Luma+ v1.5.17 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "v1.5.17"
TMP = "tmp-v1517"
WF = ".github/workflows/tmp-upload-v1517.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """録画・画面共有の軽量化、録画スマホ転送(QR)修正、文字化け修正です。実機未確認。

- 端末録画: 12fps→10fps(画質・音・MOVそのまま)、優先度低下、譲り拡大
- 画面共有: 約8fps→約6fps、品質88→80、変換タイル化、不変フレーム再利用
- 録画転送: 本体IPへbind、4KB送信、Range対応、ポート候補追加、失敗理由表示
- 文字化け□: 「共」「継」グリフ追加
- 手動更新は boot.firm をSDルートとCTRNANDルート両方へ置き換え
"""

WORKFLOW = f"""name: tmp-upload-v1517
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
          gh release create {TAG} {TMP}/LumaPlus-1.5.17.zip {TMP}/boot.firm {TMP}/FBI-JP.cia --title "Luma+ 1.5.17 録画/共有軽量化+転送修正+文字化け修正" --notes-file {TMP}/notes.md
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
        f"{TMP}/LumaPlus-1.5.17.zip": (CFW / "LumaPlus-1.5.17.zip").read_bytes(),
        f"{TMP}/boot.firm": (CFW / "dist/SD/boot.firm").read_bytes(),
        f"{TMP}/FBI-JP.cia": (CFW / "dist/FBI-JP.cia").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    src = {
        "sysmodules/rosalina/source/screenshare.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/screenshare.c",
        "sysmodules/rosalina/source/capture.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/capture.c",
        "sysmodules/rosalina/source/menus/video_share.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/menus/video_share.c",
        "sysmodules/rosalina/source/menu.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/menu.c",
        "sysmodules/rosalina/include/font_jp.h":
            CFW / "Luma3DS/sysmodules/rosalina/include/font_jp.h",
        "LUMAPLUS_VERSION.txt": CFW / "Luma3DS/LUMAPLUS_VERSION.txt",
        "README.md": CFW / "dist/README.md",
        "3dsweb/release1517.py": ROOT / "release1517.py",
    }
    for p, f in src.items():
        assets[p] = f.read_bytes()
    for p, d in assets.items():
        print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "Luma+ 1.5.17 録画/共有軽量化+転送修正+文字化け修正")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-v1517.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-v1517"), None)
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
    commit_files({}, "一時workflow/tmp削除 (v1517)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
