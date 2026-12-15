# repo_layout.md — монорепозиторий, правила зависимостей, сборка

**Agent 01**, 2026-12-14. Дерево, DAG, CMake-примеры и CI-проверки для продукта
`mt_fpv`. Все пути — от корня репозитория; `build/` и `out/` не коммитятся.

## 1. Полное дерево верхнего уровня

```
mt_fpv/
├── CMakeLists.txt                  # корень: project, presets, subdirs
├── CMakePresets.json               # windows-msvc, linux-gcc, linux-clang, linux-arm64, wasm
├── cmake/
│   ├── mt_module.cmake             # mt_add_module(): static lib + deps + warnings
│   ├── mt_deps.cmake               # configure-time hook для check_deps.py
│   ├── mt_warnings.cmake           # -Wall -Wextra -Werror, MSVC /W4 /WX
│   └── toolchains/
│       ├── emscripten.cmake
│       ├── linux-aarch64.cmake
│       └── windows-msvc.cmake
├── include/
│   └── mt_api/                     # ЕДИНСТВЕННАЯ публичная поверхность
│       ├── mt_types.h              # Agent 01, frozen
│       ├── mt_platform.h           # Agent 01
│       ├── mt_audio_device.h       # Agent 01/07
│       ├── mt_fs.h                 # Agent 01
│       ├── mt_log.h                # Agent 01
│       ├── mt_api.h                # Agent 01, version/hash
│       ├── core_math.h             # Agent 04 (det math)
│       ├── core_units.h            # Agent 04
│       ├── core_body.h             # Agent 04
│       ├── core_powertrain.h       # Agent 03
│       ├── core_physics.h          # Agent 04
│       ├── fc_sitl.h               # Agent 02
│       ├── platform_hid.h          # Agent 07
│       ├── render_retro.h          # Agent 05
│       ├── audio_synth.h           # Agent 07
│       └── ui_layer.h              # Agent 06
├── src/
│   ├── platform/                   # единственное место с SDL3/OS/GL
│   │   ├── sdl/
│   │   │   ├── mt_platform_sdl.c
│   │   │   ├── mt_window_sdl.c
│   │   │   ├── mt_gl_sdl.c
│   │   │   └── mt_audio_sdl.c
│   │   ├── hid/
│   │   │   ├── mt_hid_sdl.c
│   │   │   └── mt_hid_web.c
│   │   ├── fs/
│   │   │   ├── mt_fs_posix.c
│   │   │   ├── mt_fs_win32.c
│   │   │   └── mt_fs_web.c
│   │   └── mt_platform_stub.c
│   ├── core/
│   │   ├── math/                   # core_math
│   │   ├── units/                  # core_units
│   │   ├── body/                   # core_body
│   │   ├── powertrain/             # core_powertrain
│   │   └── physics/                # core_physics (facade)
│   ├── fc_sitl/
│   │   ├── mt_fc_sitl.c            # C ABI wrapper
│   │   ├── mt_fc_time.c            # deterministic time shim
│   │   ├── mt_fc_periph.c          # virtual IMU/VBAT/OSD/BB
│   │   └── betaflight/             # submodule 2026.12.2 + patches
│   ├── render/
│   │   ├── rr_init.c
│   │   ├── rr_frame.c
│   │   ├── rr_batch.c
│   │   ├── rr_material.c
│   │   ├── rr_shader.c
│   │   ├── rr_texture.c
│   │   ├── rr_mesh.c
│   │   ├── gl/                     # только здесь glad/GLES2
│   │   │   ├── rr_gl.c
│   │   │   ├── rr_gl_gl21.c
│   │   │   └── rr_gl_es2.c
│   │   └── post/
│   │       ├── rr_post_fpv.c
│   │       └── rr_post_crt.c
│   ├── audio/                      # audio_synth (чистый DSP)
│   │   ├── as_synth.c
│   │   ├── as_rotor.c
│   │   ├── as_wind.c
│   │   └── as_mix.c
│   ├── ui/                         # ui_layer
│   │   ├── ui_main.c
│   │   ├── ui_garage.c
│   │   ├── ui_osd.c
│   │   └── ui_font.c
│   ├── app/                        # mt_app executable
│   │   ├── main.c
│   │   ├── mt_app.c
│   │   ├── mt_replay.c
│   │   ├── mt_config.c
│   │   └── mt_cli.c
│   └── stubs/                      # MT_USE_STUBS=ON
│       ├── cp_stub.c
│       ├── fc_stub.c
│       ├── rr_stub.c
│       └── as_stub.c
├── shaders/
│   ├── src/
│   │   ├── common.glsl
│   │   ├── world_lm.glsl
│   │   ├── alpha_test.glsl
│   │   ├── sky.glsl
│   │   ├── particle.glsl
│   │   ├── ui.glsl
│   │   ├── osd.glsl
│   │   ├── post_fpv.glsl
│   │   └── post_crt.glsl
│   └── variants.json
├── schemas/
│   ├── level.schema.json
│   ├── drone.schema.json
│   ├── shader_manifest.schema.json
│   └── replay.schema.json
├── levels/
│   ├── _smoke/
│   │   ├── level.json
│   │   └── junkyard_smoke.mtlvl
│   └── junkyard_01/
│       ├── level.json
│       └── junkyard_01.mtlvl
├── presets/
│   ├── drone/
│   │   ├── five_inch_freestyle_6s.json
│   │   └── five_inch_race_4s.json
│   ├── radio/
│   │   └── elrs_default.json
│   └── graphics/
│       ├── high.json
│       ├── medium.json
│       └── low.json
├── assets/
│   ├── src/
│   │   ├── textures/*.png
│   │   ├── meshes/*.gltf
│   │   └── fonts/*.ttf
│   └── baked/
│       ├── desktop/*.mttex
│       ├── web/*.mttex
│       └── *.mtmesh
├── tools/
│   ├── mmake/                      # Python CLI (build/test/determinism/...)
│   │   └── mmake.py
│   ├── shader_gen/
│   │   └── shader_gen.py
│   ├── asset_bake/
│   │   ├── bake_textures.c
│   │   ├── bake_meshes.c
│   │   └── bake_pack.c
│   ├── level_validate/
│   │   └── level_validate.c
│   ├── determinism_check/
│   │   └── determinism_check.py
│   └── ci/
│       ├── check_deps.py
│       ├── check_symbols.py
│       ├── check_headers.py
│       └── check_size.py
├── tests/
│   ├── unit/                       # по модулям
│   ├── contract/                   # ABI/ownership/threads/headers
│   ├── determinism/                # replays + expected hashes
│   ├── golden/                     # скриншоты/шейдеры
│   ├── smoke/                      # _smoke мир
│   └── replays/
│       ├── smoke_10s.mtrep
│       └── junkyard_60s.mtrep
├── ci/
│   ├── github-actions.yml
│   ├── Dockerfile.linux
│   └── Dockerfile.emsdk
├── docs/
│   ├── AGENTS.md                   # правила для ИИ-агентов
│   ├── ADR/                        # architecture decision records
│   ├── perf/                       # бюджеты/замеры
│   └── status/                     # статусы агентов
├── third_party/
│   ├── SDL/                        # submodule release-3.4.22
│   ├── glad/                       # generated GL 2.1 loader
│   ├── betaflight/                 # submodule 2026.12.2 (GPL-3.0-or-later)
│   ├── yyjson/
│   ├── xxhash/
│   ├── cgltf/
│   ├── stb/
│   └── miniaudio/                  # optional fallback
├── LICENSES/                       # тексты лицензий third-party
├── LICENSE                         # GPL-3.0-or-later (combined product)
├── NOTICE
├── SOURCE_OFFER.md                 # GPL source offer
├── CODEOWNERS
├── .clang-format
├── .clang-tidy
├── .editorconfig
├── .gitignore
└── README.md
```

