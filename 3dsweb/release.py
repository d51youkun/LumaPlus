#!/usr/bin/env python3
"""Luma+ v1.5.12 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "v1.5.12"
TMP = "tmp-v1512"
WF = ".github/workflows/tmp-upload-v1512.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """画面共有&WEB操作を追加しました。実機未確認。

- どのソフトでも **L+R+十字キー下** で開始/停止(HOME・ゲーム中OK)
- ブラウザで https://3dsweb.by-youhei.workers.dev/ を開くと両画面が見えて操作できます(パスワードなし)
- Joy-Con/コントローラー、キーボード(A/B/X/Y/L/Rキー=同名ボタン、矢印=十字キー、QWSD=スライドパッド、Enter=START、Backspace=SELECT、H=HOME)、画面ボタン、下画面タップ=タッチ
- 開始時にURLとQRコードを表示(Bで閉じても共有は続きます、Xで停止)。30分で自動停止
- 注意: 共有中はURLを知っている人なら誰でも操作できます。終わったら必ず停止してください
- Muse用API: GET /api/frame.jpg、GET /api/status、POST /api/input {"press":"A","ms":200}
- その他メニュー「画面共有(WEB操作)」からも開始できます
- 手動更新は boot.firm をSDルートとCTRNANDルート両方へ置き換え
"""

WORKFLOW = f"""name: tmp-upload-v1512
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
          gh release create {TAG} {TMP}/LumaPlus-1.5.12.zip {TMP}/boot.firm {TMP}/FBI-JP.cia --title "Luma+ 1.5.12 画面共有&WEB操作" --notes-file {TMP}/notes.md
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
        f"{TMP}/LumaPlus-1.5.12.zip": (CFW / "LumaPlus-1.5.12.zip").read_bytes(),
        f"{TMP}/boot.firm": (CFW / "dist/SD/boot.firm").read_bytes(),
        f"{TMP}/FBI-JP.cia": (CFW / "dist/FBI-JP.cia").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    src = {
        "sysmodules/rosalina/source/screenshare.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/screenshare.c",
        "sysmodules/rosalina/include/screenshare.h":
            CFW / "Luma3DS/sysmodules/rosalina/include/screenshare.h",
        "sysmodules/rosalina/source/input_redirection.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/input_redirection.c",
        "sysmodules/rosalina/include/input_redirection.h":
            CFW / "Luma3DS/sysmodules/rosalina/include/input_redirection.h",
        "sysmodules/rosalina/source/menu.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/menu.c",
        "sysmodules/rosalina/source/main.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/main.c",
        "sysmodules/rosalina/source/menus/miscellaneous.c":
            CFW / "Luma3DS/sysmodules/rosalina/source/menus/miscellaneous.c",
        "sysmodules/rosalina/Makefile":
            CFW / "Luma3DS/sysmodules/rosalina/Makefile",
        "LUMAPLUS_VERSION.txt": CFW / "Luma3DS/LUMAPLUS_VERSION.txt",
        "README.md": CFW / "dist/README.md",
        "3dsweb/worker.mjs": ROOT / "worker.mjs",
        "3dsweb/deploy.py": ROOT / "deploy.py",
        "3dsweb/release.py": ROOT / "release.py",
    }
    for p, f in src.items():
        assets[p] = f.read_bytes()
    for p, d in assets.items():
        print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "Luma+ 1.5.12 画面共有&WEB操作 (L+R+下、3dsweb中継)")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-v1512.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-v1512"), None)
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
    commit_files({}, "一時workflow/tmp削除 (v1512)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
