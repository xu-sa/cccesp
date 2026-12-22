#!/usr/bin/env python3
"""ESPclaw1 简单 OTA 固件 HTTP 服务器（仅使用 Python 标准库）.

接口:
  GET  /                         固件列表页面
  GET  /api/firmwares            固件元数据 JSON 列表
  GET  /latest.json              最新固件清单
  GET  /firmware/<name>.bin      下载固件
  PUT  /api/upload/<name>.bin    上传固件（原始二进制 body，可选 X-Upload-Token）
  POST /api/upload/<name>.bin    同上
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import os
import shutil
import socket
import struct
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import quote, unquote, urlsplit

ESP_IMAGE_MAGIC = 0xE9
ESP_APP_DESC_MAGIC = 0xABCD5432
APP_DESC_OFFSET = 0x20          # ESP image header (24) + first segment header (8)
APP_DESC_HEADER_SIZE = 0x20 + 144
MAX_UPLOAD_BYTES = 16 * 1024 * 1024
CHUNK_SIZE = 64 * 1024


def _cstr(raw: bytes) -> str:
    return raw.split(b"\0", 1)[0].decode("utf-8", "replace")


def describe_firmware(path: Path) -> dict | None:
    """解析 ESP app image 头部，返回 project/version 等元数据；无效镜像返回 None。"""
    try:
        with path.open("rb") as f:
            head = f.read(APP_DESC_HEADER_SIZE)
    except OSError:
        return None

    if len(head) < APP_DESC_HEADER_SIZE or head[0] != ESP_IMAGE_MAGIC:
        return None
    magic = struct.unpack_from("<I", head, APP_DESC_OFFSET)[0]
    if magic != ESP_APP_DESC_MAGIC:
        return None

    base = APP_DESC_OFFSET
    return {
        "project": _cstr(head[base + 48 : base + 80]),
        "version": _cstr(head[base + 16 : base + 48]),
        "idf_version": _cstr(head[base + 112 : base + 144]),
        "built_time": _cstr(head[base + 80 : base + 96]),
        "built_date": _cstr(head[base + 96 : base + 112]),
    }


def file_sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while chunk := f.read(CHUNK_SIZE):
            h.update(chunk)
    return h.hexdigest()


def valid_firmware_name(name: str) -> bool:
    return (
        bool(name)
        and name.endswith(".bin")
        and name == os.path.basename(name)
        and "\\" not in name
        and not name.startswith(".")
    )


def get_local_ip(bind_host: str) -> str:
    if bind_host and bind_host not in ("0.0.0.0", "::"):
        return bind_host
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect(("8.8.8.8", 80))
            return s.getsockname()[0]
        finally:
            s.close()
    except OSError:
        pass
    try:
        return socket.gethostbyname(socket.gethostname())
    except OSError:
        return "127.0.0.1"


class FirmwareServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, addr, handler, firmware_dir: Path, upload_token: str | None = None):
        super().__init__(addr, handler)
        self.firmware_dir = firmware_dir
        self.upload_token = upload_token


class OtaRequestHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server: FirmwareServer

    # ---------- 公共辅助 ----------

    def _host_header(self) -> str:
        host = self.headers.get("Host")
        if host:
            return host
        ip, port = self.server.server_address[:2]
        return f"{ip}:{port}"

    def _firmware_url(self, name: str) -> str:
        return f"http://{self._host_header()}/firmware/{quote(name)}"

    def _send_json(self, status: HTTPStatus, payload) -> None:
        body = (json.dumps(payload, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def _send_text(self, status: HTTPStatus, text: str, content_type: str = "text/plain; charset=utf-8") -> None:
        body = text.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def _firmware_path(self, name: str) -> Path | None:
        name = unquote(name)
        if not valid_firmware_name(name):
            return None
        return self.server.firmware_dir / name

    def _list_firmware(self) -> list[dict]:
        entries = []
        try:
            paths = sorted(
                (p for p in self.server.firmware_dir.iterdir()
                 if p.is_file() and valid_firmware_name(p.name)),
                key=lambda p: p.stat().st_mtime,
                reverse=True,
            )
        except OSError:
            return entries

        for path in paths:
            stat = path.stat()
            meta = describe_firmware(path) or {}
            info = {
                "filename": path.name,
                "size": stat.st_size,
                "mtime": int(stat.st_mtime),
                "sha256": file_sha256(path),
                "url": self._firmware_url(path.name),
            }
            info.update(meta)
            entries.append(info)
        return entries

    # ---------- HTTP 方法 ----------

    def do_GET(self) -> None:
        path = unquote(urlsplit(self.path).path)

        if path in ("/", "/index.html"):
            self._handle_index()
        elif path == "/api/firmwares":
            self._send_json(HTTPStatus.OK, {"firmwares": self._list_firmware()})
        elif path == "/latest.json":
            self._handle_latest()
        elif path.startswith("/firmware/"):
            self._handle_download(path[len("/firmware/"):])
        elif path == "/favicon.ico":
            self.send_response(HTTPStatus.NO_CONTENT)
            self.send_header("Content-Length", "0")
            self.end_headers()
        else:
            self._send_json(HTTPStatus.NOT_FOUND, {"error": "not found"})

    def do_PUT(self) -> None:
        self._handle_upload()

    def do_POST(self) -> None:
        self._handle_upload()

    # ---------- 页面 / 清单 ----------

    def _handle_index(self) -> None:
        items = self._list_firmware()
        rows = []
        for item in items:
            name = html.escape(item["filename"])
            url = html.escape(item["url"])
            project = html.escape(item.get("project", "-"))
            version = html.escape(item.get("version", "-"))
            rows.append(
                "<tr>"
                f"<td><a href=\"/firmware/{quote(item['filename'])}\">{name}</a></td>"
                f"<td>{project}</td><td>{version}</td>"
                f"<td>{item['size']}</td>"
                f"<td><code>{html.escape(item['sha256'])}</code></td>"
                "</tr>"
            )
        table = (
            "<table><thead><tr><th>文件</th><th>Project</th><th>Version</th>"
            "<th>大小</th><th>SHA256</th></tr></thead><tbody>"
            + ("".join(rows) if rows else "<tr><td colspan=\"5\">暂无固件，请上传或复制 .bin 到固件目录</td></tr>")
            + "</tbody></table>"
        )
        example = f"ota http://{self._host_header()}/firmware/cccesp.bin"
        body = f"""<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<title>ESPclaw1 OTA Firmware Server</title>