## 2. Модули и владение

| Модуль | Папка | Публичный заголовок | Владелец | Язык |
|---|---|---|---|---|
| `mt_platform` | `src/platform/` | `mt_platform.h` | Agent 01 | C17 + SDL3 |
| `platform_hid` | `src/platform/hid/` | `platform_hid.h` | Agent 07 | C17 + SDL3 |
| `platform_audio` | `src/platform/sdl/` | `mt_audio_device.h` | Agent 01/07 | C17 + SDL3 |
| `platform_fs` | `src/platform/fs/` | `mt_fs.h` | Agent 01 | C17 + OS |
| `core_math` | `src/core/math/` | `core_math.h` | Agent 04 | C17, 0 deps |
| `core_units` | `src/core/units/` | `core_units.h` | Agent 04 | C17 |
| `core_body` | `src/core/body/` | `core_body.h` | Agent 04 | C17 |
| `core_powertrain` | `src/core/powertrain/` | `core_powertrain.h` | Agent 03 | C17 |
| `core_physics` | `src/core/physics/` | `core_physics.h` | Agent 04 | C17 |
| `fc_sitl` | `src/fc_sitl/` | `fc_sitl.h` | Agent 02 | C17 + Betaflight (GPL) |
| `render_retro` | `src/render/` | `render_retro.h` | Agent 05 | C17 + GL |
| `audio_synth` | `src/audio/` | `audio_synth.h` | Agent 07 | C17 |
| `ui_layer` | `src/ui/` | `ui_layer.h` | Agent 06 | C17 |
| `mt_app` | `src/app/` | — (exe) | Agent 01/06 | C17 |

