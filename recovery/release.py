#!/usr/bin/env python3
"""recovery-v1.2.0 リリース: 一時workflow経由で資産を上げる。"""
import base64
import hashlib
import importlib.util
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
CFW = ROOT.parent
REPO = "d51youkun/LumaPlus"
TAG = "recovery-v1.2.0"
TMP = "tmp-recovery120"
WF = ".github/workflows/tmp-upload-recovery110.yml"

spec = importlib.util.spec_from_file_location(
    "github_auto", Path.home() / "workspace/custom-connectors/custom.github-auto/bin/github_auto.py")
gh = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gh)
call = gh.call

NOTES = """Luma+ 1.5.16向けに書き直し(2026-12-27)。Macの「書類/3DS復旧用」はこの中身で置き換え。起動のたびInjectAllが出る問題用。実機未確認。

- 通常のGodMode9ペイロードを Luma+/ペイロード と luma/payloads 両方へ同梱(START→チェインローダーでGodMode9を選べる)
- gm9/scripts/LumaPlus-FixCtrnand.gm9: 本体(CTRNAND)ルートのboot.firmをSDのLuma+ 1.5.16で置き換え、旧本体boot.firm退避+ハッシュ照合
- boot.firm/iderped.firm = Luma+ 1.5.16、ZIPはルート構成(中身全部をSDルートへ)
- 手順はREADME参照
"""

WORKFLOW = f"""name: tmp-upload-recovery110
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
          GH_TOKEN: ${{{{ secrets.GITHUB_TOKEN }}}}
        run: |
          gh release create {TAG} {TMP}/RecoveryPack-1.2.0.zip {TMP}/GodMode9.firm {TMP}/LumaPlus-FixCtrnand.gm9 --title "復旧パック v1.2.0 通常GodMode9+本体boot.firm置き換え" --notes-file {TMP}/notes.md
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
    zip_path = CFW / "recovery/RecoveryPack-1.2.0.zip"
    with zipfile.ZipFile(zip_path) as z:
        script = z.read("gm9/scripts/LumaPlus-FixCtrnand.gm9")
    assets = {
        f"{TMP}/RecoveryPack-1.2.0.zip": zip_path.read_bytes(),
        f"{TMP}/GodMode9.firm": (CFW / "dist/SD/Luma+/ペイロード/GodMode9.firm").read_bytes(),
        f"{TMP}/LumaPlus-FixCtrnand.gm9": script,
        f"{TMP}/notes.md": NOTES.encode(),
        WF: WORKFLOW.encode(),
        "recovery/pack.py": (ROOT / "pack.py").read_bytes(),
        "recovery/release.py": (ROOT / "release.py").read_bytes(),
    }
    for p, d in assets.items():
        print(p, len(d), hashlib.sha256(d).hexdigest()[:12])
    commit_files(assets, "復旧パック v1.2.0 通常GodMode9+CTRNAND boot.firm置き換え")
    call("POST", f"/repos/{REPO}/actions/workflows/tmp-upload-recovery110.yml/dispatches", {"ref": "main"})
    print("dispatched")
    for _ in range(60):
        time.sleep(10)
        runs = call("GET", f"/repos/{REPO}/actions/runs?per_page=5")["workflow_runs"]
        run = next((r for r in runs if r["name"] == "tmp-upload-recovery110"), None)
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
    commit_files({}, "一時workflow/tmp削除 (recovery120)",
                 delete=[p for p in assets if p.startswith(TMP + "/")] + [WF])
    print("cleaned")

if __name__ == "__main__":
    main()
