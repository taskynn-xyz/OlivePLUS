#!/usr/bin/env python3
"""Serve a local fake GitHub release for testing the OlivePLUS updater."""

import argparse
import json
import os
import sys
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import quote


def default_assets_dir():
    here = os.path.dirname(os.path.abspath(__file__))
    return os.path.normpath(os.path.join(here, "..", "..", "..", "..", "update-test", "release"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", default=default_assets_dir(),
                        help="Folder with the release assets and SHA256SUMS.txt")
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--tag", default="v1.1.3")
    args = parser.parse_args()

    assets_dir = os.path.abspath(args.assets)
    if not os.path.isdir(assets_dir):
        print(f"Assets folder does not exist: {assets_dir}", file=sys.stderr)
        return 1

    port = args.port
    base_url = f"http://127.0.0.1:{port}"
    tag = args.tag

    class Handler(SimpleHTTPRequestHandler):
        def __init__(self, *handler_args, **handler_kwargs):
            super().__init__(*handler_args, directory=assets_dir, **handler_kwargs)

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path in ("/releases/latest", "/releases/latest/"):
                self.send_release()
                return
            super().do_GET()

        def send_release(self):
            names = sorted(
                name for name in os.listdir(assets_dir)
                if os.path.isfile(os.path.join(assets_dir, name))
            )
            payload = {
                "tag_name": tag,
                "name": f"OlivePLUS {tag.lstrip('v')}",
                "html_url": "https://github.com/taskynn-xyz/OlivePLUS/releases/latest",
                "body": "Local simulated release for testing the OlivePLUS updater.",
                "assets": [
                    {
                        "name": name,
                        "browser_download_url": f"{base_url}/{quote(name)}",
                    }
                    for name in names
                ],
            }
            data = json.dumps(payload).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            self.log_message("Served simulated release %s", tag)

        def log_message(self, fmt, *log_args):
            print(f"[mock-release] {fmt % log_args}", flush=True)

    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    print(f"Serving simulated OlivePLUS {tag} release at {base_url}", flush=True)
    print(f"API URL: {base_url}/releases/latest", flush=True)
    print(f"Assets: {assets_dir}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.", flush=True)
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
