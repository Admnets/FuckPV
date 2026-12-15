#!/usr/bin/env python3
"""check_deps.py — проверка include-графа модулей mt_fpv (C8).

Что проверяется:
  1. modules.json: все deps существуют; граф ацикличен (DFS, детерминированный порядок).
  2. Каждый #include "mt_api/<h>" в src/<module> разрешён только если модуль-владелец
     заголовка есть в deps (или это mt_types.h/mt_api.h).
  3. Запрещены обходные include: "../<чужая папка>/...", "src/...", "third_party/..." вне
     разрешённых private-путей.
  4. Системные/платформенные заголовки (SDL3, GL, pthread, windows.h, time.h, math.h, stdio.h,
     stdlib.h, ...) запрещены в core_* и fc_sitl; в render_retro разрешены только GL/GLES/KHR.
  5. Публичные заголовки include/mt_api/*.h включают только mt_api/*.h и stdint/stddef/stdbool.

Запуск: python3 ci/check_deps.py --root <repo> [--modules modules.json] [--json-out report.json]
Код возврата: 0 — чисто, 1 — есть нарушения, 2 — ошибка конфигурации.
Зависимости: только stdlib Python 3.11+.
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

INC_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')
ALLOWED_PUBLIC_STD = {"stdint.h", "stddef.h", "stdbool.h"}

# Системные заголовки, которые вообще считаются «платформенными».
PLATFORM_PREFIXES = (
    "SDL3/", "SDL/", "GL/", "GLES2/", "GLES3/", "EGL/", "KHR/", "vulkan/", "dxgi", "d3d",
)
PLATFORM_HEADERS = {
    "pthread.h", "threads.h", "windows.h", "winsock2.h", "ws2tcpip.h", "unistd.h",
    "sys/", "time.h", "dlfcn.h", "fcntl.h", "io.h", "direct.h", "process.h", "signal.h",
    "emscripten.h", "emscripten/", "webgl/", "GLES3/", "zlib.h",
}
CORE_STD_ALLOWED = {
    "stdint.h", "stddef.h", "stdbool.h", "float.h", "limits.h", "string.h",
    "stdalign.h", "inttypes.h",
}
CORE_STD_FORBIDDEN = {
    "stdlib.h", "stdio.h", "time.h", "math.h", "assert.h", "pthread.h", "windows.h",
    "unistd.h", "signal.h", "setjmp.h", "errno.h", "locale.h", "wchar.h", "stdlib.h",
}
# Системные заголовки, допустимые только в platform_* (и частично в render_retro через GL).
RENDER_ALLOWED_PREFIXES = ("GL/", "GLES2/", "GLES3/", "KHR/", "EGL/")
RENDER_ALLOWED_HEADERS = {"GL/gl.h", "GL/glext.h", "glad/gl.h"}


def module_of_path(path: Path, root: Path, modules: dict) -> str | None:
    """Самый длинный совпадающий путь модуля выигрывает (src/platform/hid > src/platform)."""
    best: tuple[int, str] | None = None
    rp = path.resolve()
    for name, info in modules.items():
        base = (root / info["path"]).resolve()
        if rp == base or base in rp.parents:
            n = len(info["path"])
            if best is None or n > best[0]:
                best = (n, name)
    return best[1] if best else None


def is_under(path: Path, base: Path) -> bool:
    p, b = path.resolve(), base.resolve()
    return p == b or b in p.parents


def load_manifest(root: Path, modules_path: Path) -> tuple[dict, dict]:
    try:
        cfg = json.loads(modules_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"ERROR: не читается {modules_path}: {exc}", file=sys.stderr)
        raise SystemExit(2)
    modules = cfg.get("modules")
    if not isinstance(modules, dict) or not modules:
        print("ERROR: modules.json: отсутствует объект 'modules'", file=sys.stderr)
        raise SystemExit(2)
    return modules, cfg.get("public_headers", {})


def check_graph(modules: dict) -> list[str]:
    errors: list[str] = []
    for name, info in modules.items():
        for dep in info.get("deps", []):
            if dep not in modules:
                errors.append(f"modules.json: {name} зависит от несуществующего модуля '{dep}'")
    WHITE, GRAY, BLACK = 0, 1, 2
    color = {m: WHITE for m in modules}
    stack: list[str] = []

    def dfs(u: str) -> None:
        color[u] = GRAY
        stack.append(u)
        for v in sorted(modules[u].get("deps", [])):
            if v not in modules:
                continue
            if color[v] == GRAY:
                cyc = " -> ".join(stack[stack.index(v):] + [v])
                errors.append(f"cycle в modules.json deps: {cyc}")
            elif color[v] == WHITE:
                dfs(v)
        stack.pop()
        color[u] = BLACK

    for m in sorted(modules):
        if color[m] == WHITE:
            dfs(m)
    return errors


def header_owner(inc: str, cfg_headers: dict, modules: dict) -> str | None:
    if not inc.startswith("mt_api/"):
        return None
    stem = Path(inc).stem + ".h"
    owner = cfg_headers.get(stem)
    if owner == "mt_api":
        return "mt_api"
    if owner:
        return owner
    if stem in modules:
        return stem
    return f"?{inc}"  # неизвестный публичный заголовок -> ошибка


def check_sources(root: Path, modules: dict, public_headers: dict) -> list[str]:
    errors: list[str] = []
    graph: dict[str, set[str]] = {m: set() for m in modules}
    warnings: list[str] = []

    for name in sorted(modules):
        info = modules[name]
        base = root / info["path"]
        if not base.exists():
            warnings.append(f"путь модуля {name} не найден: {info['path']} (пропущен)")
            continue
        deps = set(info.get("deps", []))
        private = [root / p for p in info.get("private", [])]
        system_allowed = bool(info.get("system", False))
        is_core = name.startswith("core_") or name == "fc_sitl"
        is_render = name == "render_retro"

        for f in sorted(base.rglob("*")):
            if f.suffix not in (".c", ".h", ".inc"):
                continue
            # файлы вложенных модулей (например src/render/ref) не принадлежат родителю
            if module_of_path(f, root, modules) != name:
                continue
            # дерево Betaflight/третьих-party (private) не проверяем нашими правилами
            if any(is_under(f, p) for p in private) or "betaflight" in f.parts:
                continue
            try:
                lines = f.read_text(encoding="utf-8", errors="replace").splitlines()
            except OSError as exc:
                errors.append(f"{f}: не читается: {exc}")
                continue
            for lineno, line in enumerate(lines, 1):
                hit = INC_RE.match(line)
                if not hit:
                    continue
                inc = hit.group(1).strip()
                where = f"{f.relative_to(root).as_posix()}:{lineno}"

                if inc.startswith("../") or inc.startswith("src/") or inc.startswith("/"):
                    errors.append(f"{where}: обходной include '{inc}' запрещён")
                    continue
                if inc.startswith("betaflight/") or inc.startswith("third_party/"):
                    ok_private = any(is_under((f.parent / inc).resolve(), p.resolve()) for p in private)
                    if not ok_private:
                        errors.append(f"{where}: private include '{inc}' вне разрешённых путей {name}")
                    continue

                owner = header_owner(inc, public_headers, modules)
                if owner is not None:
                    if owner.startswith("?"):
                        errors.append(f"{where}: неизвестный публичный заголовок '{inc}'")
                    elif owner not in ("mt_api", name):
                        graph[name].add(owner)
                        if owner not in deps:
                            errors.append(f"{where}: запрещённое ребро {name} -> {owner} ('{inc}')")
                    continue

                # Не mt_api заголовок: либо приватный заголовок своего модуля, либо системный.
                candidates = [f.parent / inc, base / inc, root / inc]
                if any(c.exists() and is_under(c, base) for c in candidates):
                    continue
                if inc.startswith(PLATFORM_PREFIXES) or inc in PLATFORM_HEADERS or inc.startswith("sys/"):
                    if name.startswith("platform") or name == "mt_platform":
                        pass  # платформенным модулям можно
                    elif is_render and (f.parent.name == "gl" or "gl" in f.parts):
                        if not (inc.startswith(RENDER_ALLOWED_PREFIXES) or inc in RENDER_ALLOWED_HEADERS):
                            errors.append(f"{where}: '{inc}' не разрешён в render_retro (только GL/GLES/KHR)")
                    elif is_render and inc in ("glad/gl.h",):
                        pass
                    else:
                        errors.append(f"{where}: системный/платформенный заголовок '{inc}' запрещён в {name}")
                    continue

                if is_core:
                    if inc in CORE_STD_ALLOWED:
                        continue
                    if inc in CORE_STD_FORBIDDEN:
                        errors.append(f"{where}: '{inc}' запрещён в {name} (используйте mt_alloc/mt_* / mt_log)")
                    elif inc.endswith(".h") and "/" not in inc:
                        errors.append(f"{where}: системный заголовок '{inc}' не входит в allowlist для {name}")
                    else:
                        errors.append(f"{where}: include '{inc}' не разрешён для {name}")
                elif name == "render_retro":
                    if inc in CORE_STD_FORBIDDEN and inc not in ("time.h",):
                        # stdio/stdlib в рендере допустимы только через mt_alloc/логи; запрещаем math.h-тригонометрию косвенно
                        if inc in ("math.h",):
                            errors.append(f"{where}: '{inc}' запрещён в render_retro (используйте det_math)")
                # audio_synth/ui_layer: разрешаем std-заголовки, но не платформенные (обработано выше)

    # циклы в фактическом графе include (могут отличаться от modules.json)
    WHITE, GRAY, BLACK = 0, 1, 2
    color = {m: WHITE for m in graph}
    stack: list[str] = []

    def dfs(u: str) -> None:
        color[u] = GRAY
        stack.append(u)
        for v in sorted(graph[u]):
            if v not in graph:
                continue
            if color[v] == GRAY:
                cyc = " -> ".join(stack[stack.index(v):] + [v])
                errors.append(f"cycle в include-графе: {cyc}")
            elif color[v] == WHITE:
                dfs(v)
        stack.pop()
        color[u] = BLACK

    for m in sorted(graph):
        if color[m] == WHITE:
            dfs(m)

    for w in warnings:
        print(f"WARN: {w}")
    return errors


def check_public_headers(root: Path, modules: dict, public_headers: dict) -> list[str]:
    errors: list[str] = []
    api = root / "include" / "mt_api"
    if not api.exists():
        return errors
    for f in sorted(api.glob("*.h")):
        # публичный заголовок принадлежит модулю; его собственные include ограничены
        own = public_headers.get(f.name, f.stem)
        for lineno, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            hit = INC_RE.match(line)
            if not hit:
                continue
            inc = hit.group(1).strip()
            if inc.startswith("mt_api/"):
                owner = header_owner(inc, public_headers, modules)
                if owner and owner.startswith("?"):
                    errors.append(f"{f.relative_to(root).as_posix()}:{lineno}: неизвестный '{inc}'")
                elif owner not in ("mt_api", None, own):
                    if own in modules and owner not in modules[own].get("deps", []):
                        errors.append(f"{f.relative_to(root).as_posix()}:{lineno}: публичный заголовок {own} включает {inc} без ребра deps")
                continue
            if inc not in ALLOWED_PUBLIC_STD:
                errors.append(f"{f.relative_to(root).as_posix()}:{lineno}: публичный заголовок не может включать '{inc}'")
    return errors


def main() -> int:
    for _stream in (sys.stdout, sys.stderr):
        try:
            _stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass
    ap = argparse.ArgumentParser(description="Include-graph & dependency gate (C8)")
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    ap.add_argument("--modules", type=Path, default=None)
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    root = args.root.resolve()
    modules_path = args.modules or (root / "modules.json")
    modules, public_headers = load_manifest(root, modules_path)

    errors: list[str] = []
    errors += check_graph(modules)
    errors += check_sources(root, modules, public_headers)
    errors += check_public_headers(root, modules, public_headers)

    # дубликаты сообщений убираем, порядок сохраняем
    seen: set[str] = set()
    errors = [e for e in errors if not (e in seen or seen.add(e))]

    report = {"tool": "check_deps", "version": 1, "modules": len(modules), "ok": not errors, "errors": errors}
    if args.json_out:
        args.json_out.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        print(f"check_deps: FAILED ({len(errors)} нарушений)", file=sys.stderr)
        return 1
    print(f"check_deps: OK ({len(modules)} модулей, граф ацикличен)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
