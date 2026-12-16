#!/usr/bin/env python3
"""betaflight_patchset.py — надёжное применение патч-сета Betaflight (T-005/T-017).

Копирование submodule выполняет prepare_betaflight.cmake; этот скрипт применяет
патчи *.patch по порядку имён к каталогу bf-src:
  * нормализует CRLF -> LF в патче и затрагиваемых целевых файлах (Windows
    checkout с autocrlf=true не ломает контекст; результат эквивалентен Linux);
  * ищет GNU patch в PATH и стандартных каталогах Git for Windows/msys;
  * при отсутствии/неприменимости patch использует `git apply` как фолбэк;
  * каждый патч проверяется dry-run/--check до применения и по коду возврата.

Запуск:
  python scripts/betaflight_patchset.py --src-dir build/bf-src --patch-dir src/fc_sitl/patches
Коды: 0 — все патчи применены, 1 — ошибка применения/инструментов, 2 — аргументы.
"""
from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

PATCH_HINTS = [
    r"C:/Program Files/Git/usr/bin",
    r"C:/Program Files/Git/bin",
    r"C:/Program Files/Git/cmd",
    r"C:/Program Files (x86)/Git/usr/bin",
    r"C:/msys64/usr/bin",
    "/usr/bin",
    "/bin",
]


def find_tool(names: list[str], hints: list[str]) -> str | None:
    # Известные каталоги Git for Windows/msys важнее PATH: на раннере в PATH
    # может найтись посторонний patch.exe (например, из Strawberry Perl).
    for hint in hints:
        for name in names:
            cand = Path(hint) / name
            if cand.is_file():
                return str(cand)
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


def run(cmd: list[str], cwd: Path | None = None, timeout: int = 120,
        env: dict[str, str] | None = None) -> tuple[int, str]:
    try:
        p = subprocess.run(cmd, cwd=str(cwd) if cwd else None, capture_output=True,
                           stdin=subprocess.DEVNULL, text=True, encoding="utf-8",
                           errors="replace", timeout=timeout, env=env)
    except subprocess.TimeoutExpired as exc:
        return 124, f"timeout {timeout}s: {exc.cmd}"
    except (OSError, subprocess.SubprocessError) as exc:
        return 127, str(exc)
    out = (p.stdout or "") + (p.stderr or "")
    return p.returncode, out.strip()


def patch_targets(patch_bytes: bytes) -> list[str]:
    targets: list[str] = []
    for line in patch_bytes.splitlines():
        if line.startswith((b"+++ b/", b"--- a/")):
            rel = line[6:].decode("utf-8", "replace").split("\t", 1)[0].strip()
            if rel and rel != "/dev/null" and rel not in targets:
                targets.append(rel)
    return targets


def normalize_patch(patch_path: Path, tmp_dir: Path) -> Path:
    data = patch_path.read_bytes().replace(b"\r\n", b"\n")
    # git apply требует extended header `new file mode` для новых файлов
    # (в патчах 0001..0021 он отсутствует; GNU patch обходится без него).
    lines = data.splitlines(keepends=True)
    fixed: list[bytes] = []
    for i, line in enumerate(lines):
        fixed.append(line)
        if (line.startswith(b"diff --git ") and i + 1 < len(lines)
                and lines[i + 1].startswith(b"--- /dev/null")):
            fixed.append(b"new file mode 100644\n")
    out = tmp_dir / patch_path.name
    out.write_bytes(b"".join(fixed))
    return out


def normalize_targets(src_dir: Path, patch_bytes: bytes) -> None:
    for rel in patch_targets(patch_bytes):
        p = src_dir / rel
        if not p.is_file():
            continue
        data = p.read_bytes()
        if b"\r\n" in data:
            p.write_bytes(data.replace(b"\r\n", b"\n"))


