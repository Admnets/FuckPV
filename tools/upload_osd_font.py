#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""upload_osd_font.py — загрузка OSD-шрифта MAX7456 (.mcm) в SITL-мост
Betaflight (`fc_e2e_bridge`) по MSP_OSD_CHAR_WRITE (T-078).

Инструмент повторяет путь Font Manager Betaflight Configurator:
  .mcm (256 x 64 = 16 384 Б) -> компактный шрифт (256 x 54 = 13 824 Б,
  `tools/osd_mcm.py`) -> 256 MSP v1 запросов MSP_OSD_CHAR_WRITE (cmd 87)
  с payload `[addr, 54 байта]` по TCP к fc_e2e_bridge (по умолчанию
  127.0.0.1:5761).

Только стандартная библиотека Python 3.11+, детерминированно.

Использование:
    python tools/upload_osd_font.py font.mcm
    python tools/upload_osd_font.py font.mcm --host 127.0.0.1 --port 5761
    python tools/upload_osd_font.py font.mcm --logo        # глифы 0xA0..0xFF
    python tools/upload_osd_font.py font.mcm --first 160 --last 255

Коды возврата:
  0 — шрифт загружен (все глифы подтверждены ответом FC);
  1 — ошибка аргументов/формата/чтения .mcm;
  2 — ошибка соединения/таймаут/нарушение MSP-протокола;
  3 — FC вернул отрицательный ответ ($M!) или неожиданную команду.
