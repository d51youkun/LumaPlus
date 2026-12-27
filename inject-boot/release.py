#!/usr/bin/env python3
"""cheatstore-v1.8.0 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "cheatstore-v1.8.0"
TMP = "tmp-inject180"
WF = ".github/workflows/tmp-upload-inject180.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """Webブラウザの本家インターネットブラウザー置き換え注入を追加。実機未確認。

- 5アプリ全部を一括注入: チートストア→ダウンロードプレイ / 日本語FBI→思い出記録帳 / Luma Switcher→eShop / 機能無効化→3DSサウンド / Webブラウザ→インターネットブラウザー (New 3DS日本版 0004003020008802、アプレット置き換え)
- 注入側は薄いランチャーで実体はSD版CIA。以後の更新はCIAを入れるだけ。L+十字キー↑で更新確認
- RestoreAll / 個別Restore Browserで元に戻せます (バックアップ Browser-orig)
- InjectPack-1.8.0.zip の中身をまるごとSDルートへコピーして電源ON
- 冒頭に「Luma+ 一括注入 v1.8.0」と出て自動で全部注入
- 終わりに boot.firm は自動でLuma+ 1.5.16に戻って再起動
- cia/ にSD版CIA5本同梱 (LumaBrowser.cia追加)
"""

WORKFLOW = f"""name: tmp-upload-inject180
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
          gh release create {TAG} {TMP}/InjectPack-1.8.0.zip {TMP}/InjectAll.firm {TMP}/RestoreAll.firm {TMP}/LumaPlus-Restore.gm9 --title "注入パック v1.8.0 Webブラウザ注入追加" --notes-file {TMP}/notes.md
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
    zip_path = CFW / "inject-pack/InjectPack-1.8.0.zip"
    with zipfile.ZipFile(zip_path) as z:
        restore_gm9 = z.read("InjectPack-1.8.0/gm9/scripts/LumaPlus-Restore.gm9")
    assets = {
        f"{TMP}/InjectPack-1.8.0.zip": zip_path.read_bytes(),
        f"{TMP}/InjectAll.firm": (ROOT / "dist/InjectAll.firm").read_bytes(),
        f"{TMP}/RestoreAll.firm": (ROOT / "dist/RestoreAll.firm").read_bytes(),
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
    commit_files(assets, "注入パック v1.8.0 Webブラウザ→インターネットブラウザー注入追加")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-inject180.yml/dispatches",
         {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-inject180"), None)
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
    commit_files({}, "一時workflow/tmp削除 (inject180)",
                 delete=[*assets.keys()] and [p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")


if __name__ == "__main__":
    main()
