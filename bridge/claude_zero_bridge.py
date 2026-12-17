#!/usr/bin/env python3
"""Claude Zero computer-side bridge service.

Runs on the computer, exposes a workspace-scoped tool set over WebSocket and
lets the Cardputer Zero agent call read/write/git/shell tools with per-call
approval on the device. Only the Python standard library is required.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import hmac
import json
import os
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Any, Callable

WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
MAX_HTTP_HEADER = 16 * 1024
MAX_FRAME_BYTES = 2 * 1024 * 1024
MAX_REQUEST_BYTES = 256 * 1024
MAX_FILE_BYTES = 512 * 1024
MAX_WRITE_BYTES = 128 * 1024
MAX_OUTPUT_CHARS = 16000
MAX_SEARCH_MATCHES = 60
MAX_SEARCH_FILES = 2000
SKIP_DIRS = {".git", "node_modules", "__pycache__", ".venv", "venv", "dist", "build"}


class ToolError(Exception):
    """Expected tool-level failure returned to the device."""


class Workspace:
    def __init__(self, root: str):
        path = Path(root).expanduser()
        if not path.exists() or not path.is_dir():
            raise ValueError(f"工作区不存在或不是目录：{path}")
        self.root = path.resolve()

    def _resolve(self, relative: Any, *, allow_root: bool = False) -> Path:
        if not isinstance(relative, str):
            raise ToolError("路径参数必须是字符串")
        text = relative.strip()
        if text in ("", "."):
            if allow_root:
                return self.root
            raise ToolError("路径不能为空")
        candidate = Path(text)
        if candidate.is_absolute():
            raise ToolError("只能访问工作区内的相对路径")
        target = (self.root / candidate).resolve(strict=False)
        if target != self.root and self.root not in target.parents:
            raise ToolError("路径超出工作区范围")
        if target == self.root and not allow_root:
            raise ToolError("路径不能指向工作区根目录")
        return target

    def _rel(self, target: Path) -> str:
        if target == self.root:
            return "."
        return target.relative_to(self.root).as_posix()

    @staticmethod
    def _truncate(text: str, limit: int = MAX_OUTPUT_CHARS) -> str:
        if len(text) <= limit:
            return text
        return text[:limit] + f"\n…（输出过长，已截断，共 {len(text)} 字符）"

    @staticmethod
    def _result(ok: bool, output: str) -> dict[str, Any]:
        return {"ok": ok, "output": Workspace._truncate(output)}

    def list_files(self, path: str = "") -> dict[str, Any]:
        target = self._resolve(path, allow_root=True)
        if not target.exists():
            raise ToolError("目录不存在")
        if not target.is_dir():
            raise ToolError("目标不是目录")
        entries: list[str] = []
        try:
            for entry in sorted(target.iterdir(), key=lambda p: p.name):
                try:
                    name = entry.name + ("/" if entry.is_dir() else "")
                except OSError:
                    name = entry.name
                entries.append(name)
        except OSError as exc:
            raise ToolError(f"读取目录失败：{exc}") from exc
        limit = 200
        lines = [f"目录 {self._rel(target)}："]
        if not entries:
            lines.append("（空目录）")
        else:
            lines.extend(entries[:limit])
            if len(entries) > limit:
                lines.append(f"… 共 {len(entries)} 项，仅显示前 {limit} 项")
        return self._result(True, "\n".join(lines))

    def read_file(
        self,
        path: str = "",
        start_line: Any = 1,
        max_lines: Any = 120,
    ) -> dict[str, Any]:
        target = self._resolve(path)
        if not target.exists():
            raise ToolError("文件不存在")
        if not target.is_file():
            raise ToolError("目标不是普通文件")
        try:
            size = target.stat().st_size
            if size > MAX_FILE_BYTES * 4:
                raise ToolError("文件过大，最多读取 2 MB")
            with target.open("rb") as handle:
                data = handle.read(MAX_FILE_BYTES)
        except ToolError:
            raise
        except OSError as exc:
            raise ToolError(f"读取文件失败：{exc}") from exc
        if b"\x00" in data:
            raise ToolError("疑似二进制文件，拒绝读取")
        text = data.decode("utf-8", errors="replace")
        try:
            start = int(start_line)
        except (TypeError, ValueError):
            start = 1
        try:
            limit = int(max_lines)
        except (TypeError, ValueError):
            limit = 120
        start = max(1, start)
        limit = max(1, min(400, limit))
        lines = text.splitlines()
        header = f"文件 {self._rel(target)}（第 {start} 行起，最多 {limit} 行）"
        if not lines:
            return self._result(True, header + "\n（空文件）")
        if start > len(lines):
            return self._result(True, header + f"\n（已超出文件末尾，共 {len(lines)} 行）")
        selected = lines[start - 1 : start - 1 + limit]
        body = []
        for offset, line in enumerate(selected, start=start):
            if len(line) > 500:
                line = line[:500] + "…"
            body.append(f"{offset}: {line}")
        if start - 1 + len(selected) < len(lines):
            body.append(f"… 共 {len(lines)} 行，可调整 start_line 继续读取")
        return self._result(True, header + "\n" + "\n".join(body))

    def write_file(self, path: str = "", content: Any = "") -> dict[str, Any]:
        if not isinstance(content, str):
            raise ToolError("content 必须是字符串")
        encoded = content.encode("utf-8")
        if len(encoded) > MAX_WRITE_BYTES:
            raise ToolError("写入内容过大，最多 128 KB")
        target = self._resolve(path)
        if target.exists() and target.is_dir():
            raise ToolError("目标路径是目录")
        parent = target.parent
        try:
            parent.mkdir(parents=True, exist_ok=True)
            tmp = parent / f".claude-zero-{os.getpid()}-{threading.get_ident()}.tmp"
            tmp.write_bytes(encoded)
            os.replace(tmp, target)
        except OSError as exc:
            raise ToolError(f"写入文件失败：{exc}") from exc
        return self._result(True, f"已写入 {self._rel(target)}（{len(encoded)} 字节）")

    def search_files(self, query: Any = "", path: str = "") -> dict[str, Any]:
        if not isinstance(query, str) or not query:
            raise ToolError("缺少搜索文本 query")
        if len(query) > 200:
            raise ToolError("搜索文本过长")
        start = self._resolve(path, allow_root=True)
        if not start.exists():
            raise ToolError("搜索路径不存在")
        files: list[Path] = []
        if start.is_file():
            files.append(start)
        else:
            for dirpath, dirnames, filenames in os.walk(start):
                dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
                for name in filenames:
                    files.append(Path(dirpath) / name)
                    if len(files) >= MAX_SEARCH_FILES:
                        break
                if len(files) >= MAX_SEARCH_FILES:
                    break
        matches: list[str] = []
        deadline = time.monotonic() + 5.0
        for file_path in files:
            if time.monotonic() > deadline or len(matches) >= MAX_SEARCH_MATCHES:
                break
            try:
                resolved = file_path.resolve(strict=False)
                if self.root not in resolved.parents or not resolved.is_file():
                    continue
                if resolved.stat().st_size > MAX_FILE_BYTES:
                    continue
                data = resolved.read_bytes()
            except OSError:
                continue
            if b"\x00" in data:
                continue
            text = data.decode("utf-8", errors="ignore")
            if query not in text:
                continue
            rel = self._rel(resolved)
            for number, line in enumerate(text.splitlines(), start=1):
                if query in line:
                    if len(line) > 240:
                        line = line[:240] + "…"
                    matches.append(f"{rel}:{number}: {line.strip()}")
                    if len(matches) >= MAX_SEARCH_MATCHES:
                        break
            if len(matches) >= MAX_SEARCH_MATCHES:
                break
        if not matches:
            return self._result(True, f"搜索 {query!r}：未找到匹配内容")
        header = f"搜索 {query!r}：共显示 {len(matches)} 条"
        if len(files) >= MAX_SEARCH_FILES:
            header += f"（已扫描前 {MAX_SEARCH_FILES} 个文件）"
        return self._result(True, header + "\n" + "\n".join(matches))

    def _run_git(self, args: list[str]) -> dict[str, Any]:
        if not shutil.which("git"):
            raise ToolError("未找到 git 命令")
        try:
            completed = subprocess.run(
                ["git", "--no-pager", "-C", str(self.root), *args],
                capture_output=True,
                text=True,
                errors="replace",
                timeout=15,
            )
        except subprocess.TimeoutExpired as exc:
            raise ToolError("Git 命令执行超时") from exc
        except OSError as exc:
            raise ToolError(f"Git 命令执行失败：{exc}") from exc
        output = (completed.stdout or "") + (completed.stderr or "")
        if completed.returncode != 0:
            return self._result(False, output.strip() or f"Git 返回错误码 {completed.returncode}")
        return self._result(True, output.strip() or "（没有输出）")

    def git_status(self) -> dict[str, Any]:
        return self._run_git(["status", "--short", "--branch"])

    def git_diff(self, path: str = "", staged: Any = False) -> dict[str, Any]:
        args = ["diff", "--no-color"]
        if bool(staged):
            args.append("--cached")
        if path:
            target = self._resolve(path, allow_root=True)
            if target != self.root:
                args.extend(["--", self._rel(target)])
        return self._run_git(args)

    def run_command(self, command: Any = "", timeout_seconds: Any = 20) -> dict[str, Any]:
        if not isinstance(command, str) or not command.strip():
            raise ToolError("缺少命令 command")
        if len(command) > 4000:
            raise ToolError("命令过长")
        try:
            timeout = int(timeout_seconds)
        except (TypeError, ValueError):
            timeout = 20
        timeout = max(1, min(60, timeout))
        env = os.environ.copy()
        env["CLAUDE_ZERO_BRIDGE"] = "1"
        try:
            process = subprocess.Popen(
                command,
                shell=True,
                cwd=str(self.root),
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                stdin=subprocess.DEVNULL,
                text=True,
                errors="replace",
                start_new_session=True,
                env=env,
            )
        except OSError as exc:
            raise ToolError(f"无法启动命令：{exc}") from exc
        try:
            output, _ = process.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except OSError:
                process.kill()
            output, _ = process.communicate()
            return self._result(
                False,
                f"命令执行超时（{timeout} 秒），已终止。\n{output or ''}".strip(),
            )
        output = (output or "").strip()
        return self._result(True, f"退出码：{process.returncode}\n{output or '（无输出）'}")

    def dispatch(self, name: str, arguments: dict[str, Any]) -> dict[str, Any]:
        table: dict[str, Callable[..., dict[str, Any]]] = {
            "list_files": self.list_files,
            "read_file": self.read_file,
            "write_file": self.write_file,
            "search_files": self.search_files,
            "git_status": self.git_status,
            "git_diff": self.git_diff,
            "run_command": self.run_command,
        }
        handler = table.get(name)
        if handler is None:
            raise ToolError(f"未知工具：{name}")
        try:
            return handler(**arguments)
        except TypeError as exc:
            raise ToolError(f"工具参数无效：{exc}") from exc


def log(message: str) -> None:
    stamp = time.strftime("%H:%M:%S")
    print(f"[{stamp}] {message}", file=sys.stderr, flush=True)


class WebSocketConnection:
    def __init__(self, sock: socket.socket, peer: Any):
        self.sock = sock
        self.peer = peer
        self.send_lock = threading.Lock()

    def send_frame(self, opcode: int, payload: bytes) -> None:
        header = bytearray()
        header.append(0x80 | (opcode & 0x0F))
        length = len(payload)
        if length < 126:
            header.append(length)
        elif length <= 0xFFFF:
            header.append(126)
            header.extend(struct.pack("!H", length))
        else:
            header.append(127)
            header.extend(struct.pack("!Q", length))
        with self.send_lock:
            self.sock.sendall(bytes(header) + payload)

    def send_json(self, payload: dict[str, Any]) -> None:
        data = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_frame(0x1, data)

    def recv_exact(self, count: int) -> bytes | None:
        chunks = bytearray()
        while len(chunks) < count:
            try:
                part = self.sock.recv(count - len(chunks))
            except socket.timeout:
                return None
            except OSError:
                return None
            if not part:
                return None
            chunks.extend(part)
        return bytes(chunks)

    def recv_message(self) -> str | None:
        fragments = bytearray()
        total = 0
        while True:
            head = self.recv_exact(2)
            if head is None:
                return None
            first, second = head[0], head[1]
            fin = bool(first & 0x80)
            opcode = first & 0x0F
            masked = bool(second & 0x80)
            length = second & 0x7F
            if length == 126:
                raw = self.recv_exact(2)
                if raw is None:
                    return None
                length = struct.unpack("!H", raw)[0]
            elif length == 127:
                raw = self.recv_exact(8)
                if raw is None:
                    return None
                length = struct.unpack("!Q", raw)[0]
            if length > MAX_FRAME_BYTES:
                self.send_frame(0x8, struct.pack("!H", 1009))
                return None
            if not masked:
                self.send_frame(0x8, struct.pack("!H", 1002))
                return None
            mask = self.recv_exact(4)
            if mask is None:
                return None
            payload = self.recv_exact(length) if length else b""
            if payload is None:
                return None
            unmasked = bytes(byte ^ mask[index % 4] for index, byte in enumerate(payload))

            if opcode == 0x8:  # close
                self.send_frame(0x8, b"")
                return None
            if opcode == 0x9:  # ping
                self.send_frame(0xA, unmasked)
                continue
            if opcode == 0xA:  # pong
                continue
            if opcode not in (0x0, 0x1):
                self.send_frame(0x8, struct.pack("!H", 1003))
                return None
            total += len(unmasked)
            if total > MAX_REQUEST_BYTES:
                self.send_frame(0x8, struct.pack("!H", 1009))
                return None
            fragments.extend(unmasked)
            if fin:
                try:
                    return fragments.decode("utf-8")
                except UnicodeDecodeError:
                    return None


class BridgeServer:
    def __init__(self, workspace: Workspace, token: str, host: str = "127.0.0.1", port: int = 8765):
        if not token:
            raise ValueError("桥接令牌不能为空")
        self.workspace = workspace
        self.token = token
        self.host = host
        self.port = port
        self._socket: socket.socket | None = None
        self._stop = threading.Event()
        self._threads: list[threading.Thread] = []
        self._lock = threading.Lock()

    def start(self) -> None:
        sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind((self.host, self.port))
        sock.listen(8)
        sock.settimeout(0.5)
        self._socket = sock
        self.port = sock.getsockname()[1]

    def stop(self) -> None:
        self._stop.set()
        if self._socket is not None:
            try:
                self._socket.close()
            except OSError:
                pass
            self._socket = None

    def serve_forever(self) -> None:
        if self._socket is None:
            self.start()
        assert self._socket is not None
        log(f"桥接服务已启动 ws://{self.host}:{self.port}/ws 工作区={self.workspace.root}")
        while not self._stop.is_set():
            try:
                client, peer = self._socket.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            thread = threading.Thread(target=self._handle_client, args=(client, peer), daemon=True)
            thread.start()
            with self._lock:
                self._threads = [t for t in self._threads if t.is_alive()]
                self._threads.append(thread)

    def _handle_client(self, client: socket.socket, peer: Any) -> None:
        try:
            client.settimeout(15)
            request = b""
            while b"\r\n\r\n" not in request:
                chunk = client.recv(4096)
                if not chunk:
                    return
                request += chunk
                if len(request) > MAX_HTTP_HEADER:
                    return
            head, _, _rest = request.partition(b"\r\n\r\n")
            lines = head.decode("utf-8", errors="replace").split("\r\n")
            if not lines:
                return
            request_line = lines[0].split(" ")
            headers: dict[str, str] = {}
            for line in lines[1:]:
                if ":" in line:
                    key, value = line.split(":", 1)
                    headers[key.strip().lower()] = value.strip()
            if (
                len(request_line) < 2
                or request_line[0] != "GET"
                or headers.get("upgrade", "").lower() != "websocket"
                or "upgrade" not in headers.get("connection", "").lower()
                or "sec-websocket-key" not in headers
            ):
                self._send_http(client, 400, "Bad Request")
                return
            auth = headers.get("authorization", "")
            expected = "Bearer " + self.token
            if not hmac.compare_digest(auth, expected):
                self._send_http(client, 401, "Unauthorized")
                return
            key = headers["sec-websocket-key"]
            accept = base64.b64encode(
                hashlib.sha1((key + WS_GUID).encode("ascii")).digest()
            ).decode("ascii")
            response = (
                "HTTP/1.1 101 Switching Protocols\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                f"Sec-WebSocket-Accept: {accept}\r\n"
                "\r\n"
            )
            client.sendall(response.encode("ascii"))
            client.settimeout(None)
            connection = WebSocketConnection(client, peer)
            self._serve_connection(connection)
        except OSError:
            pass
        finally:
            try:
                client.close()
            except OSError:
                pass

    @staticmethod
    def _send_http(client: socket.socket, code: int, reason: str) -> None:
        body = f"{code} {reason}\n".encode("ascii")
        head = (
            f"HTTP/1.1 {code} {reason}\r\n"
            "Content-Type: text/plain\r\n"
            f"Content-Length: {len(body)}\r\n"
            "Connection: close\r\n"
            "\r\n"
        )
        client.sendall(head.encode("ascii") + body)

    def _serve_connection(self, connection: WebSocketConnection) -> None:
        log(f"桥接客户端已连接 {connection.peer[0]}:{connection.peer[1]}")
        try:
            while not self._stop.is_set():
                message = connection.recv_message()
                if message is None:
                    break
                try:
                    payload = json.loads(message)
                    if not isinstance(payload, dict):
                        raise ValueError("payload is not an object")
                except (ValueError, TypeError):
                    connection.send_json({"type": "response", "id": "", "ok": False, "error": "无效 JSON"})
                    continue
                request_id = payload.get("id", "")
                msg_type = payload.get("type", "")
                if msg_type == "ping":
                    connection.send_json(
                        {
                            "type": "pong",
                            "id": request_id,
                            "ok": True,
                            "workspace": str(self.workspace.root),
                            "version": 1,
                        }
                    )
                    continue
                if msg_type == "request":
                    tool = payload.get("tool", "")
                    arguments = payload.get("arguments", {})
                    if not isinstance(arguments, dict):
                        arguments = {}
                    try:
                        result = self.workspace.dispatch(str(tool), arguments)
                    except ToolError as exc:
                        result = {"ok": False, "output": str(exc)}
                    except Exception as exc:  # keep the service alive on unexpected errors
                        log(f"工具执行异常 {tool}: {type(exc).__name__}")
                        result = {"ok": False, "output": f"桥接服务内部错误：{type(exc).__name__}"}
                    output_text = str(result.get("output", ""))
                    response = {
                        "type": "response",
                        "id": request_id,
                        "ok": bool(result.get("ok", False)),
                        "output": output_text,
                    }
                    if not response["ok"]:
                        response["error"] = output_text
                    connection.send_json(response)
                    log(f"工具 {tool} 完成 ok={response['ok']}")
                    continue
                connection.send_json(
                    {
                        "type": "response",
                        "id": request_id,
                        "ok": False,
                        "error": f"未知消息类型：{msg_type}",
                    }
                )
        finally:
            log(f"桥接客户端已断开 {connection.peer[0]}:{connection.peer[1]}")


def load_token(args: argparse.Namespace) -> str:
    if args.token_file:
        try:
            token = Path(args.token_file).expanduser().read_text(encoding="utf-8").strip()
        except OSError as exc:
            raise SystemExit(f"读取令牌文件失败：{exc}") from exc
    else:
        token = args.token or os.environ.get("CLAUDE_ZERO_BRIDGE_TOKEN", "")
    token = token.strip()
    if not token:
        raise SystemExit(
            "缺少桥接令牌：请设置环境变量 CLAUDE_ZERO_BRIDGE_TOKEN，或使用 --token-file / --token。"
        )
    if len(token) < 8:
        raise SystemExit("桥接令牌过短，请至少使用 8 个字符。")
    return token


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Claude Zero 电脑端桥接服务")
    parser.add_argument("--host", default="127.0.0.1", help="监听地址，默认 127.0.0.1；局域网使用 0.0.0.0")
    parser.add_argument("--port", type=int, default=8765, help="监听端口，默认 8765")
    parser.add_argument("--workspace", default=".", help="允许访问的工作区目录")
    parser.add_argument("--token", default="", help="桥接令牌（建议改用环境变量或令牌文件）")
    parser.add_argument("--token-file", default="", help="从文件读取桥接令牌")
    args = parser.parse_args(argv)

    token = load_token(args)
    try:
        workspace = Workspace(args.workspace)
    except ValueError as exc:
        raise SystemExit(str(exc)) from exc
    try:
        server = BridgeServer(workspace, token, args.host, args.port)
        server.start()
    except OSError as exc:
        raise SystemExit(f"启动桥接服务失败：{exc}") from exc

    def stop_handler(_signum: int, _frame: Any) -> None:
        server.stop()

    signal.signal(signal.SIGINT, stop_handler)
    signal.signal(signal.SIGTERM, stop_handler)
    try:
        server.serve_forever()
    finally:
        server.stop()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
