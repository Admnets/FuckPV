#!/usr/bin/env python3
"""log_action.py — добавить запись L-NNN в docs/ORCHESTRATOR_LOG.md (append-only).

Пример:
  python scripts/log_action.py --actor "orchestrator (medium/medium)" \
      --title "Реализован core_powertrain battery" \
      --task "..." --files "src/core/powertrain/battery.c" \
      --checks "ctest → PASS; check_symbols → PASS" \
      --decisions "нет" --next "мотор/ESC/проп" --refs "commit abc1234"
"""
import argparse
import datetime as dt
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOG = ROOT / "docs" / "ORCHESTRATOR_LOG.md"


def next_id(text: str) -> str:
    nums = [int(m) for m in re.findall(r"^## L-(\d+)", text, flags=re.M)]
    return f"L-{max(nums, default=0) + 1:03d}"


def one_line(s: str) -> str:
    return " ".join(s.split())


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--title", required=True)
    ap.add_argument("--actor", default="orchestrator")
    ap.add_argument("--task", required=True)
    ap.add_argument("--files", default="—")
    ap.add_argument("--checks", default="—")
    ap.add_argument("--decisions", default="нет")
    ap.add_argument("--next", required=True)
    ap.add_argument("--refs", default="—")
    ap.add_argument("--date", default=dt.date.today().isoformat())
    a = ap.parse_args()

    if not LOG.exists():
        print(f"ERROR: {LOG} not found")
        return 2
    text = LOG.read_text(encoding="utf-8")
    entry = (
        f"\n## {next_id(text)} — {a.date} — {one_line(a.title)}\n"
        f"- actor: {one_line(a.actor)}\n"
        f"- task: {one_line(a.task)}\n"
        f"- files: {one_line(a.files)}\n"
        f"- checks: {one_line(a.checks)}\n"
        f"- decisions: {one_line(a.decisions)}\n"
        f"- next: {one_line(a.next)}\n"
        f"- refs: {one_line(a.refs)}\n"
    )
    LOG.write_text(text.rstrip() + "\n" + entry, encoding="utf-8")
    print("appended", entry.strip().splitlines()[0])
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
