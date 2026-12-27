#!/usr/bin/env python3
"""roblox-v1.0.0 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
REPO = "d51youkun/LumaPlus"
TAG = "roblox-v1.0.0"
TMP = "tmp-roblox100"
WF = ".github/workflows/tmp-upload-roblox100.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """3DS用Robloxクライアント v1.0.0。実機未確認。

iPad版RobloxのUI(ホーム/発見のタイルグリッド+下部ナビ)とJoy-Con操作
(スティック/十字で移動、A決定、B戻る、L/Rタブ切替)を基準にした閲覧専用アプリです。

できること:
- ホーム(人気急上昇)/発見(カテゴリ切替、Y)
- ゲーム検索(X、下画面が検索キーボード)/ゲーム詳細(人数・訪問・評価・作者・説明)
- ユーザー検索/公開プロフィール、自分のユーザー名設定(ログインではありません)
- 下画面は検索時以外ナビ+退出メニュー(タッチ可)、STARTでも退出
- 描画は表示中タイルのみで30fps以上目標

できないこと:
- ゲーム自体は遊べません(Roblox公式エンジンは3DSでは動作しません)
- ログインできません(Robloxに外部アプリ用の安全なログイン方式が無く、
  パスワード/Cookie入力は危険なため未実装。公開APIのみ使用)

FBIのQRコード、または改造ストアからインストールできます。
"""

WORKFLOW = f"""name: tmp-upload-roblox100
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
          gh release create {TAG} {TMP}/Roblox.cia {TMP}/Roblox.3dsx --title "Roblox v1.0.0 (3DS用クライアント・閲覧専用)" --notes-file {TMP}/notes.md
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
        f"{TMP}/Roblox.cia": (ROOT / "dist/Roblox.cia").read_bytes(),
        f"{TMP}/Roblox.3dsx": (ROOT / "dist/Roblox.3dsx").read_bytes(),
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
    }
    for src in ("README.md", "release.py", "app/Makefile",
                "app/source/main.c", "app/meta/roblox.rsf",
                "app/tools/make_assets.py"):
        assets[f"roblox/{src}"] = (ROOT / src).read_bytes()
    for p, d in assets.items():
        if p.startswith(TMP):
            print(p, len(d), hashlib.sha256(d).hexdigest())
    print("files", len(assets))
    commit_files(assets, "Roblox v1.0.0 3DS用クライアント (閲覧専用・検索/詳細/プロフィール)")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-roblox100.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-roblox100"), None)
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
    commit_files({}, "一時workflow/tmp削除 (roblox100)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
