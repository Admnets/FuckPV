# AGENTS.md — точка входа для агентов проекта MultiTool FPV

1. Прочитай `docs/PRODUCT_DECISIONS.md` (продуктовая рамка MVP, обязательна).
2. Прочитай `docs/ORCHESTRATOR.md` (роль, источники истины, инварианты, план, DoD, шаблон задачи).
3. Технические детали — `research/CONSTRAINTS.md`, `research/00_MASTER_ARCHITECTURE.md`, отчёты
   `research/<NN>_*/report.md`, `include/mt_api/`.
4. `research/` — архив исследования, **не редактируется**.
5. Публичные заголовки — только `include/mt_api/`; изменения только через ADR (`docs/adr/`).
6. Текущее состояние и задачи — `docs/STATUS.md`.
7. Не добавляй зависимости, бинарники и новые продукты вне CLI-пайплайна без ADR.
