#!/usr/bin/env python3
"""youtube-v1.0.0 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = "d51youkun/LumaPlus"
TAG = "youtube-v1.0.0"
TMP = "tmp-youtube100"
WF = ".github/workflows/tmp-upload-youtube100.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """3DS用自作YouTubeアプリ v1.0.0。実機未確認。

本家3DS YouTubeはサービス終了のため自作で再生できる形にしました。

- 急上昇 / 検索 (Y) / ホーム (SELECT) / 登録チャンネル (L)
- ログイン (X): QRコード または google.com/device でコード入力
- 再生 (A): 360p MP4をダウンロードしてMVDハードウェアデコード+AAC音声 (New 3DS)
- 再生中 A: 一時停止/再開、B: 戻る
- 音声には sdmc:/3ds/dspfirm.cdc が必要 (無い場合は映像のみ)
- FBIのQRコード、または改造ストアからインストールできます
"""

WORKFLOW = f"""name: tmp-upload-youtube100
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
          gh release create {TAG} {TMP}/YouTube.cia {TMP}/YouTube.3dsx --title "YouTube v1.0.0 (3DS用自作アプリ)" --notes-file {TMP}/notes.md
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
        f"{TMP}/YouTube.cia": (ROOT / "dist/YouTube.cia").read_bytes(),
        f"{TMP}/YouTube.3dsx": (ROOT / "dist/YouTube.3dsx").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    # ソースpush (relay/worker.mjsは秘密情報を含むため含めない)
    for src in ("README.md", "release.py", "app/Makefile",
                "app/source/main.c", "app/meta/youtube.rsf",
                "app/tools/make_assets.py", "app/include/neaacdec.h"):
        assets[f"youtube/{src}"] = (ROOT / src).read_bytes()
    for p in sorted((ROOT / "app/source/faad").rglob("*")):
        if p.is_file():
            assets[f"youtube/app/source/faad/{p.relative_to(ROOT / 'app/source/faad')}"] = p.read_bytes()
    for p, d in assets.items():
        if p.startswith(TMP):
            print(p, len(d), hashlib.sha256(d).hexdigest())
    print("files", len(assets))
    commit_files(assets, "YouTube v1.0.0 3DS用自作アプリ (検索/ログイン/再生)")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-youtube100.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-youtube100"), None)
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
    commit_files({}, "一時workflow/tmp削除 (youtube100)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