## 3. Правила зависимостей

### 3.1 Разрешённые рёбра

| Модуль | Может зависеть от | Запрещено |
|---|---|---|
| `core_math` | — (только `<stdint.h>/<stddef.h>/<float.h>`) | всё остальное |
| `core_units` | `core_math` | OS/GL/SDL |
| `core_body` | `core_math`, `core_units` | OS/GL/SDL |
| `core_powertrain` | `core_math`, `core_units` | OS/GL/SDL |
| `core_physics` | `core_body`, `core_powertrain`, `core_math`, `core_units` | `fc_sitl`, render, platform |
| `fc_sitl` | `core_math`, `core_units`, Betaflight (private) | `core_physics`, render, platform |
| `render_retro` | `core_math`, `core_units`, `mt_platform` (caps/context) | `core_physics`, `fc_sitl`, SDL |
| `audio_synth` | `core_math` | platform, SDL |
| `ui_layer` | `render_retro`, `core_math` | raw GL, SDL |
| `platform_*` | `mt_types`, SDL3/OS/GL | core/render/audio/ui |
| `mt_app` | всё | — |

### 3.2 Правила include

1. Публичные заголовки включают только `mt_api/*.h` и `<stdint.h>/<stddef.h>/<stdbool.h>`.
2. `src/<module>` может включать свои private-заголовки и `mt_api` **только разрешённых**
   модулей.
3. Запрещены `#include "../<other_module>/..."` и `#include "src/..."`.
4. `SDL3/*`, `GL/*`, `GLES2/*`, `<pthread.h>`, `<windows.h>`, `<unistd.h>`, `<time.h>` —
   только в `src/platform/` и `src/render/gl/`.
5. `betaflight/*` — только в `src/fc_sitl/betaflight/` (private include).
6. `malloc/calloc/realloc/free` — только в `src/platform/` и `tools/`; core — `mt_alloc`.
7. `printf/fprintf/stdio` — только в `tools/` и `mt_app` (логи через `mt_log`).

### 3.3 `modules.json` (источник истины для CI)

```json
{
  "modules": {
    "core_math":      { "path": "src/core/math",      "deps": [] },
    "core_units":     { "path": "src/core/units",     "deps": ["core_math"] },
    "core_body":      { "path": "src/core/body",      "deps": ["core_math", "core_units"] },
    "core_powertrain":{ "path": "src/core/powertrain","deps": ["core_math", "core_units"] },
    "core_physics":   { "path": "src/core/physics",   "deps": ["core_body", "core_powertrain", "core_math", "core_units"] },
    "fc_sitl":        { "path": "src/fc_sitl",        "deps": ["core_math", "core_units"], "private": ["betaflight"] },
    "render_retro":   { "path": "src/render",         "deps": ["core_math", "core_units", "mt_platform"] },
    "audio_synth":    { "path": "src/audio",          "deps": ["core_math"] },
    "ui_layer":       { "path": "src/ui",             "deps": ["render_retro", "core_math"] },
    "mt_platform":    { "path": "src/platform",       "deps": [], "system": true },
    "platform_hid":   { "path": "src/platform/hid",   "deps": ["mt_platform"] },
    "platform_fs":    { "path": "src/platform/fs",    "deps": ["mt_platform"] }
  }
}
```

