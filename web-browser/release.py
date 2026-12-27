#!/usr/bin/env python3
"""browser-v1.0.1 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = "d51youkun/LumaPlus"
TAG = "browser-v1.0.1"
TMP = "tmp-browser101"
WF = ".github/workflows/tmp-upload-browser101.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """3DS用Webブラウザ v1.0.1。実機未確認。起動して固まる問題の修正: ネットワーク初期化を起動時から初回通信時へ遅延し、ホーム画面を先に表示。

Chromeそのもの(Chromium/Blink/V8/Chrome拡張)は3DSのメモリ・CPUでは動作しないため、可能な最良として軽量テキスト描画ブラウザを自作しました。JavaScript必須のページは本文が取れないことがあります。

- URL入力 (X) / 検索 (Y) / リンク移動 (L/R+A) / 戻る (B) / スクロール
- 広告ブロックを拡張機能としてネイティブ内蔵 (広告・トラッカードメイン遮断+スクリプト/iframe除去、遮断件数表示。AdGuard互換の考え方の自作フィルタで、AdGuard本体/Chrome拡張ではありません)
- 拡張機能メニュー (SELECT): 広告ブロック/ダークモード/スクリプト除去の切替、SD保存
- HTTPS対応。個別注入で本家インターネットブラウザーと置き換え注入もできます
- FBIのQRコード、または改造ストアからインストールできます
"""

WORKFLOW = f"""name: tmp-upload-browser101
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
          gh release create {TAG} {TMP}/LumaBrowser.cia {TMP}/LumaBrowser.3dsx --title "Webブラウザ v1.0.1 (広告ブロック内蔵)" --notes-file {TMP}/notes.md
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
        f"{TMP}/LumaBrowser.cia": (ROOT / "dist/LumaBrowser.cia").read_bytes(),
        f"{TMP}/LumaBrowser.3dsx": (ROOT / "dist/LumaBrowser.3dsx").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    for src in ("README.md", "release.py", "build_launcher.py", "app/Makefile",
                "app/source/main.c", "app/meta/browser.rsf",
                "app/tools/make_assets.py"):
        assets[f"web-browser/{src}"] = (ROOT / src).read_bytes()
    for p, d in assets.items():
        if p.startswith(TMP):
            print(p, len(d), hashlib.sha256(d).hexdigest())
    print("files", len(assets))
    commit_files(assets, "Webブラウザ v1.0.1 広告ブロック内蔵・拡張機能メニュー")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-browser101.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-browser101"), None)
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
    commit_files({}, "一時workflow/tmp削除 (browser101)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