<style>
body {{ font-family: system-ui, sans-serif; margin: 2rem; max-width: 1100px; }}
table {{ border-collapse: collapse; width: 100%; }}
th, td {{ border: 1px solid #ccc; padding: .4rem .6rem; text-align: left; vertical-align: top; }}
code {{ font-size: .85em; word-break: break-all; }}
pre {{ background: #f4f4f4; padding: 1rem; overflow-x: auto; }}
</style>
</head>
<body>
<h1>ESPclaw1 OTA Firmware Server</h1>
<p>固件目录：<code>{html.escape(str(self.server.firmware_dir))}</code></p>
{table}
<h2>设备端命令</h2>
<pre>ClawBot&gt; {html.escape(example)}</pre>
<h2>上传固件</h2>
<pre>curl -X PUT --data-binary @build/cccesp.bin \\
  http://{html.escape(self._host_header())}/api/upload/cccesp.bin</pre>
<p>清单接口：<a href="/latest.json">/latest.json</a> · <a href="/api/firmwares">/api/firmwares</a></p>
</body>
</html>"""
        self._send_text(HTTPStatus.OK, body, "text/html; charset=utf-8")

    def _handle_latest(self) -> None:
        items = self._list_firmware()
        if not items:
            self._send_json(HTTPStatus.NOT_FOUND, {"error": "no firmware available"})
            return
        latest = items[0]
        payload = {
            "project": latest.get("project", ""),
            "version": latest.get("version", ""),
            "filename": latest["filename"],
            "size": latest["size"],
            "sha256": latest["sha256"],
            "url": latest["url"],
            "idf_version": latest.get("idf_version", ""),
        }
        self._send_json(HTTPStatus.OK, payload)

    # ---------- 下载 ----------

    def _handle_download(self, raw_name: str) -> None:
        path = self._firmware_path(raw_name)
        if path is None:
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid firmware filename"})
            return
        if not path.is_file():
            self._send_json(HTTPStatus.NOT_FOUND, {"error": "firmware not found"})
            return

        size = path.stat().st_size
        self.send_response(HTTPStatus.OK)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(size))
        self.send_header("Content-Disposition", f'attachment; filename="{path.name}"')
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            with path.open("rb") as f:
                shutil.copyfileobj(f, self.wfile, CHUNK_SIZE)
        except (BrokenPipeError, ConnectionResetError):
            pass

    # ---------- 上传 ----------

    def _handle_upload(self) -> None:
        path = unquote(urlsplit(self.path).path)
        if not path.startswith("/api/upload/"):
            self._send_json(HTTPStatus.NOT_FOUND, {"error": "use PUT /api/upload/<name>.bin"})
            return

        name = path[len("/api/upload/"):]
        if not valid_firmware_name(name):
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": "filename must be a plain .bin name"})
            return

        if self.server.upload_token:
            if self.headers.get("X-Upload-Token") != self.server.upload_token:
                self._send_json(HTTPStatus.UNAUTHORIZED, {"error": "missing/invalid X-Upload-Token"})
                return

        raw_len = self.headers.get("Content-Length")
        if raw_len is None:
            self._send_json(HTTPStatus.LENGTH_REQUIRED, {"error": "Content-Length required"})
            return
        try:
            content_length = int(raw_len)
        except ValueError:
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": "invalid Content-Length"})
            return
        if content_length <= 0:
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": "empty upload"})
            return
        if content_length > MAX_UPLOAD_BYTES:
            self._send_json(HTTPStatus.REQUEST_ENTITY_TOO_LARGE,
                            {"error": f"firmware too large (max {MAX_UPLOAD_BYTES} bytes)"})
            return

        dest = self.server.firmware_dir / name
        tmp = self.server.firmware_dir / f".{name}.{os.getpid()}.{time.time_ns()}.tmp"
        remaining = content_length
        try:
            with tmp.open("wb") as f:
                while remaining > 0:
                    chunk = self.rfile.read(min(CHUNK_SIZE, remaining))
                    if not chunk:
                        raise ConnectionError("client closed connection before finishing upload")
                    f.write(chunk)
                    remaining -= len(chunk)
        except (OSError, ConnectionError) as exc:
            tmp.unlink(missing_ok=True)
            self._send_json(HTTPStatus.BAD_REQUEST, {"error": f"upload failed: {exc}"})
            return

        meta = describe_firmware(tmp)
        if meta is None:
            tmp.unlink(missing_ok=True)
            self._send_json(HTTPStatus.BAD_REQUEST,
                            {"error": "not a valid ESP app .bin image (bad image/app descriptor magic)"})
            return

        os.replace(tmp, dest)
        info = {
            "filename": name,
            "size": dest.stat().st_size,
            "sha256": file_sha256(dest),
            "url": self._firmware_url(name),
        }
        info.update(meta)
        self._send_json(HTTPStatus.CREATED, info)

    def log_message(self, fmt: str, *args) -> None:
        print(f"{self.address_string()} - {fmt % args}", flush=True)


def parse_args() -> argparse.Namespace:
    default_dir = Path(__file__).resolve().parent / "firmware"
    parser = argparse.ArgumentParser(description="ESPclaw1 OTA firmware HTTP server")
    parser.add_argument("--host", default="0.0.0.0", help="listen address (default: 0.0.0.0)")
    parser.add_argument("--port", type=int, default=8000, help="listen port (default: 8000)")
    parser.add_argument("--dir", dest="firmware_dir", default=str(default_dir),
                        help=f"firmware directory (default: {default_dir})")
    parser.add_argument("--token", default=None,
                        help="optional X-Upload-Token required for uploads")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    firmware_dir = Path(args.firmware_dir).expanduser().resolve()
    firmware_dir.mkdir(parents=True, exist_ok=True)

    server = FirmwareServer((args.host, args.port), OtaRequestHandler, firmware_dir, args.token)
    ip = get_local_ip(args.host)
    print(f"ESPclaw1 OTA firmware server listening on http://{args.host}:{args.port}")
    print(f"Firmware directory: {firmware_dir}")
    print(f"Device command:     ota http://{ip}:{args.port}/firmware/cccesp.bin")
    print(f"Upload command:     curl -X PUT --data-binary @build/cccesp.bin "
          f"http://{ip}:{args.port}/api/upload/cccesp.bin")
    if args.token:
        print("Uploads require header: X-Upload-Token: <token>")

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nstopping...")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
