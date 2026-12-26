#!/usr/bin/env python3
"""洋平のアプリストア公開スクリプト。

使い方:
  python3 publish.py            index生成 -> Worker生成 -> デプロイ -> ライブ検証
  python3 publish.py build      生成のみ(デプロイしない)
  python3 publish.py verify     ライブURLの検証のみ
  python3 publish.py list       登録済みアプリ一覧
  python3 publish.py add --id my-app --name "名前" --description "説明" \\
      --version 1.0.0 --url https://.../MyApp.cia --title-id 000400000F80xxxx \\
      [--kind cia|zip] [--cia-version 1024] [--file MyApp.cia] [--publish]

データは data/apps.json。sha256 / size はURL先(または local_file)を
実際に取得して自動計算し index.json に埋める。
CIA本体はGitHubリリース等に置き、Workerは一覧JSONと案内ページのみ配信
(KV不使用、無料枠配慮)。
"""
import argparse
import hashlib
import json
import re
import subprocess
import sys
import time
import urllib.request
from datetime import datetime
from pathlib import Path
from zoneinfo import ZoneInfo

BASE = Path(__file__).resolve().parent
DATA_JSON = BASE / "data" / "apps.json"
BUILD_DIR = BASE / "build"
WORKER_OUT = BUILD_DIR / "worker.mjs"
INDEX_OUT = BUILD_DIR / "index.json"

WORKER_NAME = "app-store"
ACCOUNT_ID = "7ece58c3241a1b80e660bff102f3352a"  # CONNECTOR.md 記載のアカウント
SITE_URL = "https://app-store.by-youhei.workers.dev"
CF_PY = Path.home() / "workspace/custom-connectors/custom.cloudflare/bin/cf.py"

ID_RE = re.compile(r"^[a-z0-9][a-z0-9-]*$")
TITLE_ID_RE = re.compile(r"^[0-9A-Fa-f]{16}$")
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


def today():
    return datetime.now(ZoneInfo("Asia/Tokyo")).strftime("%Y-%m-%d")


def fail(msg):
    print(f"エラー: {msg}", file=sys.stderr)
    sys.exit(1)


def load_data():
    if not DATA_JSON.exists():
        fail(f"{DATA_JSON} がありません")
    try:
        data = json.loads(DATA_JSON.read_text(encoding="utf-8"))
    except json.JSONDecodeError as e:
        fail(f"data/apps.json のJSONが壊れています: {e}")
    if not isinstance(data.get("apps"), list):
        fail("data/apps.json に apps 配列がありません")
    return data


def save_data(data):
    DATA_JSON.write_text(
        json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )


