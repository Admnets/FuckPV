#!/usr/bin/env python3
"""test_betaflight_prepare_idempotent.py — T-106: проверка идемпотентности
prepare_betaflight.cmake на фиктивном mini-submodule (без сборки Betaflight).

Проверяются:
  * первая подготовка: bf-src создан, патчи применены, stamp записан;
  * повторный запуск: "up to date", содержимое и mtime bf-src не меняются;
  * изменение *.patch / betaflight_patchset.py / prepare_betaflight.cmake
    инвалидирует stamp и запускает полную подготовку;
  * -DBF_PREPARE_FORCE=ON заново готовит bf-src, SHA содержимого совпадает;
  * удаление ключевого файла/повреждение stamp → полная подготовка;
  * ошибка патча: ненулевой код возврата, stamp отсутствует;
  * смена git HEAD submodule (если git доступен) инвалидирует stamp;
  * без .git используется content-fallback ключ.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

STAMP_NAME = ".mt_bf_prepare_stamp"

TARGET_H = "#ifndef TARGET_H\n#define TARGET_H\n#endif\n"

FAKE_SUBMODULE_FILES = {
    "src/main/target/SITL/target.h": TARGET_H,
    "src/main/common/utils.h": "#ifndef UTILS_H\n#define UTILS_H\n#endif\n",
    "src/main/common/maths.c": "float fake_maths(void) { return 1.0f; }\n",
    "src/main/common/strtol.c": "int fake_strtol(void) { return 0; }\n",
    "src/main/common/strtol.h": "#ifndef STRTOL_H\n#define STRTOL_H\n#endif\n",
    "src/main/pg/pg.h": "#ifndef PG_H\n#define PG_H\n#endif\n",
    "src/main/build/atomic.h": "#ifndef ATOMIC_H\n#define ATOMIC_H\n#endif\n",
    "src/main/build/version.c": "const char *fake_version = \"4.5.1\";\n",
    "src/main/scheduler/scheduler.c": "void fake_scheduler(void) {}\n",
    "src/main/fc/core.c": "void fake_core(void) {}\n",
}

PATCH_V1 = """diff --git a/src/main/target/SITL/target.h b/src/main/target/SITL/target.h
--- a/src/main/target/SITL/target.h
+++ b/src/main/target/SITL/target.h
@@ -1,3 +1,4 @@
 #ifndef TARGET_H
 #define TARGET_H
+/* patched v1 */
 #endif
diff --git a/src/main/target/SITL/fc_host.c b/src/main/target/SITL/fc_host.c
--- /dev/null
+++ b/src/main/target/SITL/fc_host.c
@@ -0,0 +1,2 @@
+int mt_fake_fc_host = 1;
+/* v1 */
diff --git a/src/main/target/SITL/fc_vspi.c b/src/main/target/SITL/fc_vspi.c
--- /dev/null
+++ b/src/main/target/SITL/fc_vspi.c
@@ -0,0 +1,2 @@
+int mt_fake_fc_vspi = 1;
+/* v1 */
"""

BAD_PATCH = """diff --git a/src/main/target/SITL/target.h b/src/main/target/SITL/target.h
--- a/src/main/target/SITL/target.h
+++ b/src/main/target/SITL/target.h
@@ -1,3 +1,4 @@
 #ifndef TARGET_H
-#define WRONG_CONTEXT_LINE
+#define TARGET_H
 #endif
