#!/usr/bin/env python3
"""lumaswitcher-v1.1.1 リリース: 一時workflow経由で資産を上げる。"""
import base64, hashlib, importlib.util, time
from pathlib import Path
ROOT = Path(__file__).resolve().parent
REPO = "d51youkun/LumaPlus"; TAG = "lumaswitcher-v1.1.1"
TMP = "tmp-switcher111"; WF = ".github/workflows/tmp-upload-switcher111.yml"
spec = importlib.util.spec_from_file_location("github_auto", Path.home()/"workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec); spec.loader.exec_module(gh); call = gh.call
NOTES = """Luma Switcher v1.1.1。実機未確認。

実機報告「再起動かけても変わらん」への修正:
- SDルートと本体(CTRNAND)のboot.firm置換を、rename方式から
  既存ファイルへの直接上書き方式へ変更(古いエントリが残って
  起動側が旧ファイルを読む経路を潰す)。読み戻しSHA256検証は維持
- 両スロットが同じファイルの場合は切り替えを中止して理由を表示
  (SELECTで両方取得し直す案内)
- 切り替え完了後、Aボタンで今すぐ再起動できるようにした
- Luma+最新取得のリリース検索範囲を拡大(per_page=100)

使い方: SELECTで両方取得 → A(Luma+)/Y(本家)で切り替え → Aで再起動。
FBIのQRコード、または改造ストアからインストールできます。
"""
WORKFLOW = f"""name: tmp-upload-switcher111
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
          gh release create {TAG} {TMP}/LumaSwitcher.cia {TMP}/LumaSwitcher.3dsx --title "Luma Switcher v1.1.1 (再起動しても変わらない問題の修正)" --notes-file {TMP}/notes.md
"""
def blob(data): return call("POST", f"/repos/{REPO}/git/blobs", {"content": base64.b64encode(data).decode(), "encoding": "base64"})["sha"]
def commit_files(files, message, delete=()):
    ref = call("GET", f"/repos/{REPO}/git/ref/heads/main"); parent = ref["object"]["sha"]
    base_tree = call("GET", f"/repos/{REPO}/git/commits/{parent}")["tree"]["sha"]
    tree = [{"path": p, "mode": "100644", "type": "blob", "sha": blob(d)} for p, d in files.items()]
    tree += [{"path": p, "mode": "100644", "type": "blob", "sha": None} for p in delete]
    new_tree = call("POST", f"/repos/{REPO}/git/trees", {"base_tree": base_tree, "tree": tree})["sha"]
    commit = call("POST", f"/repos/{REPO}/git/commits", {"message": message, "tree": new_tree, "parents": [parent]})["sha"]
    call("PATCH", f"/repos/{REPO}/git/refs/heads/main", {"sha": commit})
    print("commit", commit, message); return commit
def main():
    assets = {f"{TMP}/LumaSwitcher.cia": (ROOT/"dist/LumaSwitcher.cia").read_bytes(),
              f"{TMP}/LumaSwitcher.3dsx": (ROOT/"dist/LumaSwitcher.3dsx").read_bytes(),
              f"{TMP}/notes.md": NOTES.encode(), WF: WORKFLOW.encode()}
    for src in ("README.md","release.py","app/Makefile","app/source/main.c","app/meta/lumaswitcher.rsf"):
        assets[f"luma-switcher/{src}"] = (ROOT/src).read_bytes()
    for p,d in assets.items():
        if p.startswith(TMP): print(p, len(d), hashlib.sha256(d).hexdigest())
    commit_files(assets, "Luma Switcher v1.1.1 再起動しても変わらない問題の修正")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-switcher111.yml/dispatches", {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"]=="tmp-upload-switcher111"), None)
        if run:
            print("run", run["status"], run.get("conclusion"))
            if run["status"]=="completed":
                assert run["conclusion"]=="success", run["html_url"]; break
    else: raise SystemExit("workflow timeout")
    rel = call("GET", f"/repos/{REPO}/releases/tags/{TAG}")
    print("release", rel["html_url"])
    for a in rel["assets"]: print(" asset", a["name"], a["size"], a.get("digest"))
    commit_files({}, "一時workflow/tmp削除 (switcher111)", delete=[p for p in assets if p.startswith(TMP+"/")]+[WF])
    print("cleaned")
if __name__ == "__main__": main()