def _apply_with_patch(src_dir: Path, lf_patch: Path, patch_exe: str) -> tuple[bool, str]:
    rc, out = run([patch_exe, "-p1", "--forward", "--batch", "--dry-run",
                   "-d", str(src_dir), "-i", str(lf_patch)])
    if rc != 0:
        return False, f"patch --dry-run (rc={rc}): {out}"
    rc, out = run([patch_exe, "-p1", "--forward", "--batch",
                   "-d", str(src_dir), "-i", str(lf_patch)])
    if rc == 0:
        return True, ""
    return False, f"patch (rc={rc}): {out}"


def _apply_with_git(src_dir: Path, lf_patch: Path, git_exe: str) -> tuple[bool, str]:
    # bf-src лежит внутри build/ родительского репозитория: запрещаем git
    # подниматься к чужому .git, чтобы apply работал как самостоятельный
    # патчер и не зависел от .gitignore родителя.
    env = os.environ.copy()
    env["GIT_CEILING_DIRECTORIES"] = str(src_dir.resolve().parent)
    rc, out = run([git_exe, "-C", str(src_dir), "apply", "--check",
                   "--whitespace=nowarn", "-p1", str(lf_patch)], env=env)
    if rc != 0:
        return False, f"git apply --check (rc={rc}): {out}"
    rc, out = run([git_exe, "-C", str(src_dir), "apply",
                   "--whitespace=nowarn", "-p1", str(lf_patch)], env=env)
    if rc == 0:
        return True, ""
    return False, f"git apply (rc={rc}): {out}"


def apply_one(src_dir: Path, patch_file: Path, patch_exe: str | None,
              git_exe: str | None, tmp_dir: Path) -> tuple[bool, str]:
    lf_patch = normalize_patch(patch_file, tmp_dir)
    patch_bytes = lf_patch.read_bytes()
    normalize_targets(src_dir, patch_bytes)
    logs: list[str] = []

    # GNU patch — основной инструмент на всех платформах (stdin закрыт,
    # таймаут на вызов); git apply — фолбэк для окружений без patch.
    attempts: list[tuple[str, Callable[[], tuple[bool, str]]]] = []
    if patch_exe:
        attempts.append(("patch", lambda: _apply_with_patch(src_dir, lf_patch, patch_exe)))
    if git_exe:
        attempts.append(("git", lambda: _apply_with_git(src_dir, lf_patch, git_exe)))

    for _, attempt in attempts:
        ok, log = attempt()
        if ok:
            return True, ""
        logs.append(log)
    return False, "\n".join(logs)


def _utf8_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass


def main() -> int:
    _utf8_stdio()
    ap = argparse.ArgumentParser(description="Применение патч-сета Betaflight")
    ap.add_argument("--src-dir", type=Path, required=True)
    ap.add_argument("--patch-dir", type=Path, required=True)
    ap.add_argument("--patch", default=None, help="явный путь к GNU patch")
    ap.add_argument("--git", default=None, help="явный путь к git")
    args = ap.parse_args()

    src_dir = args.src_dir.resolve()
    patch_dir = args.patch_dir.resolve()
    if not src_dir.is_dir():
        print(f"ERROR: нет каталога bf-src: {src_dir}", file=sys.stderr)
        return 2
    patches = sorted(patch_dir.glob("*.patch"))
    if not patches:
        print(f"ERROR: нет патчей в {patch_dir}", file=sys.stderr)
        return 1

    patch_exe = args.patch or find_tool(["patch", "patch.exe"], PATCH_HINTS)
    git_exe = args.git or find_tool(["git", "git.exe"], PATCH_HINTS)
    if not patch_exe and not git_exe:
        print("ERROR: не найдены ни patch, ни git", file=sys.stderr)
        return 1
    print(f"bf-src: patch={patch_exe}, git={git_exe}", flush=True)

    with tempfile.TemporaryDirectory(prefix="mt_bf_patch_") as td:
        tmp_dir = Path(td)
        for p in patches:
            print(f"bf-src: применение {p.name}...", flush=True)
            ok, log = apply_one(src_dir, p, patch_exe, git_exe, tmp_dir)
            if not ok:
                print(f"ERROR: патч не применился ({p}):\n{log}", file=sys.stderr, flush=True)
                return 1
            print(f"bf-src: применён патч {p}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
