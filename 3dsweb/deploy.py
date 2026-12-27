#!/usr/bin/env python3
"""3dsweb Worker(Durable Object付き)をデプロイする。"""
import json
import sys
import urllib.request
import uuid
from pathlib import Path

sys.path.insert(0, "/opt/muse/skills/custom-connector-setup/bin")
from dynamic_credentials import add_surrogate_to_request, read_json_response

BASE = "https://api.cloudflare.com/client/v4"
ACCOUNT_ID = "7ece58c3241a1b80e660bff102f3352a"
NAME = "3dsweb"


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        raise RuntimeError("redirect refused")


def call(method, path, body=None, content_type="application/json"):
    data = None
    headers = {"User-Agent": "curl/8.0"}
    if body is not None:
        data = json.dumps(body).encode() if content_type == "application/json" else body
        headers["Content-Type"] = content_type
    req = urllib.request.Request(BASE + path, data=data, method=method, headers=headers)
    add_surrogate_to_request(req, "custom.cloudflare", allowed_hosts=["api.cloudflare.com"])
    try:
        with urllib.request.build_opener(NoRedirect()).open(req, timeout=60) as resp:
            return read_json_response(resp)
    except urllib.error.HTTPError as e:
        return {"http_error": e.code, "body": e.read().decode("utf-8", "replace")[:3000]}


def multipart(fields):
    boundary = "----cf" + uuid.uuid4().hex
    out = []
    for name, filename, content, ctype in fields:
        out.append(f"--{boundary}\r\n".encode())
        disp = f'Content-Disposition: form-data; name="{name}"'
        if filename:
            disp += f'; filename="{filename}"'
        out.append(disp.encode() + b"\r\n")
        out.append(f"Content-Type: {ctype}\r\n\r\n".encode())
        out.append(content + b"\r\n")
    out.append(f"--{boundary}--\r\n".encode())
    return b"".join(out), f"multipart/form-data; boundary={boundary}"


def main():
    script = (Path(__file__).parent / "worker.mjs").read_bytes()
    metadata = {
        "main_module": "worker.mjs",
        "compatibility_date": "2025-01-01",
        "bindings": [
            {"type": "durable_object_namespace", "name": "RELAY", "class_name": "Relay"}
        ],
        "migrations": {"new_tag": "v1", "steps": [{"new_sqlite_classes": ["Relay"]}]},
    }
    body, ctype = multipart([
        ("metadata", None, json.dumps(metadata).encode(), "application/json"),
        ("worker.mjs", "worker.mjs", script, "application/javascript+module"),
    ])
    res = call("PUT", f"/accounts/{ACCOUNT_ID}/workers/scripts/{NAME}", body, ctype)
    print(json.dumps(res, indent=1)[:2000])
    if not res.get("success"):
        sys.exit(1)
    res = call("POST", f"/accounts/{ACCOUNT_ID}/workers/scripts/{NAME}/subdomain",
               {"enabled": True, "previews_enabled": False})
    print(json.dumps(res, indent=1)[:1000])
    if not res.get("success"):
        sys.exit(1)
    print(f"公開: https://{NAME}.by-youhei.workers.dev/")


if __name__ == "__main__":
    main()