"""
from __future__ import annotations

import argparse
import socket
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import osd_mcm  # noqa: E402

MSP_OSD_CHAR_WRITE = 87
GLYPH_BYTES = 54
GLYPHS = 256
DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 5761
DEFAULT_TIMEOUT = 5.0
LOGO_FIRST = 0xA0
LOGO_LAST = 0xFF


class ProtocolError(Exception):
    """Ошибка MSP-обмена с мостом."""


class NegativeReplyError(Exception):
    """FC вернул отрицательный ответ MSP ($M!)."""


def msp_v1_frame(cmd: int, payload: bytes = b"") -> bytes:
    """Собрать MSP v1 запрос: `$M<` + len + cmd + payload + XOR CRC."""
    body = bytes((len(payload) & 0xFF, cmd & 0xFF)) + payload
    crc = 0
    for b in body:
        crc ^= b
    return b"$M<" + body + bytes((crc,))


def build_char_write(addr: int, glyph: bytes) -> bytes:
    """MSP_OSD_CHAR_WRITE для одного глифа: [addr u8, 54 байта]."""
    if not 0 <= addr < GLYPHS:
        raise ValueError("glyph address out of range")
    if len(glyph) != GLYPH_BYTES:
        raise ValueError("glyph must be 54 bytes")
    return msp_v1_frame(MSP_OSD_CHAR_WRITE, bytes((addr,)) + glyph)


def load_compact_mcm(path: Path) -> bytes:
    """Прочитать .mcm и преобразовать в компактный шрифт 13 824 Б."""
    data = path.read_bytes()
    return osd_mcm.mcm_to_compact(data)


class MspStream:
    """Потоковый разбор MSP v1 ответов поверх TCP-сокета."""

    def __init__(self, sock: socket.socket, timeout: float) -> None:
        self._sock = sock
        self._timeout = timeout
        self._buf = bytearray()

    def _fill(self) -> None:
        chunk = self._sock.recv(4096)
        if not chunk:
            raise ProtocolError("connection closed by bridge")
        self._buf.extend(chunk)

    def read_reply(self, timeout: float | None = None) -> tuple[str, int, bytes]:
        """Прочитать один MSP v1 ответ: ('ok'|'err', cmd, payload)."""
        t = self._timeout if timeout is None else timeout
        self._sock.settimeout(t)
        while True:
            # Ищем начало кадра '$M>' или '$M!'.
            start = -1
            err = False
            for i in range(max(0, len(self._buf) - 2)):
                if (self._buf[i] == 0x24 and self._buf[i + 1] == 0x4D and
                        self._buf[i + 2] in (0x3E, 0x21)):
                    start = i
                    err = self._buf[i + 2] == 0x21
                    break
            if start < 0:
                if len(self._buf) > 2:
                    del self._buf[:-2]
                self._fill()
                continue
            if len(self._buf) < start + 6:
                self._fill()
                continue
            plen = self._buf[start + 3]
            flen = 6 + plen
            if len(self._buf) < start + flen:
                self._fill()
                continue
            body = self._buf[start + 3:start + 5 + plen]
            crc = 0
            for b in body:
                crc ^= b
            if crc != self._buf[start + 5 + plen]:
                raise ProtocolError("bad MSP reply CRC")
            cmd = self._buf[start + 4]
            payload = bytes(self._buf[start + 5:start + 5 + plen])
            del self._buf[:start + flen]
            return ("err" if err else "ok", cmd, payload)


def upload_font(compact: bytes, host: str, port: int, timeout: float,
                first: int, last: int, progress) -> int:
    """Отправить глифы first..last по MSP_OSD_CHAR_WRITE; вернуть число."""
    glyphs = []
    for addr in range(first, last + 1):
        off = addr * GLYPH_BYTES
        glyphs.append((addr, compact[off:off + GLYPH_BYTES]))
    total = len(glyphs)
    sent = 0
    try:
        sock = socket.create_connection((host, port), timeout=timeout)
    except OSError as exc:
        raise ConnectionError(f"cannot connect to {host}:{port}: {exc}") from exc
    with sock:
        stream = MspStream(sock, timeout)
        for addr, glyph in glyphs:
            try:
                sock.sendall(build_char_write(addr, glyph))
                kind, cmd, _payload = stream.read_reply()
            except (OSError, socket.timeout) as exc:
                raise ProtocolError(f"glyph 0x{addr:02X}: exchange failed: {exc}") from exc
            if kind == "err":
                raise NegativeReplyError(f"glyph 0x{addr:02X}: FC returned $M!")
            if cmd != MSP_OSD_CHAR_WRITE:
                raise ProtocolError(
                    f"glyph 0x{addr:02X}: unexpected reply cmd {cmd}"
                )
            sent += 1
            if progress and (sent == total or sent % 16 == 0):
                progress(sent, total, addr)
    return sent


def build_parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(
        description="Загрузка OSD-шрифта MAX7456 (.mcm) через MSP_OSD_CHAR_WRITE (T-078)"
    )
    ap.add_argument("font", type=Path, help="входной .mcm (256 x 64 = 16 384 Б)")
    ap.add_argument("--host", default=DEFAULT_HOST, help="адрес моста (127.0.0.1)")
    ap.add_argument("--port", type=int, default=DEFAULT_PORT, help="TCP-порт (5761)")
    ap.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT,
                    help="таймаут сокета, с (по умолчанию 5)")
    ap.add_argument("--first", type=int, default=None, help="первый глиф 0..255")
    ap.add_argument("--last", type=int, default=None, help="последний глиф 0..255")
    ap.add_argument("--logo", action="store_true",
                    help="загрузить только блок стартовой картинки/логотипа 0xA0..0xFF")
    ap.add_argument("--quiet", action="store_true", help="без прогресса/итога")
    ap.add_argument("--compact-out", type=Path, default=None,
                    help="сохранить компактный шрифт 13 824 Б (отладка)")
    return ap


def main(argv: list[str] | None = None) -> int:
    ap = build_parser()
    try:
        args = ap.parse_args(argv)
    except SystemExit as exc:
        return 1 if exc.code else 0

    if args.logo and (args.first is not None or args.last is not None):
        print("upload_osd_font: error: --logo несовместим с --first/--last",
              file=sys.stderr)
        return 1
    if args.logo:
        first, last = LOGO_FIRST, LOGO_LAST
    else:
        first = 0 if args.first is None else args.first
        last = GLYPHS - 1 if args.last is None else args.last
    if not (0 <= first < GLYPHS and 0 <= last < GLYPHS and first <= last):
        print("upload_osd_font: error: диапазон глифов должен быть 0..255 и first <= last",
              file=sys.stderr)
        return 1
    if not (0.0 < args.timeout <= 600.0):
        print("upload_osd_font: error: --timeout должен быть > 0", file=sys.stderr)
        return 1
    if not (1 <= args.port <= 65535):
        print("upload_osd_font: error: --port должен быть 1..65535", file=sys.stderr)
        return 1

    try:
        compact = load_compact_mcm(args.font)
    except (osd_mcm.FormatError, OSError) as exc:
        print(f"upload_osd_font: error: {exc}", file=sys.stderr)
        return 1
    if args.compact_out is not None:
        try:
            args.compact_out.write_bytes(compact)
        except OSError as exc:
            print(f"upload_osd_font: error: {exc}", file=sys.stderr)
            return 1

    def progress(sent: int, total: int, addr: int) -> None:
        print(f"upload_osd_font: {sent}/{total} (0x{addr:02X})", flush=True)

    try:
        sent = upload_font(compact, args.host, args.port, args.timeout,
                           first, last, None if args.quiet else progress)
    except ConnectionError as exc:
        print(f"upload_osd_font: error: {exc}", file=sys.stderr)
        return 2
    except ProtocolError as exc:
        print(f"upload_osd_font: error: {exc}", file=sys.stderr)
        return 2
    except NegativeReplyError as exc:
        print(f"upload_osd_font: error: {exc}", file=sys.stderr)
        return 3
    if not args.quiet:
        print(f"upload_osd_font: uploaded {sent} glyphs "
              f"(0x{first:02X}..0x{last:02X}) to {args.host}:{args.port}", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
