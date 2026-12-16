#!/usr/bin/env python3
"""coff_rename_sections.py — переименование секций .data/.bss в COFF-библиотеке.

T-017: для host-HAL Betaflight soft-reset между прогонами использует именованные
секции bf_data/bf_bss (PE section table fallback в fc_host.c). На Linux их
переименовывает GNU objcopy (CMake POST_BUILD). На Windows clang-cl GNU objcopy
недоступен, а llvm-objcopy не поддерживает --rename-section для COFF, поэтому
скрипт переписывает имена секций прямо в COFF-объектах внутри .lib/.a архива:
  .data -> bf_data, .bss -> bf_bss
Имена укладываются в 8 байт inline-поля COFF, размер архива и смещения не
меняются. Скрипт не зависит от внешних инструментов (только stdlib Python 3.11+).

Запуск:
  python scripts/coff_rename_sections.py <archive.lib>
Коды: 0 — OK, 1 — ошибка/не найдены ожидаемые секции, 2 — ошибка аргументов.
"""
from __future__ import annotations

import os
import sys
import tempfile
from pathlib import Path

AR_MAGIC = b"!<arch>\n"
COFF_MACHINES = {0x014C, 0x8664, 0xAA64, 0x01C0, 0x01C4, 0x0200}
RENAME_MAP = {
    b".data\x00\x00\x00": b"bf_data\x00",
    b".bss\x00\x00\x00\x00": b"bf_bss\x00\x00",
}


def _u16(buf: bytearray, off: int) -> int:
    return buf[off] | (buf[off + 1] << 8)


def _process_coff(buf: bytearray) -> tuple[int, int] | None:
    """Переименовывает секции в COFF-объекте на месте.

    Возвращает (renamed_data, renamed_bss) или None, если member не COFF-объект.
    """
    if len(buf) < 20:
        return None
    if _u16(buf, 0) not in COFF_MACHINES:
        return None
    nsec = _u16(buf, 2)
    opt_size = _u16(buf, 16)
    if nsec == 0 or nsec > 4096:
        return None
    sec_off = 20 + opt_size
    if sec_off + nsec * 40 > len(buf):
        return None
    data_count = 0
    bss_count = 0
    for i in range(nsec):
        off = sec_off + i * 40
        raw = bytes(buf[off:off + 8])
        new = RENAME_MAP.get(raw)
        if new is None:
            continue
        buf[off:off + 8] = new
        if new.startswith(b"bf_data"):
            data_count += 1
        else:
            bss_count += 1
    return data_count, bss_count


def _process_archive(path: Path, data: bytearray) -> tuple[int, int, int]:
    if not bytes(data).startswith(AR_MAGIC):
        raise ValueError(f"{path}: не ar-архив (нет сигнатуры !<arch>)")
    pos = len(AR_MAGIC)
    objects = total_data = total_bss = 0
    while pos < len(data):
        if pos + 60 > len(data):
            raise ValueError(f"{path}: обрезанный заголовок члена архива на {pos}")
        hdr = data[pos:pos + 60]
        if hdr[58:60] != b"`\n":
            raise ValueError(f"{path}: некорректный заголовок члена архива на {pos}")
        try:
            size = int(bytes(hdr[48:58]).strip() or b"0")
        except ValueError as exc:
            raise ValueError(f"{path}: некорректный размер члена архива на {pos}") from exc
        start = pos + 60
        end = start + size
        if end + (size & 1) > len(data) and end > len(data):
            raise ValueError(f"{path}: член архива выходит за границу файла на {pos}")
        if end > len(data):
            raise ValueError(f"{path}: член архива выходит за границу файла на {pos}")
        member = data[start:end]
        res = _process_coff(member)
        if res is not None:
            data[start:end] = member
            objects += 1
            total_data += res[0]
            total_bss += res[1]
        pos = end
        if pos & 1:
            pos += 1
    return objects, total_data, total_bss


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def main() -> int:
    _utf8_stdio()
    if len(sys.argv) != 2:
        print("usage: coff_rename_sections.py <archive.lib>", file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    if not path.is_file():
        print(f"ERROR: файл не найден: {path}", file=sys.stderr)
        return 2
    try:
        data = bytearray(path.read_bytes())
        objects, total_data, total_bss = _process_archive(path, data)
    except (OSError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    if objects == 0:
        print(f"ERROR: {path}: не найдено COFF-объектов в архиве", file=sys.stderr)
        return 1
    if total_data == 0 or total_bss == 0:
        print(f"ERROR: {path}: ожидались секции .data и .bss "
              f"(найдено .data={total_data}, .bss={total_bss}, объектов={objects})",
              file=sys.stderr)
        return 1

    fd, tmp_name = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=str(path.parent))
    try:
        with os.fdopen(fd, "wb") as fh:
            fh.write(data)
        os.replace(tmp_name, path)
    except OSError:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise
    print(f"coff_rename_sections: {path.name}: объектов={objects}, "
          f".data->bf_data={total_data}, .bss->bf_bss={total_bss}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
