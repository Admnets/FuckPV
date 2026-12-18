#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test_upload_osd_font.py — ctest driver for tools/upload_osd_font.py (T-078).

Checks:
  * .mcm (256 x 64 = 16 384 B) -> MSP_OSD_CHAR_WRITE (cmd 87) frames
    [addr u8, 54 data bytes] with valid MSP v1 framing/XOR CRC over TCP;
  * padding (10 B per glyph) ignored; all 256 glyphs and logo block 0xA0..0xFF;
  * --first/--last, --compact-out, progress and --quiet output;
  * error codes: bad args/format/file (1), connection/TCP timeout/closed/bad
    CRC/unexpected cmd (2), FC negative reply $M! (3);
  * determinism of the emitted MSP byte stream.
"""
from __future__ import annotations

import argparse
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

CHECKS = 0
FAILS = 0

GLYPHS = 256
GLYPH_BYTES = 54
MCM_GLYPH_BYTES = 64
COMPACT_BYTES = GLYPHS * GLYPH_BYTES
MCM_BYTES = GLYPHS * MCM_GLYPH_BYTES
MSP_OSD_CHAR_WRITE = 87


def check(cond: bool, msg: str) -> None:
    global CHECKS, FAILS
    CHECKS += 1
    if not cond:
        FAILS += 1
        print(f"FAIL: {msg}")


def run_tool(tool: Path, args: list) -> subprocess.CompletedProcess[str]:
    env = dict(os.environ)
    env["PYTHONUTF8"] = "1"
    return subprocess.run(
        [sys.executable, str(tool)] + [str(a) for a in args],
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=30,
    )


def make_compact() -> bytes:
    return bytes((i * 73 + 19) & 0xFF for i in range(COMPACT_BYTES))


def make_mcm(compact: bytes) -> bytes:
    out = bytearray()
    for g in range(GLYPHS):
        start = g * GLYPH_BYTES
        out.extend(compact[start:start + GLYPH_BYTES])
        out.extend(bytes(((g * 7 + j * 13 + 0x5A) & 0xFF) for j in range(10)))
    return bytes(out)


def msp_reply(kind: bytes, cmd: int, payload: bytes = b"") -> bytes:
    body = bytes((len(payload), cmd)) + payload
    crc = 0
    for b in body:
        crc ^= b
    return b"$M" + kind + body + bytes((crc,))


def parse_requests(buf: bytes) -> tuple[list[tuple[int, bytes]], bytes]:
    frames: list[tuple[int, bytes]] = []
    i = 0
    while i + 6 <= len(buf):
        if buf[i:i + 3] != b"$M<":
            i += 1
            continue
        n = buf[i + 3]
        flen = 6 + n
        if i + flen > len(buf):
            break
        body = buf[i + 3:i + 5 + n]
        crc = 0
        for b in body:
            crc ^= b
        if crc != buf[i + 5 + n]:
            raise ValueError("bad request CRC")
        frames.append((buf[i + 4], bytes(buf[i + 5:i + 5 + n])))
        i += flen
    return frames, buf[i:]


class FakeBridge:
    """Мини-сервер MSP v1 на 127.0.0.1:0 (эмулирует FC-сторону моста)."""

    def __init__(self, mode: str = "ok", fail_at: int = 0) -> None:
        self.mode = mode
        self.fail_at = fail_at
        self.frames: list[tuple[int, bytes]] = []
        self.raw_frames: list[bytes] = []
        self.errors: list[str] = []
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.port = self.server.getsockname()[1]
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def __enter__(self) -> "FakeBridge":
        self._thread.start()
        return self

    def __exit__(self, *exc) -> None:
        self.server.close()
        self._thread.join(timeout=5.0)

    def _serve(self) -> None:
        try:
            self.server.settimeout(5.0)
            conn, _addr = self.server.accept()
        except OSError:
            return
        with conn:
            conn.settimeout(0.5)
            buf = b""
            try:
                while True:
                    try:
                        chunk = conn.recv(4096)
                    except socket.timeout:
                        continue
                    if not chunk:
                        break
                    buf += chunk
                    frames, buf = parse_requests(buf)
                    for cmd, payload in frames:
                        if self.mode == "timeout":
                            continue
                        if self.mode == "close":
                            return
                        if self.mode == "badcrc":
                            bad = bytearray(msp_reply(b">", cmd))
                            bad[-1] ^= 0xFF
                            conn.sendall(bytes(bad))
                            continue
                        if self.mode == "wrongcmd":
                            conn.sendall(msp_reply(b">", 1))
                            continue
                        if self.mode == "negative" and len(self.frames) >= self.fail_at:
                            conn.sendall(msp_reply(b"!", cmd))
                            continue
                        self.frames.append((cmd, payload))
                        reply = msp_reply(b">", cmd)
                        if self.mode == "split":
                            mid = len(reply) // 2
                            conn.sendall(reply[:mid])
                            time.sleep(0.001)
                            conn.sendall(reply[mid:])
                        else:
                            conn.sendall(reply)
            except OSError as exc:
                self.errors.append(str(exc))


def check_frames(frames: list[tuple[int, bytes]], compact: bytes,
                 first: int, last: int, label: str) -> None:
    expected = last - first + 1
    check(len(frames) == expected, f"{label}: {expected} frames (got {len(frames)})")
    ok = len(frames) == expected
    if ok:
        for idx, (cmd, payload) in enumerate(frames):
            addr = first + idx
            glyph = compact[addr * GLYPH_BYTES:(addr + 1) * GLYPH_BYTES]
            if cmd != MSP_OSD_CHAR_WRITE or len(payload) != GLYPH_BYTES + 1:
                ok = False
                break
            if payload[0] != addr or payload[1:] != glyph:
                ok = False
                break
    check(ok, f"{label}: commands/payloads match glyphs {first}..{last}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--tool", required=True, type=Path)
    ap.add_argument("--workdir", required=True, type=Path)
    args = ap.parse_args()

    tool = args.tool.resolve()
    work = args.workdir.resolve()
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, exist_ok=True)
    check(tool.is_file(), f"tool exists: {tool}")
    if not tool.is_file():
        print(f"checks={CHECKS} fails={FAILS}")
        return 1

    compact = make_compact()
    mcm_path = work / "test_font.mcm"
    mcm_path.write_bytes(make_mcm(compact))

    # 1. Полная загрузка 256 глифов через TCP: формат/CRC/payload.
    with FakeBridge("ok") as srv:
        res = run_tool(tool, [mcm_path, "--host", "127.0.0.1",
                              "--port", srv.port, "--timeout", "3"])
    check(res.returncode == 0, "full: exit 0")
    check("uploaded 256 glyphs" in res.stdout, "full: summary printed")
    check(len(res.stdout.strip().splitlines()) >= 17, "full: progress printed")
    check_frames(srv.frames, compact, 0, 255, "full")

    # 2. --quiet: без вывода, тот же поток байт.
    with FakeBridge("ok") as srv2:
        res = run_tool(tool, [mcm_path, "--host", "127.0.0.1",
                              "--port", srv2.port, "--timeout", "3", "--quiet"])
    check(res.returncode == 0 and res.stdout == "" and res.stderr == "",
          "quiet: exit 0 and no output")
    check_frames(srv2.frames, compact, 0, 255, "quiet")
    check(srv2.frames == srv.frames, "determinism: identical frame sequence across runs")

    # 3. Блок логотипа/стартовой картинки 0xA0..0xFF.
    with FakeBridge("ok") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--logo", "--quiet"])
    check(res.returncode == 0, "logo: exit 0")
    check_frames(srv.frames, compact, 0xA0, 0xFF, "logo")

    # 4. --first/--last и --compact-out.
    out_compact = work / "out.compact"
    with FakeBridge("ok") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--first", "10",
                              "--last", "12", "--compact-out", out_compact])
    check(res.returncode == 0, "subset: exit 0")
    check("uploaded 3 glyphs" in res.stdout and "(0x0C)" in res.stdout,
          "subset: progress/final summary")
    check_frames(srv.frames, compact, 10, 12, "subset")
    check(out_compact.is_file() and out_compact.read_bytes() == compact,
          "compact-out: 13824 bytes equal converted font")

    # 5. Разбитые ответы сервера (частичные чтения TCP).
    with FakeBridge("split") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--first", "0",
                              "--last", "7", "--quiet"])
    check(res.returncode == 0, "split: fragmented replies accepted")
    check_frames(srv.frames, compact, 0, 7, "split")

    # 6. Ошибки формата/аргументов/файла -> код 1.
    res = run_tool(tool, [work / "missing.mcm"])
    check(res.returncode == 1 and "error" in res.stderr, "missing file -> 1")
    short = work / "short.mcm"
    short.write_bytes(b"\x00" * (MCM_BYTES - 1))
    res = run_tool(tool, [short])
    check(res.returncode == 1 and "error" in res.stderr, "short .mcm -> 1")
    longf = work / "long.mcm"
    longf.write_bytes(b"\x00" * (MCM_BYTES + 1))
    res = run_tool(tool, [longf])
    check(res.returncode == 1 and "error" in res.stderr, "long .mcm -> 1")
    res = run_tool(tool, [mcm_path, "--first", "20", "--last", "10"])
    check(res.returncode == 1, "first > last -> 1")
    res = run_tool(tool, [mcm_path, "--first", "256"])
    check(res.returncode == 1, "address 256 out of range -> 1")
    res = run_tool(tool, [mcm_path, "--logo", "--first", "5"])
    check(res.returncode == 1, "--logo with --first -> 1")
    res = run_tool(tool, [mcm_path, "--port", "0"])
    check(res.returncode == 1, "port 0 -> 1")
    res = run_tool(tool, [mcm_path, "--timeout", "0"])
    check(res.returncode == 1, "timeout 0 -> 1")

    # 7. Ошибки сети/протокола -> код 2.
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    probe.bind(("127.0.0.1", 0))
    closed_port = probe.getsockname()[1]
    probe.close()
    res = run_tool(tool, [mcm_path, "--port", closed_port, "--timeout", "0.5",
                          "--first", "0", "--last", "0"])
    check(res.returncode == 2 and "error" in res.stderr,
          "connection refused -> 2")
    with FakeBridge("timeout") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--timeout", "0.2",
                              "--first", "0", "--last", "0", "--quiet"])
    check(res.returncode == 2 and "error" in res.stderr, "reply timeout -> 2")
    with FakeBridge("close") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--timeout", "1",
                              "--first", "0", "--last", "0", "--quiet"])
    check(res.returncode == 2, "closed connection -> 2")
    with FakeBridge("badcrc") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--timeout", "1",
                              "--first", "0", "--last", "0", "--quiet"])
    check(res.returncode == 2 and "CRC" in res.stderr, "bad reply CRC -> 2")
    with FakeBridge("wrongcmd") as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--timeout", "1",
                              "--first", "0", "--last", "0", "--quiet"])
    check(res.returncode == 2 and "unexpected" in res.stderr,
          "unexpected reply cmd -> 2")

    # 8. Отрицательный ответ FC ($M!) -> код 3.
    with FakeBridge("negative", fail_at=2) as srv:
        res = run_tool(tool, [mcm_path, "--port", srv.port, "--timeout", "2",
                              "--first", "0", "--last", "3", "--quiet"])
    check(res.returncode == 3 and "$M!" in res.stderr,
          "negative reply -> 3")
    check(len(srv.frames) == 2, "negative reply: frames before failure recorded")

    print(f"checks={CHECKS} fails={FAILS}")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