def fetch_bytes(url):
    req = urllib.request.Request(url, headers={"User-Agent": "app-store-publish/1.0"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        return resp.read()


def entry_bytes(e):
    """sha256/size計算用の実バイト列。local_file優先、無ければURL取得。"""
    local = e.get("local_file")
    if local:
        p = (BASE / local).resolve()
        if p.exists():
            return p.read_bytes()
        print(f"警告: local_file が無いためURLから取得します: {p}")
    return fetch_bytes(e["url"])


def build_index():
    data = load_data()
    entries = []
    seen = set()
    for i, e in enumerate(data["apps"]):
        where = f"apps[{i}]"
        for key in ("id", "name", "description", "version", "updated", "url"):
            if not str(e.get(key, "")).strip():
                fail(f"{where}: {key} が空です")
        aid = e["id"].strip()
        if not ID_RE.match(aid):
            fail(f"{where}: id '{aid}' は英小文字・数字・ハイフンのみ(先頭は英数)")
        if aid in seen:
            fail(f"{where}: id '{aid}' が重複しています")
        seen.add(aid)
        if not VERSION_RE.match(e["version"].strip()):
            fail(f"{where} ({aid}): version '{e['version']}' は 1.0.0 形式で指定してください")
        if not DATE_RE.match(e["updated"].strip()):
            fail(f"{where} ({aid}): updated '{e['updated']}' は YYYY-MM-DD 形式で指定してください")
        kind = str(e.get("kind", "cia")).strip() or "cia"
        if kind not in ("cia", "zip"):
            fail(f"{where} ({aid}): kind '{kind}' は cia か zip です")
        title_id = str(e.get("title_id", "")).strip().upper()
        if title_id and not TITLE_ID_RE.match(title_id):
            fail(f"{where} ({aid}): title_id '{e['title_id']}' は16桁の16進数で指定してください")
        if kind == "cia" and not title_id:
            fail(f"{where} ({aid}): kind=cia には title_id が必要です")
        url = e["url"].strip()
        if not url.startswith("https://"):
            fail(f"{where} ({aid}): url は https:// で指定してください")
        file_name = str(e.get("file", "")).strip() or url.rsplit("/", 1)[-1]
        print(f"取得中: {aid} ({url})")
        raw = entry_bytes(e)
        entry = {
            "id": aid,
            "name": e["name"].strip(),
            "description": e["description"].strip(),
            "version": e["version"].strip(),
            "updated": e["updated"].strip(),
            "kind": kind,
            "title_id": title_id,
            "file": file_name,
            "url": url,
            "sha256": hashlib.sha256(raw).hexdigest(),
            "size": len(raw),
        }
        if e.get("cia_version") is not None:
            entry["cia_version"] = int(e["cia_version"])
        entries.append(entry)
    index = {
        "name": data.get("name", "洋平のアプリストア"),
        "version": data.get("version", 1),
        "updated": max((e["updated"] for e in entries), default=today()),
        "apps": entries,
    }
    return index


WORKER_TEMPLATE = r"""// 自動生成ファイル。手で編集しないこと。
// 生成元: source/data/apps.json
// 再生成・公開: source/publish.py
const INDEX = __INDEX_JSON__;

const CACHE = "public, max-age=60";

function escapeHtml(s) {
  return String(s).replace(/[&<>"']/g, (c) => ({
    "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;",
  }[c]));
}

function renderPage() {
  const rows = INDEX.apps.map((a) => `
    <article class="app">
      <h2>${escapeHtml(a.name)} <span class="ver">v${escapeHtml(a.version)}</span></h2>
      <p>${escapeHtml(a.description)}</p>
      <ul>
        <li>更新日: ${escapeHtml(a.updated)} / サイズ: ${a.size} バイト</li>
        ${a.title_id ? `<li>タイトルID: <code>${escapeHtml(a.title_id)}</code></li>` : ""}
        <li>ダウンロード: <a href="${escapeHtml(a.url)}">${escapeHtml(a.file)}</a></li>
        <li>SHA-256: <code class="sha">${escapeHtml(a.sha256)}</code></li>
      </ul>
    </article>`).join("\n");
  return `<!DOCTYPE html>
<html lang="ja">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>${escapeHtml(INDEX.name)}</title>
<style>
  body { font-family: sans-serif; margin: 0 auto; max-width: 760px; padding: 16px; line-height: 1.6; }
  h1 { font-size: 1.5rem; }
  .app { border: 1px solid #ccc; border-radius: 8px; padding: 12px 16px; margin: 12px 0; }
  .app h2 { font-size: 1.1rem; margin: 0 0 8px; }
  .app ul { margin: 8px 0 0; padding-left: 1.2em; }
  .ver { color: #555; font-size: 0.85em; }
  code.sha { word-break: break-all; font-size: 0.8em; }
  .meta { color: #555; }
</style>
</head>
<body>
<h1>${escapeHtml(INDEX.name)}</h1>
<p class="meta">洋平の自作3DSアプリ配布ソースです。最終更新: ${escapeHtml(INDEX.updated)} / 全 ${INDEX.apps.length} 件</p>
<h2>使い方</h2>
<ol>
  <li>3DSの「アプリストア」を開くと、この一覧が表示されます(一覧JSONは <a href="/index.json">index.json</a>)。</li>
  <li>アプリを選んで詳細でAを押すと、ダウンロードからインストールまでそのまま完了し、HOME画面にアイコンが出ます。</li>
  <li>保存だけしたい場合は詳細でYを押すと、SDの cia フォルダへ保存されます。</li>
</ol>
<h2>アプリ一覧</h2>
${rows || "<p>まだアプリが登録されていません。</p>"}
</body>
</html>
`;
}

export default {
  async fetch(request) {
    const url = new URL(request.url);
    const path = decodeURIComponent(url.pathname);
    if (request.method !== "GET" && request.method !== "HEAD") {
      return new Response(JSON.stringify({ error: "method not allowed" }), {
        status: 405,
        headers: { "Content-Type": "application/json; charset=utf-8", "Allow": "GET, HEAD" },
      });
    }
    const head = request.method === "HEAD";
    if (path === "/" || path === "/index.html") {
      return new Response(head ? null : renderPage(), {
        headers: { "Content-Type": "text/html; charset=utf-8", "Cache-Control": CACHE },
      });
    }
    if (path === "/index.json") {
      return new Response(head ? null : JSON.stringify(INDEX, null, 2) + "\n", {
        headers: { "Content-Type": "application/json; charset=utf-8", "Cache-Control": CACHE },
      });
    }
    return new Response(JSON.stringify({ error: "not found", path }) + "\n", {
      status: 404,
      headers: { "Content-Type": "application/json; charset=utf-8" },
    });
  },
};
"""


def build():
    index = build_index()
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    worker = WORKER_TEMPLATE.replace(
        "__INDEX_JSON__", json.dumps(index, ensure_ascii=False, indent=2)
    )
    WORKER_OUT.write_text(worker, encoding="utf-8")
    INDEX_OUT.write_text(
        json.dumps(index, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    print(f"生成: build/index.json / build/worker.mjs(アプリ {len(index['apps'])} 件)")
    return index


def run_cf(*args):
    if not CF_PY.exists():
        fail(f"cf.py が見つかりません: {CF_PY}")
    proc = subprocess.run(
        [sys.executable, str(CF_PY), *args],
        capture_output=True, text=True, timeout=180,
    )
    out = (proc.stdout + proc.stderr).strip()
    print(out)
    if proc.returncode != 0 or '"success": true' not in out:
        fail(f"cf.py {' '.join(args[:1])} が失敗しました")
    return out


def verify(index, retries=1):
    bust = f"?t={int(time.time())}"
    last_err = None
    for attempt in range(1, retries + 1):
        try:
            live = json.loads(fetch_bytes(f"{SITE_URL}/index.json{bust}").decode("utf-8"))
            if live != index:
                raise ValueError("ライブの index.json が生成物と一致しません")
            body = fetch_bytes(f"{SITE_URL}/{bust}")
            if index["name"].encode("utf-8") not in body:
                raise ValueError("トップページが正しく返りません")
            print(f"検証OK: {SITE_URL}/index.json が一致(アプリ {len(index['apps'])} 件)")
            return
        except Exception as err:
            last_err = err
            if attempt < retries:
                print(f"検証待ち({attempt}/{retries}): {err}")
                time.sleep(3)
    fail(f"ライブ検証に失敗しました: {last_err}")


def publish():
    index = build()
    print(f"デプロイ: Worker '{WORKER_NAME}' -> {SITE_URL}/")
    run_cf("put-worker", ACCOUNT_ID, WORKER_NAME, str(WORKER_OUT))
    run_cf("enable-worker-subdomain", ACCOUNT_ID, WORKER_NAME)
    verify(index, retries=10)
    print(f"公開完了: {SITE_URL}/  (index: {SITE_URL}/index.json)")


def cmd_add(args):
    if not ID_RE.match(args.id):
        fail(f"id '{args.id}' は英小文字・数字・ハイフンのみです")
    if not VERSION_RE.match(args.version):
        fail("version は 1.0.0 形式で指定してください")
    if args.title_id and not TITLE_ID_RE.match(args.title_id):
        fail("title-id は16桁の16進数で指定してください(例: 000400000F804000)")
    if args.kind == "cia" and not args.title_id:
        fail("kind=cia には --title-id が必要です")
    if not args.url.startswith("https://"):
        fail("url は https:// で指定してください")
    data = load_data()
    entry = {
        "id": args.id,
        "name": args.name.strip(),
        "description": args.description.strip(),
        "version": args.version.strip(),
        "updated": args.updated or today(),
        "kind": args.kind,
        "title_id": (args.title_id or "").strip().upper(),
        "file": args.file or args.url.rsplit("/", 1)[-1],
        "url": args.url.strip(),
    }
    if args.cia_version is not None:
        entry["cia_version"] = args.cia_version
    if any(e.get("id") == args.id for e in data["apps"]):
        data["apps"] = [entry if e.get("id") == args.id else e for e in data["apps"]]
        print(f"更新: {args.id}(既存エントリを置き換え)")
    else:
        data["apps"].append(entry)
        print(f"追加: {args.id}")
    save_data(data)
    print("  data/apps.json 更新済み")
    if args.publish:
        publish()
    else:
        print("次に `python3 publish.py` で公開してください")


def cmd_list():
    index = build_index()
    print(f"{index['name']}  最終更新 {index['updated']}  全 {len(index['apps'])} 件")
    for e in index["apps"]:
        print(f"- {e['id']}: {e['name']} v{e['version']} [{e['kind']}] "
              f"{e['title_id'] or '-'} {e['size']}B 更新 {e['updated']}")


def main():
    parser = argparse.ArgumentParser(description="洋平のアプリストア公開スクリプト")
    sub = parser.add_subparsers(dest="cmd")
    sub.add_parser("publish", help="生成->デプロイ->ライブ検証(引数なしと同じ)")
    sub.add_parser("build", help="生成のみ")
    sub.add_parser("verify", help="ライブURLの検証のみ")
    sub.add_parser("list", help="登録済みアプリ一覧")
    add = sub.add_parser("add", help="アプリを追加(既存idなら更新)")
    add.add_argument("--id", required=True, help="一意なID(英小文字・数字・ハイフン)")
    add.add_argument("--name", required=True, help="アプリ名")
    add.add_argument("--description", required=True, help="説明")
    add.add_argument("--version", default="1.0.0", help="表示バージョン(既定 1.0.0)")
    add.add_argument("--url", required=True, help="CIA/ZIPの直接ダウンロードURL(https)")
    add.add_argument("--title-id", help="タイトルID(16桁16進数)。kind=ciaでは必須")
    add.add_argument("--kind", default="cia", choices=["cia", "zip"],
                     help="cia=インストール可 / zip=保存のみ(既定 cia)")
    add.add_argument("--cia-version", type=int,
                     help="TMDバージョン数値 (major<<10)|(minor<<4)|micro。更新検知用")
    add.add_argument("--file", help="保存ファイル名(省略時はURL末尾)")
    add.add_argument("--updated", help="更新日 YYYY-MM-DD(既定: 今日)")
    add.add_argument("--publish", action="store_true", help="追加後そのまま公開まで行う")
    args = parser.parse_args()

    if args.cmd in (None, "publish"):
        publish()
    elif args.cmd == "build":
        build()
    elif args.cmd == "verify":
        index = build_index()
        verify(index, retries=3)
    elif args.cmd == "list":
        cmd_list()
    elif args.cmd == "add":
        cmd_add(args)


if __name__ == "__main__":
    main()