## 4. `tools/ci/check_deps.py` — пример полного скрипта

```python
#!/usr/bin/env python3
"""Check module include graph: cycles, forbidden edges, leaked OS/GL includes."""
from __future__ import annotations
import json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
INC_RE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

SYSTEM_ALLOWED = {
    "mt_platform", "platform_hid", "platform_fs", "render_retro",
}
SYSTEM_HEADERS = (
    "SDL3/", "GL/", "GLES2/", "GLES3/", "EGL/", "pthread.h",
    "windows.h", "unistd.h", "time.h", "sys/", "dlfcn.h",
)
CORE_ALLOWED_STD = {
    "stdint.h", "stddef.h", "stdbool.h", "float.h", "limits.h",
    "string.h",  # memcpy/memset only, checked by check_headers.py
}

def module_of_path(p: Path, mods: dict[str, dict]) -> str | None:
    # longest path first: src/platform/hid must win over src/platform
    for name, m in sorted(mods.items(), key=lambda kv: len(kv[1]["path"]), reverse=True):
        if p == (ROOT / m["path"]) or (ROOT / m["path"]) in p.parents:
            return name
    return None

def header_module(include: str, mods: dict[str, dict]) -> str | None:
    if not include.startswith("mt_api/"):
        return None
    stem = Path(include).stem
    if stem in ("mt_types", "mt_api"):
        return "mt_api"
    # mt_platform.h / mt_audio_device.h / mt_fs.h -> mt_platform
    if stem in ("mt_platform", "mt_audio_device", "mt_fs", "mt_log"):
        return "mt_platform"
    return stem if stem in mods else None

def main() -> int:
    cfg = json.loads((ROOT / "modules.json").read_text(encoding="utf-8"))
    mods = cfg["modules"]
    graph: dict[str, set[str]] = {m: set() for m in mods}
    errors: list[str] = []

    for name, m in mods.items():
        base = ROOT / m["path"]
        for f in sorted(base.rglob("*")):
            if f.suffix not in (".c", ".h"):
                continue
            for lineno, line in enumerate(f.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
                hit = INC_RE.match(line)
                if not hit:
                    continue
                inc = hit.group(1)
                where = f"{f.relative_to(ROOT)}:{lineno}"
                dep = header_module(inc, mods)
                if dep and dep != "mt_api" and dep != name:
                    graph[name].add(dep)
                    if dep not in m.get("deps", []):
                        errors.append(f"{where}: forbidden edge {name} -> {dep}")
                if inc.startswith(SYSTEM_HEADERS) and name not in SYSTEM_ALLOWED:
                    errors.append(f"{where}: system header '{inc}' not allowed in {name}")
                if name.startswith("core_") and inc in ("stdlib.h", "stdio.h", "time.h", "math.h"):
                    errors.append(f"{where}: '{inc}' forbidden in {name}")

    # cycles
    WHITE, GRAY, BLACK = 0, 1, 2
    color = {m: WHITE for m in graph}
    stack: list[str] = []
    def dfs(u: str) -> None:
        color[u] = GRAY
        stack.append(u)
        for v in sorted(graph[u]):
            if color[v] == GRAY:
                cycle = " -> ".join(stack[stack.index(v):] + [v])
                errors.append(f"cycle: {cycle}")
            elif color[v] == WHITE:
                dfs(v)
        stack.pop()
        color[u] = BLACK
    for m in sorted(graph):
        if color[m] == WHITE:
            dfs(m)

    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print("include graph: OK")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
```

`check_symbols.py` (идея): для каждой `lib<module>.a` вызвать `nm -u` (Linux) /
`dumpbin /symbols` (Windows) / `wasm-nm` (WASM), собрать undefined-символы, сравнить с
разрешёнными префиксами deps (`cp_`, `pt_`, `mt_`, `fc_`, `rr_`, `as_`, `ui_`) и libc.
Любой символ из чужого модуля — fail. Это ловит «протащенные» include, которые не видны
по заголовкам (например, `extern`-объявление вручную).

## 5. Корневой `CMakeLists.txt`