"""


class Checker:
    def __init__(self) -> None:
        self.count = 0

    def check(self, cond: bool, msg: str) -> None:
        self.count += 1
        if not cond:
            raise AssertionError(msg)


def snapshot(root: Path) -> list[tuple[str, str, int]]:
    items: list[tuple[str, str, int]] = []
    for p in sorted(root.rglob("*")):
        if p.is_file():
            rel = p.relative_to(root).as_posix()
            digest = hashlib.sha256(p.read_bytes()).hexdigest()
            items.append((rel, digest, p.stat().st_mtime_ns))
    return items


def content_only(snap: list[tuple[str, str, int]]) -> list[tuple[str, str]]:
    return [(rel, digest) for rel, digest, _ in snap]


def project_root(prepare: Path) -> Path:
    return prepare.resolve().parents[3]


def run_prepare(cmake: str, prepare: Path, sub: Path, src: Path, patches: Path,
                force: str = "OFF") -> tuple[int, str]:
    cmd = [
        cmake,
        f"-DBF_SUBMODULE_DIR={sub.as_posix()}",
        f"-DBF_SRC_DIR={src.as_posix()}",
        f"-DBF_PATCH_DIR={patches.as_posix()}",
        f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
        f"-DBF_PREPARE_FORCE={force}",
        "-P",
        prepare.as_posix(),
    ]
    p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8",
                       errors="replace", timeout=120)
    out = (p.stdout or "") + (p.stderr or "")
    return p.returncode, out


def main() -> int:
    ap = argparse.ArgumentParser(description="T-106 prepare_betaflight idempotency test")
    ap.add_argument("--prepare", type=Path, required=True)
    ap.add_argument("--patchset", type=Path, required=True)
    ap.add_argument("--cmake", required=True)
    ap.add_argument("--workdir", type=Path, required=True)
    args = ap.parse_args()

    ck = Checker()
    work = args.workdir.resolve()
    if work.exists():
        def _handle_ro(func, p, _exc):
            os.chmod(p, stat.S_IWRITE)
            func(p)
        shutil.rmtree(work, onexc=_handle_ro)
    work.mkdir(parents=True)

    repo = work / "repo"
    prepare = repo / "src/fc_sitl/bf_host/prepare_betaflight.cmake"
    patchset = repo / "scripts/betaflight_patchset.py"
    prepare.parent.mkdir(parents=True)
    patchset.parent.mkdir(parents=True)
    shutil.copyfile(args.prepare, prepare)
    shutil.copyfile(args.patchset, patchset)

    patches = repo / "patches"
    patches.mkdir(parents=True)
    patch_file = patches / "0001-test.patch"
    patch_file.write_text(PATCH_V1, encoding="utf-8", newline="\n")

    sub = work / "sub"
    for rel, content in FAKE_SUBMODULE_FILES.items():
        p = sub / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(content, encoding="utf-8", newline="\n")

    src = work / "build" / "bf-src"
    stamp = src / STAMP_NAME

    def prep(force: str = "OFF", patch_dir: Path | None = None) -> tuple[int, str]:
        return run_prepare(args.cmake, prepare, sub, src,
                           patch_dir if patch_dir is not None else patches, force)

    # 1. Первая подготовка.
    rc, out = prep()
    ck.check(rc == 0, f"first prepare failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "first prepare unexpectedly skipped")
    ck.check(src.is_dir() and stamp.is_file(), "bf-src/stamp not created")
    stamp1 = stamp.read_text(encoding="utf-8")
    ck.check("submodule=content-fallback:" in stamp1,
             "fallback submodule id missing in stamp")
    ck.check("patch=0001-test.patch:" in stamp1, "patch hash missing in stamp")
    ck.check("patchset_script=" in stamp1 and "prepare_script=" in stamp1,
             "script hashes missing in stamp")
    ck.check("/* patched v1 */" in (src / "src/main/target/SITL/target.h").read_text(encoding="utf-8"),
             "patch not applied to target.h")
    ck.check((src / "src/main/target/SITL/fc_host.c").is_file(), "fc_host.c not created")
    ck.check((src / "src/main/target/SITL/fc_vspi.c").is_file(), "fc_vspi.c not created")

    # 2. Повторный запуск: stamp совпадает, bf-src не переписывается.
    snap_before = snapshot(src)
    mtime_stamp = stamp.stat().st_mtime_ns
    rc, out = prep()
    ck.check(rc == 0, f"second prepare failed rc={rc}:\n{out}")
    ck.check("up to date" in out, f"second prepare did not report up to date:\n{out}")
    snap_after = snapshot(src)
    ck.check(snap_before == snap_after, "bf-src content/mtime changed on up-to-date run")
    ck.check(stamp.stat().st_mtime_ns == mtime_stamp, "stamp mtime changed on skip")
    ck.check(not Path(str(stamp) + ".tmp").exists(), "temp stamp left behind")

    # 3. Изменение патча инвалидирует stamp.
    patch_v2 = PATCH_V1.replace("v1", "v2")
    patch_file.write_text(patch_v2, encoding="utf-8", newline="\n")
    rc, out = prep()
    ck.check(rc == 0, f"prepare after patch change failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "patch change did not trigger prepare")
    stamp2 = stamp.read_text(encoding="utf-8")
    ck.check(stamp2 != stamp1 and "patch=0001-test.patch:" in stamp2,
             "stamp did not change after patch mutation")
    ck.check("/* patched v2 */" in (src / "src/main/target/SITL/target.h").read_text(encoding="utf-8"),
             "new patch content not applied")
    snap_v2 = snapshot(src)

    # 4. Force-флаг: полная подготовка при совпадающем stamp, SHA совпадает.
    rc, out = prep(force="ON")
    ck.check(rc == 0, f"force prepare failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "force prepare was skipped")
    ck.check(stamp.read_text(encoding="utf-8") == stamp2, "force prepare changed stamp key")
    ck.check(content_only(snapshot(src)) == content_only(snap_v2),
             "bf-src content differs after force prepare")

    # 5. Изменение betaflight_patchset.py инвалидирует stamp.
    patchset.write_text(patchset.read_text(encoding="utf-8") + "\n# T-106 test mutation\n",
                        encoding="utf-8", newline="\n")
    rc, out = prep()
    ck.check(rc == 0, f"prepare after patchset change failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "patchset change did not trigger prepare")
    stamp3 = stamp.read_text(encoding="utf-8")
    ck.check(stamp3 != stamp2, "stamp did not change after patchset mutation")
    lines2 = {ln for ln in stamp2.splitlines() if ln.startswith("patchset_script=")}
    lines3 = {ln for ln in stamp3.splitlines() if ln.startswith("patchset_script=")}
    ck.check(lines2 != lines3, "patchset_script hash did not change")

    # 6. Изменение prepare_betaflight.cmake инвалидирует stamp.
    prepare.write_text(prepare.read_text(encoding="utf-8") + "\n# T-106 test mutation\n",
                       encoding="utf-8", newline="\n")
    rc, out = prep()
    ck.check(rc == 0, f"prepare after prepare-script change failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "prepare-script change did not trigger prepare")
    stamp4 = stamp.read_text(encoding="utf-8")
    ck.check(stamp4 != stamp3, "stamp did not change after prepare script mutation")
    p3 = {ln for ln in stamp3.splitlines() if ln.startswith("prepare_script=")}
    p4 = {ln for ln in stamp4.splitlines() if ln.startswith("prepare_script=")}
    ck.check(p3 != p4, "prepare_script hash did not change")

    # 7. Повреждение stamp → полная подготовка.
    stamp.write_text("corrupted\n", encoding="utf-8", newline="\n")
    rc, out = prep()
    ck.check(rc == 0, f"prepare after stamp corruption failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "corrupted stamp did not trigger prepare")
    ck.check(stamp.read_text(encoding="utf-8") == stamp4, "stamp not rewritten correctly")

    # 8. Удаление ключевого файла bf-src → полная подготовка.
    key_file = src / "src/main/target/SITL/fc_host.c"
    key_file.unlink()
    rc, out = prep()
    ck.check(rc == 0, f"prepare after key file deletion failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "missing key file did not trigger prepare")
    ck.check(key_file.is_file(), "key file not restored")

    # 9. Ошибка патча: rc != 0 и stamp отсутствует.
    bad_dir = repo / "patches_bad"
    bad_dir.mkdir(parents=True)
    (bad_dir / "0001-bad.patch").write_text(BAD_PATCH, encoding="utf-8", newline="\n")
    rc, out = prep(patch_dir=bad_dir)
    ck.check(rc != 0, f"bad patch unexpectedly succeeded:\n{out}")
    ck.check(not stamp.exists(), "stamp left after failed patch apply")
    rc, out = prep()
    ck.check(rc == 0 and stamp.is_file(), f"recovery prepare failed rc={rc}:\n{out}")
    ck.check("up to date" not in out, "recovery after failed patch skipped prepare")

    # 10. Git HEAD submodule (если git доступен) инвалидирует stamp.
    git = shutil.which("git")
    if git is None:
        for cand in (Path(r"C:/Program Files/Git/cmd/git.exe"),
                     Path(r"C:/Program Files/Git/bin/git.exe")):
            if cand.is_file():
                git = str(cand)
                break
    if git:
        def git_run(*a: str) -> subprocess.CompletedProcess[str]:
            return subprocess.run([git, "-C", str(sub), *a], capture_output=True,
                                  text=True, encoding="utf-8", errors="replace")
        git_run("init", "-q")
        git_run("config", "user.email", "t106@example.invalid")
        git_run("config", "user.name", "T106 Test")
        git_run("add", "-A")
        r = git_run("commit", "-q", "-m", "init fake submodule")
        ck.check(r.returncode == 0, f"git commit failed: {r.stderr}")
        rc, out = prep()
        ck.check(rc == 0, f"prepare with git submodule failed rc={rc}:\n{out}")
        ck.check("up to date" not in out, "git submodule id did not invalidate fallback")
        stamp_git = stamp.read_text(encoding="utf-8")
        ck.check("submodule=git:" in stamp_git, "git HEAD missing in stamp")
        # Второй коммит submodule меняет HEAD → stamp инвалидируется.
        target = sub / "src/main/target/SITL/target.h"
        target.write_text(target.read_text(encoding="utf-8") + "/* sub v2 */\n",
                          encoding="utf-8", newline="\n")
        git_run("add", "-A")
        r = git_run("commit", "-q", "-m", "bump fake submodule")
        ck.check(r.returncode == 0, f"git commit 2 failed: {r.stderr}")
        rc, out = prep()
        ck.check(rc == 0, f"prepare after git commit failed rc={rc}:\n{out}")
        ck.check("up to date" not in out, "git HEAD change did not invalidate stamp")
        stamp_git2 = stamp.read_text(encoding="utf-8")
        g1 = {ln for ln in stamp_git.splitlines() if ln.startswith("submodule=")}
        g2 = {ln for ln in stamp_git2.splitlines() if ln.startswith("submodule=")}
        ck.check(g1 != g2, "submodule git SHA did not change in stamp")
        # Повторный запуск после git-подготовки пропускается.
        rc, out = prep()
        ck.check(rc == 0 and "up to date" in out,
                 f"up-to-date check failed with git submodule:\n{out}")
    else:
        print("NOTE: git not found — submodule git HEAD invalidation skipped")

    print(f"betaflight_prepare_idempotency_test: {ck.count} checks PASS")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except AssertionError as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        raise SystemExit(1)