```cmake
cmake_minimum_required(VERSION 3.28)
project(mt_fpv C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(MT_USE_STUBS "Build stub implementations instead of real modules" OFF)
option(MT_BUILD_TESTS "Build tests" ON)
option(MT_WERROR "Treat warnings as errors" ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(mt_warnings)
include(mt_module)

add_subdirectory(third_party)
add_subdirectory(src)

if(MT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

add_custom_target(mt_contract_check
  COMMAND ${CMAKE_COMMAND} -E env PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}
          python3 ${CMAKE_CURRENT_SOURCE_DIR}/tools/ci/check_deps.py
  COMMENT "Checking mt_api include graph")
```

### 5.1 `third_party/CMakeLists.txt` (пример)

```cmake
include(FetchContent)

set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_DIALOG OFF CACHE BOOL "" FORCE)
set(SDL_TRAY OFF CACHE BOOL "" FORCE)

FetchContent_Declare(SDL3
  URL      https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
  URL_HASH SHA256=<подставить_из_SHA256SUMS>
  DOWNLOAD_EXTRACT_TIMESTAMP FALSE)
FetchContent_MakeAvailable(SDL3)

add_library(mt_sdl3 INTERFACE)
target_link_libraries(mt_sdl3 INTERFACE SDL3::SDL3-static)
```

Для offline-сборки: `-DFETCHCONTENT_SOURCE_DIR_SDL3=third_party/SDL` (submodule) и
`-DFETCHCONTENT_FULLY_DISCONNECTED=ON`.

## 6. `cmake/mt_module.cmake`

```cmake
include(CMakeParseArguments)

function(mt_add_module name)
  cmake_parse_arguments(ARG "" "" "DEPS;SOURCES" ${ARGN})
  add_library(${name} STATIC ${ARG_SOURCES})
  target_include_directories(${name}
    PUBLIC  ${PROJECT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE ${ARG_DEPS})
  target_compile_options(${name} PRIVATE ${MT_WARNINGS})
  set_target_properties(${name} PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON)
  # dependency correctness is enforced by tools/ci/check_deps.py (CI + local gate)
endfunction()
```

## 7. `src/CMakeLists.txt` (фрагмент)

```cmake
mt_add_module(mt_platform SOURCES
  platform/sdl/mt_platform_sdl.c
  platform/sdl/mt_window_sdl.c
  platform/sdl/mt_gl_sdl.c
  platform/sdl/mt_audio_sdl.c
  platform/mt_platform_stub.c)
target_link_libraries(mt_platform PRIVATE SDL3::SDL3-static)

mt_add_module(platform_hid DEPS mt_platform SOURCES
  platform/hid/mt_hid_sdl.c
  platform/hid/mt_hid_web.c)

mt_add_module(platform_fs DEPS mt_platform SOURCES
  platform/fs/mt_fs_posix.c
  platform/fs/mt_fs_win32.c
  platform/fs/mt_fs_web.c)

mt_add_module(core_math SOURCES
  core/math/det_math.c
  core/math/vec.c
  core/math/quat.c
  core/math/rng.c)

mt_add_module(core_units DEPS core_math SOURCES
  core/units/units.c
  core/units/frames.c)

mt_add_module(core_body DEPS core_math core_units SOURCES
  core/body/body.c
  core/body/aero.c
  core/body/collide.c)

mt_add_module(core_powertrain DEPS core_math core_units SOURCES
  core/powertrain/battery.c
  core/powertrain/motor.c
  core/powertrain/esc_bluejay.c)

mt_add_module(core_physics DEPS core_body core_powertrain core_math core_units SOURCES
  core/physics/physics.c
  core/physics/snapshot.c
  core/physics/hash.c)

mt_add_module(fc_sitl DEPS core_math core_units SOURCES
  fc_sitl/mt_fc_sitl.c
  fc_sitl/mt_fc_time.c
  fc_sitl/mt_fc_periph.c)
target_include_directories(fc_sitl PRIVATE fc_sitl/betaflight)

mt_add_module(render_retro DEPS core_math core_units mt_platform SOURCES
  render/rr_init.c render/rr_frame.c render/rr_batch.c
  render/rr_material.c render/rr_shader.c render/rr_texture.c
  render/rr_mesh.c render/gl/rr_gl.c render/gl/rr_gl_gl21.c
  render/gl/rr_gl_es2.c render/post/rr_post_fpv.c render/post/rr_post_crt.c)

mt_add_module(audio_synth DEPS core_math SOURCES
  audio/as_synth.c audio/as_rotor.c audio/as_wind.c audio/as_mix.c)

mt_add_module(ui_layer DEPS render_retro core_math SOURCES
  ui/ui_main.c ui/ui_garage.c ui/ui_osd.c ui/ui_font.c)

add_executable(mt_app
  app/main.c app/mt_app.c app/mt_replay.c app/mt_config.c app/mt_cli.c)
target_link_libraries(mt_app PRIVATE
  core_physics fc_sitl render_retro audio_synth ui_layer
  platform_hid platform_fs mt_platform)
```

## 8. `CMakePresets.json`

```json
{
  "version": 6,
  "cmakeMinimumRequired": { "major": 3, "minor": 28, "patch": 0 },
  "configurePresets": [
    {
      "name": "windows-msvc",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/windows-msvc",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_C_COMPILER": "cl",
        "MT_WERROR": "ON"
      }
    },
    {
      "name": "linux-gcc",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/linux-gcc",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Release",
        "CMAKE_C_COMPILER": "gcc",
        "MT_WERROR": "ON"
      }
    },
    {
      "name": "linux-arm64",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/linux-arm64",
      "toolchainFile": "${sourceDir}/cmake/toolchains/linux-aarch64.cmake",
      "cacheVariables": { "CMAKE_BUILD_TYPE": "Release" }
    },
    {
      "name": "wasm",
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/wasm",
      "toolchainFile": "${sourceDir}/cmake/toolchains/emscripten.cmake",
      "cacheVariables": {
        "CMAKE_BUILD_TYPE": "Release",
        "MT_WERROR": "ON"
      }
    }
  ],
  "buildPresets": [
    { "name": "windows-msvc", "configurePreset": "windows-msvc" },
    { "name": "linux-gcc", "configurePreset": "linux-gcc" },
    { "name": "linux-arm64", "configurePreset": "linux-arm64" },
    { "name": "wasm", "configurePreset": "wasm" }
  ],
  "testPresets": [
    { "name": "linux-gcc", "configurePreset": "linux-gcc", "output": { "outputOnFailure": true } },
    { "name": "wasm", "configurePreset": "wasm", "output": { "outputOnFailure": true } }
  ]
}
```

## 9. `cmake/toolchains/emscripten.cmake`

```cmake
set(CMAKE_SYSTEM_NAME Emscripten)
set(CMAKE_SYSTEM_PROCESSOR wasm32)
set(CMAKE_C_COMPILER emcc)
set(CMAKE_CXX_COMPILER em++)
set(CMAKE_AR emar)
set(CMAKE_RANLIB emranlib)
set(CMAKE_EXECUTABLE_SUFFIX ".html")

set(MT_WASM_FLAGS
  "-sMIN_WEBGL_VERSION=1 \
   -sMAX_WEBGL_VERSION=2 \
   -sFULL_ES2=1 \
   -sALLOW_MEMORY_GROWTH=1 \
   -sMAXIMUM_MEMORY=268435456 \
   -sSTACK_SIZE=1048576 \
   -sMALLOC=emmalloc \
   -sENVIRONMENT=web \
   -sASSERTIONS=0 \
   -sGL_ENABLE_GET_PROC_ADDRESS=0")

set(CMAKE_C_FLAGS_INIT   "-O2 -ffp-contract=off -fno-fast-math ${MT_WASM_FLAGS}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "${MT_WASM_FLAGS} -sEXPORTED_FUNCTIONS=['_main']")
```

## 10. `cmake/toolchains/linux-aarch64.cmake`

```cmake
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
set(CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
```

Вариант без sysroot: `CMAKE_C_COMPILER=zig`, `CMAKE_C_COMPILER_TARGET=aarch64-linux-gnu`,
`zig cc` как компилятор; SDL3 собирается из исходников.

## 11. `CODEOWNERS`

```
# Каждый агент владеет своей папкой и своим публичным заголовком.
/include/mt_api/mt_types.h              @agent-01
/include/mt_api/mt_platform.h           @agent-01
/include/mt_api/mt_audio_device.h       @agent-01 @agent-07
/include/mt_api/mt_fs.h                 @agent-01
/include/mt_api/fc_sitl.h               @agent-02
/include/mt_api/core_powertrain.h       @agent-03
/include/mt_api/core_math.h             @agent-04
/include/mt_api/core_units.h            @agent-04
/include/mt_api/core_body.h             @agent-04
/include/mt_api/core_physics.h          @agent-04
/include/mt_api/render_retro.h          @agent-05
/include/mt_api/ui_layer.h              @agent-06
/include/mt_api/platform_hid.h          @agent-07
/include/mt_api/audio_synth.h           @agent-07
/src/platform/                          @agent-01
/src/platform/hid/                      @agent-07
/src/platform/fs/                       @agent-01
/src/core/math/                         @agent-04
/src/core/units/                        @agent-04
/src/core/body/                         @agent-04
/src/core/powertrain/                   @agent-03
/src/core/physics/                      @agent-04
/src/fc_sitl/                           @agent-02
/src/render/                            @agent-05
/src/ui/                                @agent-06
/src/audio/                             @agent-07
/src/app/                               @agent-01
/levels/                                @agent-05
/shaders/                               @agent-05
/assets/                                @agent-05
/presets/                               @agent-06
/schemas/                               @agent-09
/docs/                                  @agent-09
/cmake/                                 @agent-01
/third_party/                           @agent-01 @agent-08
/LICENSES/                              @agent-08
/tools/                                 @agent-01 @agent-09
/ci/                                    @agent-08
/tests/contract/                        @agent-01 @agent-08
```

## 12. CI (GitHub Actions, фрагмент)

```yaml
name: ci
on: [push, pull_request]
jobs:
  build:
    strategy:
      matrix:
        include:
          - { os: windows-2022, preset: windows-msvc }
          - { os: ubuntu-24.04, preset: linux-gcc }
          - { os: ubuntu-24.04-arm, preset: linux-arm64 }
    runs-on: ${{ matrix.os }}
    steps:
      - uses: actions/checkout@v4
        with: { submodules: recursive }
      - run: cmake --preset ${{ matrix.preset }}
      - run: cmake --build --preset ${{ matrix.preset }} -j 8
      - run: ctest --preset ${{ matrix.preset }}
      - run: python tools/ci/check_deps.py
      - run: python tools/ci/check_symbols.py --build build/${{ matrix.preset }}
      - run: python tools/ci/check_size.py --build build/${{ matrix.preset }} --max-mb 100

  wasm:
    runs-on: ubuntu-24.04
    steps:
      - uses: actions/checkout@v4
        with: { submodules: recursive }
      - uses: mymindstorm/setup-emsdk@v14
        with: { version: '7.0.5' }
      - run: cmake --preset wasm
      - run: cmake --build --preset wasm -j 8
      - run: node tests/smoke/run_wasm.mjs
      - run: python tools/ci/check_size.py --build build/wasm --max-mb 100

  determinism:
    needs: [build]
    runs-on: ubuntu-24.04
    steps:
      - uses: actions/checkout@v4
      - run: python tools/determinism_check/determinism_check.py \
               --replay tests/replays/smoke_10s.mtrep \
               --platforms win,linux,wasm --tolerance 0
```

## 13. Команды

```bash
# desktop
cmake --preset linux-gcc
cmake --build --preset linux-gcc -j 8
ctest --preset linux-gcc

# wasm
emcmake cmake --preset wasm
cmake --build --preset wasm -j 8
python3 tools/mmake/mmake.py size-report --build build/wasm

# контракты и граф
python3 tools/ci/check_deps.py
python3 tools/ci/check_symbols.py --build build/linux-gcc
python3 tools/ci/check_size.py --build build/linux-gcc --max-mb 100
```

## 14. Правила, которые нельзя нарушать

1. Новый третий-party — только через PR с записью в `LICENSES/` и approval Agent 01/08.
2. Заголовки `include/mt_api/*` не редактируются без `contract-change` и двух approval.
3. `src/<module>` не импортирует private-заголовки другого модуля.
4. `betaflight/*` не протекает в публичные заголовки; `fc_sitl.h` — только C ABI.
5. `build/gen`, `third_party`, `assets/baked` не редактируются вручную.
6. Любой новый файл — с license header и `// thread:/owns:/deterministic:` где применимо.

