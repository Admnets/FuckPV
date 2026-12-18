#!/usr/bin/env python3
"""build_mockups.py — детерминированный генератор HTML-макетов 06_ui_design_night_crt.

Пишет в variants/fosfor/index.html и components.html из общих описателей экранов.
Весь видимый текст — только через [data-ru]/[data-en]/[data-text] (рендерер atlas-text.js).
Без внешних ссылок и без CSS-шрифтов. Запуск: python tools/build_mockups.py
"""
import html
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

VARIANTS = [
    {
        "id": "fosfor",
        "title_ru": "ФОСФОР (night-crt-osd)",
        "title_en": "PHOSPHOR (night-crt-osd)",
        "name_ru": "ФОСФОР",
        "name_en": "PHOSPHOR",
    },
]

SCREENS = [
    ("MAIN", "MAIN", "MAIN"),
    ("LEVELS", "LEVELS", "LEVELS"),
    ("FLIGHT", "FLIGHT", "FLIGHT"),
    ("PAUSE", "PAUSE", "PAUSE"),
    ("MODALS", "MODALS", "MODALS"),
    ("SETTINGS_UI", "SETTINGS_UI", "UI"),
    ("SETTINGS_GFX", "SETTINGS_GFX", "GFX"),
    ("SETTINGS_INPUT", "SETTINGS_INPUT", "INPUT"),
    ("CALIBRATION", "CALIBRATION", "CALIB"),
    ("BINDINGS", "BINDINGS", "BIND"),
    ("SCROLLBARS", "SCROLLBARS", "SCROLL"),
    ("TIPS", "TIPS", "TIPS"),
    ("SETTINGS_DRONE", "SETTINGS_DRONE", "DRONE"),
    ("SETTINGS_A11Y", "SETTINGS_A11Y", "A11Y"),
    ("SETTINGS_SYS", "SETTINGS_SYS", "SYS"),
    ("PID_RATES", "PID_RATES", "PID"),
    ("GARAGE", "GARAGE", "GARAGE"),
    ("BOOT", "BOOT", "BOOT"),
]


def esc(s):
    return html.escape(str(s), quote=True)


def sp(ru, en=None, cls="", wrap=0, align=None, lh=None, bold=False, ellipsis=0, el_id=None):
    en = ru if en is None else en
    if bold:
        cls = (cls + " b").strip()
    attrs = []
    if cls:
        attrs.append(f'class="{esc(cls)}"')
    if el_id:
        attrs.append(f'id="{esc(el_id)}"')
    attrs.append(f'data-ru="{esc(ru)}"')
    attrs.append(f'data-en="{esc(en)}"')
    if wrap:
        attrs.append(f'data-wrap="{int(wrap)}"')
    if align:
        attrs.append(f'data-align="{esc(align)}"')
    if lh:
        attrs.append(f'data-lh="{int(lh)}"')
    if ellipsis:
        attrs.append(f'data-ellipsis="{int(ellipsis)}"')
    return "<span " + " ".join(attrs) + "></span>"


def fx(text, cls="", wrap=0, align=None, lh=None, bold=False, ellipsis=0, el_id=None):
    if bold:
        cls = (cls + " b").strip()
    attrs = []
    if cls:
        attrs.append(f'class="{esc(cls)}"')
    if el_id:
        attrs.append(f'id="{esc(el_id)}"')
    attrs.append(f'data-text="{esc(text)}"')
    if wrap:
        attrs.append(f'data-wrap="{int(wrap)}"')
    if align:
        attrs.append(f'data-align="{esc(align)}"')
    if lh:
        attrs.append(f'data-lh="{int(lh)}"')
    if ellipsis:
        attrs.append(f'data-ellipsis="{int(ellipsis)}"')
    return "<span " + " ".join(attrs) + "></span>"


def tip(ru, en, el_id=None, small=False):
    """Tip «?»: высота обводки = высоте строки текста (body 22 / small 18); 1 px dotted currentColor.
    Цвет наследуется от окружающего текста; в small-контексте добавляется класс sm (18x18, 12 px глиф)."""
    cls = "tip sm" if small else "tip"
    id_attr = f' id="{esc(el_id)}"' if el_id else ""
    return (f'<span class="{cls}"{id_attr} data-text="?" data-tip-ru="{esc(ru)}" data-tip-en="{esc(en)}" '
            f'tabindex="0" role="button" aria-label="?"></span>')


def key(label, cls=""):
    c = ("key sm " + cls).strip()
    return f'<span class="{esc(c)}" data-text="{esc(label)}"></span>'


def hintbar(items, extra=""):
    parts = []
    for it in items:
        k = it[0]
        ru = it[1]
        en = it[2] if len(it) > 2 else it[1]
        if k is None:
            parts.append(sp(ru, en, "sm"))
        else:
            parts.append(f'<span class="hk">{key(k)}{sp(ru, en, "sm")}</span>')
    return f'<div class="hintbar">{extra}{"".join(parts)}</div>'


def corners():
    return ('<div class="corner tl"></div><div class="corner tr"></div>'
            '<div class="corner bl"></div><div class="corner br"></div>')


def scene_svg():
    return """<svg class="scene" viewBox="0 0 1280 720" aria-hidden="true">
 <rect class="s1" x="0" y="0" width="1280" height="300"/>
 <rect class="s2" x="0" y="300" width="1280" height="220"/>
 <rect class="s3" x="0" y="520" width="1280" height="200"/>
 <polygon class="s4" points="0,520 1280,520 1280,540 0,560"/>
 <rect class="s5" x="120" y="250" width="150" height="280"/>
 <rect class="s6" x="140" y="270" width="24" height="20"/>
 <rect class="s6" x="180" y="270" width="24" height="20"/>
 <rect class="s7" x="960" y="200" width="200" height="330"/>
 <rect class="s6" x="990" y="230" width="30" height="22"/>
 <rect class="s6" x="1050" y="230" width="30" height="22"/>
 <polygon class="gate1" points="560,430 760,380 810,470 610,530"/>
 <polygon class="gate2" points="600,455 730,420 760,478 630,515"/>
 <line class="dash" x1="640" y1="720" x2="640" y2="560"/>
</svg>"""


# ---------------------------------------------------------------- MAIN
def screen_main():
    return f"""
<section class="screen" id="scr-MAIN">
 <div class="scanline-top"></div>
 {corners()}
 <div class="hdr">
   {sp("FUCKPV // FPV ТРЕНАЖЁР", "FUCKPV // FPV SIM", "h1 b")}
   {sp("СВОБОДНЫЙ ПОЛЁТ · v0.1 MVP", "FREE FLIGHT · v0.1 MVP", "sub sm")}
   <span class="right sm">{sp("ЯЗЫК", "LANG")} {fx("RU", "ok")}{fx("/EN")}{fx(" · FPS 60")}</span>
 </div>

 <div class="panel main-menu-panel">
   <span class="pt sm">{sp("ГЛАВНОЕ МЕНЮ", "MAIN MENU")}{fx(" / MAIN", "dim")}</span>
   <div class="menu">
     <div class="mrow focus"><span class="cur b" data-text="›"></span><span class="mkey sm" data-text="01"></span>{sp("ПОЛЁТ", "FLY", "b")}<span class="mhint sm">{sp("ПРЕСЕТ И УРОВЕНЬ", "PRESET &amp; LEVEL")}</span></div>
     <div class="mrow"><span class="cur" data-text=" "></span><span class="mkey sm" data-text="02"></span>{sp("НАСТРОЙКИ", "SETTINGS")}<span class="mhint sm">{sp("ИНТЕРФЕЙС · ГРАФИКА · ВВОД", "INTERFACE · GRAPHICS · INPUT")}</span></div>
     <div class="mrow"><span class="cur" data-text=" "></span><span class="mkey sm" data-text="03"></span>{sp("ВЫХОД", "QUIT")}<span class="mhint sm">{sp("ЗАКРЫТЬ ТРЕНАЖЁР", "CLOSE SIMULATOR")}</span></div>
   </div>
   <div class="abs sm dim" style="left:24px;right:24px;bottom:58px">{sp("Гараж, гонка, рекорды, звук — post-MVP.", "Garage, race, records, audio — post-MVP.", wrap=500)}</div>
   <div class="abs sm dim" style="left:24px;right:24px;bottom:18px">{sp("Enter — открыть · Esc — выход из приложения · L — язык", "Enter — open · Esc — quit app · L — language", wrap=500)}</div>
 </div>

 <div class="panel main-info-panel">
   <span class="pt sm">{sp("ТЕКУЩИЙ ПРЕСЕТ", "ACTIVE PRESET")}{fx(" / PRESET", "dim")}</span>
   <div class="main-info-body">
     {fx('5" FREESTYLE', "bigline b")}
     <div style="margin-top:4px">{fx("2306 1750KV · 6S 1300 LiPo · 51466", "sm dim")}</div>
     <div class="main-info-sep"></div>
   </div>
   <div class="main-kvs">
     <div class="kv"><span class="k sm" data-text="AUW"></span><span class="v sm">{sp("600 г", "600 g")}</span></div>
     <div class="kv"><span class="k sm" data-text="T/W"></span><span class="v sm" data-text="9.3"></span></div>
     <div class="kv"><span class="k sm">{sp("ВРЕМЯ (МИКС)", "TIME (MIXED)")}</span><span class="v sm">{sp("~3.0 мин", "~3.0 min")}</span></div>
     <div class="kv"><span class="k sm">{sp("КЛАСС", "CLASS")}</span><span class="v sm" data-text='5" FREESTYLE'></span></div>
     <div class="kv"><span class="k sm">{sp("УРОВЕНЬ", "LEVEL")}</span><span class="v sm" data-text="RACE_RING"></span></div>
     <div class="kv"><span class="k sm">{sp("ВВОД", "INPUT")}</span><span class="v sm">{sp("КЛАВИАТУРА", "KEYBOARD")}</span></div>
     <div class="kv" style="border-bottom:none"><span class="k sm">{sp("OSD", "OSD")}</span><span class="v sm ok">{sp("ЧИТАЕМЫЙ", "READABLE")}</span></div>
   </div>
   <div class="abs sm dim" style="left:24px;right:24px;bottom:18px;border-top:1px solid var(--line);padding-top:8px">{sp('Пресеты 3" / 5" / 7" выбираются на экране УРОВНИ. Профиль камеры и OSD — в НАСТРОЙКАХ.', 'Presets 3" / 5" / 7" are selected on LEVELS. Camera profile and OSD are in SETTINGS.', wrap=500)}</div>
 </div>
 {hintbar([("↑↓", "выбор", "select"), ("Enter", "открыть", "open"), ("L", "RU/EN", "RU/EN"), ("F3", "статистика", "stats")])}
</section>"""


# ---------------------------------------------------------------- LEVELS
def screen_levels():
    def pcard(cls, title, sub, meta_ru, meta_en, tag_ru=None, sel=False):
        tag = f'<span class="tag sm">{sp(tag_ru, "SELECTED")}</span>' if tag_ru else ""
        bar = '<span class="selbar"></span>' if sel else ""
        return f"""<div class="pcard{' sel' if sel else ''}">{bar}
  <div class="row gap8"><span class="ptitle b" data-text="{esc(title)}"></span>{tag}</div>
  <div class="sub sm" data-text="{esc(sub)}"></div>
  <div class="meta sm"><span class="dim">{sp(meta_ru, meta_en)}</span></div>
</div>"""
    cards = (
        pcard("", '3" CINEWHOOP', "1404 4600KV · 4S 850 LiPo · 3×2.5×3", "AUW 275 г · T/W ≈5.6 · VTX 23 дБм", "AUW 275 g · T/W ≈5.6 · VTX 23 dBm") +
        pcard("sel", '5" FREESTYLE', "2306 1750KV · 6S 1300 LiPo · 51466", "AUW 600 г · T/W 9.3 · VTX 27 дБм", "AUW 600 g · T/W 9.3 · VTX 27 dBm", "ВЫБРАНО", sel=True) +
        pcard("", '7" LONG-RANGE', "2807 1300KV · 6S Li-Ion P45B 4.5 Ач · 7×4×3", "AUW 940 г · T/W ≈5.2 · VTX 30 дБм", "AUW 940 g · T/W ≈5.2 · VTX 30 dBm")
    )
    return f"""
<section class="screen" id="scr-LEVELS">
 <div class="hdr">
   {sp("УРОВНИ", "LEVELS", "h1 b")}
   {sp("ПРЕСЕТ → УРОВЕНЬ", "PRESET → LEVEL", "sub sm")}
   <span class="right sm">{fx("RU", "ok")}{fx("/EN")}{fx(" · ")}{sp("РЕЖИМ: СВОБОДНЫЙ ПОЛЁТ", "MODE: FREE FLIGHT")}</span>
 </div>

 <div class="panel levels-presets">
   <span class="pt sm">{sp("ПРЕСЕТ ДРОНА", "DRONE PRESET")}{fx(" / PRESET", "dim")}</span>
   <div class="pcards">{cards}</div>
   <div class="levels-foot sm">{sp("Пресет применяется к следующему полёту. VTX/антенна задаются пресетом (T-082).", "The preset applies to the next flight. VTX/antenna come from the preset (T-082).", wrap=330)}</div>
 </div>

 <div class="panel levels-list">
   <span class="pt sm">{sp("УРОВЕНЬ", "LEVEL")}{fx(" / LEVEL", "dim")}</span>
   <div class="lrows">
     <div class="lrow sel">
       <span class="selbar"></span>
       <div class="ptitle b">{fx("race_ring")}<span class="dim" data-text=" — "></span>{sp("«КОЛЬЦО»", "\"RING\"")}</div>
       <div class="sub sm">{sp("Арена 160×160 м · 6 ворот-пропов · петля 289,5 м · открытый бетон", "160×160 m arena · 6 gate props · 289.5 m loop · open concrete", wrap=500)}</div>
       <div class="meta sm"><span class="dim">{sp("ТИП ", "TYPE ")}</span><span>{sp("СВОБОДНЫЙ ПОЛЁТ", "FREE FLIGHT")}</span><span class="dim" data-text=" · "></span><span class="dim">{sp("СЛОЖНОСТЬ ", "DIFFICULTY ")}</span><span class="amber" data-text="2/3"></span></div>
       <div class="lrow-tag tag sm">{sp("ENTER → ЛЕТАТЬ", "ENTER → FLY")}</div>
     </div>
     <div class="lrow">
       <div class="ptitle b">{fx("bando")}<span class="dim" data-text=" — "></span>{sp("«ПРОМЗОНА»", "\"BANDO\"")}</div>
       <div class="sub sm">{sp("Дворы, склады и ангары · крытые проходы · близкие препятствия", "Yards, warehouses and hangars · covered passages · tight obstacles", wrap=500)}</div>
       <div class="meta sm"><span class="dim">{sp("ТИП ", "TYPE ")}</span><span>{sp("СВОБОДНЫЙ ПОЛЁТ", "FREE FLIGHT")}</span><span class="dim" data-text=" · "></span><span class="dim">{sp("СЛОЖНОСТЬ ", "DIFFICULTY ")}</span><span class="amber" data-text="3/3"></span></div>
     </div>
   </div>
   <div class="levels-foot sm">{sp("Оба уровня доступны сразу. Гонка, таймер и рекорды — post-MVP.", "Both levels are available at once. Race, timer and records are post-MVP.", wrap=700)}</div>
 </div>
 {hintbar([("↑↓", "уровень", "level"), ("←→", "пресет", "preset"), ("Enter", "летать", "fly"), ("Esc", "назад", "back")])}
</section>"""


# ---------------------------------------------------------------- FLIGHT
def stickbox(mode="thr", dot_left=50, dot_top=53, armed=True, extra_cls="", ticks=False):
    """Квадрат индикатора стика: крест, deadzone, точка, метки газа."""
    cls = "stickbox " + ("armed" if armed else "disarm") + (" " + extra_cls if extra_cls else "")
    tick_html = ""
    if ticks:
        tick_html = '<span class="tick min"></span><span class="tick mid"></span><span class="tick max"></span>'
    return (f'<div class="{cls}"><span class="ch"></span><span class="cv"></span>'
            f'<span class="dead"></span>{tick_html}'
            f'<span class="dotmark" style="left:{dot_left}%;top:{dot_top}%"></span></div>')


def screen_flight():
    return f"""
<section class="screen" id="scr-FLIGHT">
 {scene_svg()}
 {corners()}
 <div class="flight-hud">
   <div class="hudplate sm"><span class="dot"></span>{fx("RACE_RING", "b")}{fx(" / ", "dim")}{fx('5" FREESTYLE')}</div>
   <span class="center sm" data-text="FUCKPV // LIVE"></span>
   <div class="hud-right">
     <div class="hudplate sm"><span class="dim">{sp("OSD: ", "OSD: ")}</span><span class="cyan">{sp("ЧИТАЕМЫЙ", "READABLE")}</span></div>
     <div class="hudplate sm" data-text="FPS 60"></div>
   </div>
 </div>
 <div class="osd-frame"></div>
 <div class="osd-tl sm" data-text="LQ 98   RSSI -62"></div>
 <div class="osd-tr sm" data-text="ALT 12 M"></div>
 <div class="osd-bl sm" data-text="BAT 21.2V   CUR 18.4A"></div>
 <div class="osd-br sm" data-text="THR 47%   ARMED"></div>
 <div class="osd-cross" data-text="+"></div>
 <div class="osd-note sm">{sp("OSD 30×16 — буфер FC (read-only), проход RR_FLAG_OSD; не команды ui_layer.", "OSD 30×16 — FC buffer (read-only), RR_FLAG_OSD pass; not ui_layer commands.", wrap=660)}</div>
 <div class="flight-sticks-left">
   <div class="sticklbl sm">{sp("L · ГАЗ/РЫСК", "L · THR/YAW")}</div>
   {stickbox("thr", 50, 53, True, ticks=True)}
   <div class="stickst sm">{sp("ARMED · MODE 2", "ARMED · MODE 2")}</div>
 </div>
 <div class="flight-sticks-right">
   <div class="sticklbl sm" style="text-align:right">{sp("R · КРЕН/ТАНГАЖ", "R · ROLL/PITCH")}</div>
   {stickbox("center", 62, 38, True)}
   <div class="stickst sm" style="text-align:right">{sp("ARMED · 47%", "ARMED · 47%")}</div>
 </div>
 {hintbar([("P", "пауза", "pause"), ("R", "рестарт", "restart"), ("O", "OSD", "OSD"), ("F3", "статистика", "stats")])}
</section>"""


# ---------------------------------------------------------------- PAUSE
def screen_pause():
    return f"""
<section class="screen" id="scr-PAUSE">
 {scene_svg()}
 <div class="veil"></div>
 {corners()}
 <div class="panel pause-panel">
   <span class="pt sm">{sp("ПАУЗА", "PAUSED")}{fx(" / PAUSE", "dim")}</span>
   <div class="pause-sub sm">{fx("RACE_RING · 5\" FREESTYLE · ")}{sp("СВОБОДНЫЙ ПОЛЁТ", "FREE FLIGHT")}</div>
   <div class="pause-menu">
     <div class="mrow focus"><span class="cur b" data-text="›"></span>{sp("ПРОДОЛЖИТЬ", "RESUME", "b")}<span class="mhint sm" data-text="P / Esc"></span></div>
     <div class="mrow"><span class="cur" data-text=" "></span>{sp("РЕСТАРТ", "RESTART")}<span class="mhint sm" data-text="R"></span></div>
     <div class="mrow"><span class="cur" data-text=" "></span>{sp("НАСТРОЙКИ", "SETTINGS")}<span class="mhint sm" data-text="S"></span></div>
     <div class="mrow disabled"><span class="cur" data-text=" "></span>{sp("ГАРАЖ (POST-MVP)", "GARAGE (POST-MVP)")}<span class="mhint sm" data-text="—"></span></div>
     <div class="mrow"><span class="cur" data-text=" "></span>{sp("ВЫЙТИ В МЕНЮ", "EXIT TO MENU")}<span class="mhint sm" data-text="Q"></span></div>
   </div>
   <div class="abs sm dim" style="left:24px;right:24px;bottom:16px;border-top:1px solid var(--line);padding-top:8px">{sp("Пауза замораживает симуляцию на текущем тике. Анимации UI идут по презентационному тику.", "Pause freezes the simulation at the current tick. UI animations run on the presentation tick.", wrap=440)}</div>
 </div>
 {hintbar([("↑↓", "выбор", "select"), ("Enter", "подтвердить", "confirm"), ("P/Esc", "продолжить", "resume")])}
</section>"""


# ---------------------------------------------------------------- MODALS
def screen_modals():
    def modal_card(tag, title_ru, title_en, body_ru, body_en, hint_ru, hint_en, cancel_ru, cancel_en, ok_ru, ok_en, ok_cls="", title_cls="amber"):
        return f"""<div class="modal-card">
  <div class="mcard-tag sm" data-text="{esc(tag)}"></div>
  <div class="mtitle b {title_cls}">{sp(title_ru, title_en)}</div>
  <div class="mbody">{sp(body_ru, body_en, wrap=520)}</div>
  <div class="mhint sm">{sp(hint_ru, hint_en, wrap=520)}</div>
  <div class="mbtns"><div class="btn focus">{sp(cancel_ru, cancel_en, "b")}</div><div class="btn {ok_cls}">{sp(ok_ru, ok_en)}</div></div>
</div>"""
    cards = modal_card("UI_MODAL_CONFIRM_EXIT_FLIGHT",
                       "ВЫЙТИ В МЕНЮ?", "EXIT TO MENU?",
                       "Полёт будет остановлен. Текущая сессия не сохраняется (в MVP нет рекордов и таймера).",
                       "The flight will stop. The current session is not saved (MVP has no records or timer).",
                       "Фокус по умолчанию — «Отмена» (защита от случайного выхода).",
                       "Default focus is Cancel (guards against accidental exit).",
                       "ОТМЕНА", "CANCEL", "ДА, ВЫЙТИ", "YES, EXIT")
    cards += modal_card("UI_MODAL_CONFIRM_RESTART",
                        "ПЕРЕЗАПУСТИТЬ ПОЛЁТ?", "RESTART FLIGHT?",
                        "Полёт начнётся заново с той же точки старта и тем же seed.",
                        "The flight restarts from the same spawn point with the same seed.",
                        "Показывается, если flight_ticks > 3 с; иначе рестарт сразу.",
                        "Shown when flight_ticks > 3 s; otherwise restart is immediate.",
                        "ОТМЕНА", "CANCEL", "РЕСТАРТ", "RESTART")
    cards += modal_card("UI_MODAL_CONFIRM_QUIT_APP",
                        "ВЫЙТИ ИЗ ПРИЛОЖЕНИЯ?", "QUIT THE APP?",
                        "Настройки и выбранные пресет/уровень будут сохранены.",
                        "Settings and the selected preset/level will be saved.",
                        "Фокус по умолчанию — «Отмена». Выход через UI_REQ_QUIT_APP.",
                        "Default focus is Cancel. Quit is requested via UI_REQ_QUIT_APP.",
                        "ОТМЕНА", "CANCEL", "ВЫХОД", "QUIT")
    cards += modal_card("UI_MODAL_RESET_SETTINGS · ПРЕДЛОЖЕНИЕ",
                        "СБРОСИТЬ НАСТРОЙКИ?", "RESET SETTINGS?",
                        "Все параметры вкладок вернутся к значениям по умолчанию.",
                        "All tab parameters return to their default values.",
                        "Требует расширения ui_modal v1.0 (открытый вопрос / ADR).",
                        "Requires extending ui_modal v1.0 (open question / ADR).",
                        "ОТМЕНА", "CANCEL", "СБРОСИТЬ", "RESET", ok_cls="")
    return f"""
<section class="screen" id="scr-MODALS">
 {scene_svg()}
 <div class="veil"></div>
 <div class="hdr" style="border-bottom:none">
   {sp("МОДАЛЬНЫЕ ОКНА", "MODAL DIALOGS", "h1 b")}
   {sp("ПОВЕРХ ЭКРАНА · ФОКУС ТОЛЬКО В ОКНЕ · ESC = ОТМЕНА · ВЫСОТА ПО КОНТЕНТУ", "OVERLAY · FOCUS IN DIALOG ONLY · ESC = CANCEL · HEIGHT BY CONTENT", "sub sm")}
 </div>
 <div class="modal-grid">{cards}</div>
 <div class="banner-row">
   <span class="tag err sm" data-text="UI_MODAL_ERROR_BANNER"></span>
   {sp("! ОШИБКА: УРОВЕНЬ НЕ НАЙДЕН", "! ERROR: LEVEL NOT FOUND", "err sm")}
   <span class="dim sm" data-text="err.level_missing"></span>
   <span style="margin-left:auto" class="sm">{sp("Некритичная ошибка: баннер/тост, фокус не блокируется.", "Non-critical error: banner/toast, focus stays usable.")}</span>
 </div>
 {hintbar([("←→", "выбор", "select"), ("Enter", "подтвердить", "confirm"), ("Esc", "отмена", "cancel")])}
</section>"""


# ---------------------------------------------------------------- SETTINGS
TABS = [
    ("ИНТЕРФЕЙС", "INTERFACE"),
    ("ГРАФИКА", "GRAPHICS"),
    ("ВВОД", "INPUT"),
    ("ДРОН / VTX", "DRONE / VTX"),
    ("ДОСТУПНОСТЬ", "ACCESSIBILITY"),
    ("СИСТЕМА", "SYSTEM"),
]


def _arrow(ch, enabled=True):
    if not ch:
        return '<span class="arr off"></span>'
    c = "arr" if enabled else "arr off"
    return f'<span class="{c}" data-text="{ch}"></span>'


def srow(k_ru, k_en, v_ru, v_en, focus=False, disabled=False, arrows="both", action=False, vcls="",
         tip_ru=None, tip_en=None):
    cls = "srow" + (" focus" if focus else "") + (" disabled" if disabled else "")
    enabled = not disabled
    if arrows == "none":
        lch, rch = "", ""
    elif action:
        lch, rch = "", "→"
    elif arrows == "left":
        lch, rch = "←", ""
    else:
        lch, rch = "←", "→"
    val = f'<span class="val {vcls}">{sp(v_ru, v_en)}</span>'
    sv = f'<span class="sv">{_arrow(lch, enabled)}{val}{_arrow(rch, enabled)}</span>'
    key_html = sp(k_ru, k_en)
    if tip_ru is not None:
        key_html += tip(tip_ru, tip_en if tip_en is not None else tip_ru)
    return f'<div class="{cls}"><span class="sk">{key_html}</span>{sv}</div>'


def settings_screen(sid, tab_idx, title_ru, title_en, left_rows, right_html, foot_ru, foot_en):
    tabs_html = []
    for i, (ru, en) in enumerate(TABS):
        tabs_html.append(f'<span class="tab sm{" on" if i == tab_idx else ""}">{sp(ru, en)}</span>')
    return f"""
<section class="screen" id="scr-{sid}">
 <div class="hdr">
   {sp("НАСТРОЙКИ", "SETTINGS", "h1 b")}
   <div class="tabs">{''.join(tabs_html)}</div>
   <span class="right sm">{sp("Q/E · L RU/EN", "Q/E · L RU/EN")}</span>
 </div>
 <div class="panel settings-panel">
   <span class="pt sm">{sp(title_ru, title_en)}{fx(" / Q · E", "dim")}</span>
   <div class="settings-cols">
     <div class="setcol">{''.join(left_rows)}</div>
     <div class="setcol">{right_html}</div>
   </div>
   <div class="foot sm">{sp(foot_ru, foot_en, wrap=1096)}</div>
 </div>
 {hintbar([("↑↓", "параметр", "item"), ("←→", "значение", "value"), ("Q/E", "вкладка", "tab"), ("Esc", "назад (сохранить)", "back (save)")])}
</section>"""


def note_box(title_ru, title_en, body_ru, body_en, wrap=510):
    return f'<div class="note-box"><div class="nb-title sm">{sp(title_ru, title_en)}</div><div class="sm">{sp(body_ru, body_en, wrap=wrap)}</div></div>'


def screen_settings_ui():
    left = [
        srow("Язык", "Language", "RU", "RU", focus=True),
        srow("Единицы", "Units", "м/с, м", "m/s, m"),
        srow("Масштаб HUD", "HUD scale", "100 %", "100 %"),
        srow("Прозрачность OSD", "OSD opacity", "80 %", "80 %"),
    ]
    right = [
        srow("Подсказки", "Hints", "ВКЛ", "ON", vcls="ok"),
        srow("Показывать FPS", "Show FPS", "ВЫКЛ", "OFF", vcls="dim"),
        srow("Анимации UI", "UI animations", "ВКЛ", "ON"),
        srow("Звук", "Audio", "ВЫКЛ · POST-MVP", "OFF · POST-MVP", disabled=True, arrows="none"),
    ]
    right_html = "".join(right) + note_box(
        "ЗНАЧЕНИЯ ПО УМОЛЧАНИЮ", "DEFAULTS",
        "RU · м/с, м · HUD 100 % · OSD 80 % · подсказки ВКЛ · FPS ВЫКЛ. Параметры ui_settings v1.0; «Анимации UI» — предложение (UI_CFG_NO_ANIM).",
        "RU · m/s, m · HUD 100 % · OSD 80 % · hints ON · FPS OFF. ui_settings v1.0 fields; UI animations is a proposal (UI_CFG_NO_ANIM).")
    return settings_screen(
        "SETTINGS_UI", 0, "ИНТЕРФЕЙС", "INTERFACE", left, right_html,
        "Изменения применяются сразу и сохраняются на выходе (Esc). Звук в MVP отсутствует — вкладка «Звук» не показывается.",
        "Changes apply immediately and are saved on exit (Esc). MVP has no audio — the Audio tab is not shown.")


def screen_settings_gfx():
    left = [
        srow("Разрешение", "Resolution", "1280×720", "1280×720"),
        srow("Режим окна", "Window mode", "ОКОННЫЙ", "WINDOWED"),
        srow("Качество", "Quality", "MEDIUM", "MEDIUM"),
        srow("VSync", "VSync", "ВКЛ", "ON", vcls="ok"),
        srow("HUD в полёте", "Flight HUD", "ВКЛ", "ON", vcls="ok"),
    ]
    right = [
        srow("OSD", "OSD", "ВКЛ", "ON", vcls="ok"),
        srow("Режим OSD", "OSD mode", "РЕАЛИСТИЧНЫЙ", "REALISTIC", focus=True),
        srow("Профиль камеры", "Camera profile", "P1 RATEL 2", "P1 RATEL 2"),
        srow("Скан-линии", "Scanlines", "ВКЛ", "ON"),
        srow("CRT-эффекты", "CRT effects", "СЛАБЫЕ", "LOW"),
    ]
    right_html = "".join(right) + note_box(
        "ПРОФИЛИ КАМЕР P1–P5", "CAMERA PROFILES P1–P5",
        "P1 CADDX RATEL 2 · P2 FOXEER PREDATOR 5 M8 · P3 RUNCAM PHOENIX 2 SP · P4 FOXEER TOOTHLESS 2 WIDE · P5 CADDX ANT. P3/P4 имеют 16:9 CROP-варианты (T-069). Реалистичный OSD вжигается до VTX-помех; читаемый — чистый после грейда (ADR-035/036).",
        "P1 CADDX RATEL 2 · P2 FOXEER PREDATOR 5 M8 · P3 RUNCAM PHOENIX 2 SP · P4 FOXEER TOOTHLESS 2 WIDE · P5 CADDX ANT. P3/P4 have 16:9 CROP variants (T-069). Realistic OSD burns in before VTX noise; readable OSD is clean after grade (ADR-035/036).")
    return settings_screen(
        "SETTINGS_GFX", 1, "ГРАФИКА / ВИДЕО", "GRAPHICS / VIDEO", left, right_html,
        "Скан-линии и CRT-эффекты относятся к сцене/видеосигналу; UI рисуется после грейда (RR_PASS_UI) и не искажается. Профиль LOW отключает часть эффектов и подсказки.",
        "Scanlines and CRT effects belong to the scene/video signal; UI is drawn after grade (RR_PASS_UI) and is not distorted. LOW disables some effects and hints.")


def screen_settings_input():
    left = [
        srow("Устройство", "Device", "HID-ПУЛЬТ", "HID RADIO", focus=True),
        srow("Режим стиков", "Stick mode", "MODE 2", "MODE 2"),
        srow("Мастер калибровки", "Calibration wizard", "ВЫПОЛНИТЬ", "RUN", action=True),
        srow("Привязки функций", "Function bindings", "ОТКРЫТЬ", "OPEN", action=True),
        srow("Мёртвая зона", "Deadzone", "15 %", "15 %",
             tip_ru="Мёртвая зона 0.05–0.40 (по умолчанию 0.15). Ниже 0.05 — дрожание, выше 0.40 — потеря управления.",
             tip_en="Deadzone 0.05–0.40 (default 0.15). Below 0.05 — jitter, above 0.40 — loss of control."),
        srow("Trim / endpoints", "Trim / endpoints", "1500 · 1000–2000", "1500 · 1000–2000"),
        srow("Задержка автоповтора", "Repeat delay", "400 мс", "400 ms"),
        srow("Шаг автоповтора", "Repeat rate", "90 мс", "90 ms"),
        srow("Инверсия стика Y", "Invert stick Y", "ВЫКЛ", "OFF"),
    ]
    binds = [
        ("P", "пауза", "pause"), ("R", "рестарт", "restart"), ("O", "OSD", "OSD"),
        ("L", "RU/EN", "RU/EN"), ("F3", "статистика", "stats"), ("Q/E", "вкладка", "tab"),
        ("Enter", "выбрать", "select"), ("Esc", "назад", "back"),
    ]
    bhtml = "".join(f'<div class="bind-row">{key(k)}<span class="sm">{sp(ru, en)}</span></div>' for k, ru, en in binds)
    right_html = (
        '<div class="note-box" style="margin-top:0"><div class="nb-title sm">'
        + sp("ПРИВЯЗКИ КЛАВИШ (ФИКСИРОВАНЫ)", "KEY BINDINGS (FIXED)")
        + "</div>" + bhtml + "</div>"
        + note_box("СТИКИ И СВИТЧИ", "STICKS AND SWITCHES",
                   "Стики меню: E/A — фокус, R — значение; SA/SB — подтвердить/назад. AUX1 (ARM) не используется UI. Клавиатура, HID и геймпад равноправны.",
                   "Menu sticks: E/A focus, R value; SA/SB confirm/back. AUX1 (ARM) is never used by UI. Keyboard, HID and gamepad are equal."))
    return settings_screen(
        "SETTINGS_INPUT", 2, "ВВОД / УПРАВЛЕНИЕ", "INPUT / CONTROL", left, right_html,
        "Мёртвая зона 0.05–0.40 (умолч. 0.15); автоповтор 100–1500 мс / 40–300 мс. Режим стиков MODE 2 (по умолч.), 1/3/4 — опция. Мастер калибровки и привязки — макеты CALIBRATION/BINDINGS; профиль HID — T-073.",
        "Deadzone 0.05–0.40 (default 0.15); repeat 100–1500 ms / 40–300 ms. Stick mode MODE 2 (default), 1/3/4 optional. Calibration wizard and bindings — CALIBRATION/BINDINGS mockups; HID profile — T-073.")


def screen_settings_drone():
    left = [
        srow("Пресет дрона", "Drone preset", '5" FREESTYLE', '5" FREESTYLE', focus=True),
        srow("Профиль камеры", "Camera profile", "P1 RATEL 2", "P1 RATEL 2"),
        srow("Мощность VTX", "VTX power", "500 мВт · 27 дБм", "500 mW · 27 dBm", disabled=True),
        srow("Антенна", "Antenna", "RHCP 2 дБи", "RHCP 2 dBi", disabled=True, arrows="none"),
        srow("Частота", "Frequency", "5800 МГц", "5800 MHz", disabled=True, arrows="none"),
        srow("Масса · T/W", "Mass · T/W", "600 г · 9.3", "600 g · 9.3", disabled=True, arrows="none"),
        srow("PID и рейты", "PID & rates", "ОТКРЫТЬ · POST-MVP", "OPEN · POST-MVP", disabled=True, action=True),
        srow("Гараж и комплектующие", "Garage & parts", "POST-MVP", "POST-MVP", disabled=True, arrows="none"),
    ]
    right_html = ""
    for name, v in [('3" CINEWHOOP', "200 мВт · 23 дБм"), ('5" FREESTYLE', "500 мВт · 27 дБм"), ('7" LONG-RANGE', "1000 мВт · 30 дБм")]:
        v_en = v.replace("мВт", "mW").replace("дБм", "dBm")
        right_html += f'<div class="kv"><span class="k sm" data-text="{esc(name)}"></span><span class="v sm">{sp(v, v_en)}</span></div>'
    right_html += note_box(
        "ИСТОЧНИК ДАННЫХ", "DATA SOURCE",
        "presets/drone_*.json → video_link (T-082): 3\" 23 дБм, 5\" 27 дБм, 7\" 30 дБм; антенна RHCP 2 дБи, кабель 0.5 дБ, 5800 МГц. Профиль камеры — camera_profiles P1–P5 (T-069); VTX/антенна только для чтения из пресета.",
        "presets/drone_*.json → video_link (T-082): 3\" 23 dBm, 5\" 27 dBm, 7\" 30 dBm; RHCP antenna 2 dBi, cable 0.5 dB, 5800 MHz. Camera profile — camera_profiles P1–P5 (T-069); VTX/antenna are read-only from the preset.")
    return settings_screen(
        "SETTINGS_DRONE", 3, "ДРОН · КАМЕРА · VTX", "DRONE · CAMERA · VTX", left, right_html,
        "Пресет меняется также на экране УРОВНИ и применяется к следующему полёту. PID/рейты и гараж — дизайн-макеты post-MVP.",
        "The preset can also be changed on LEVELS and applies to the next flight. PID/rates and garage are post-MVP design mockups.")


def screen_settings_a11y():
    left = [
        srow("Режим OSD", "OSD mode", "ЧИТАЕМЫЙ", "READABLE", focus=True),
        srow("Снижение мерцания CRT", "Reduce CRT flicker", "ВКЛ", "ON", vcls="ok",
             tip_ru="Отключает мерцание скан-линий и интерлейс; связано с профилем качества и RR_FLAG_OSD_READABLE.",
             tip_en="Disables scanline flicker and interlace; tied to quality profile and RR_FLAG_OSD_READABLE."),
        srow("Скан-линии", "Scanlines", "ВЫКЛ", "OFF"),
        srow("CRT-эффекты", "CRT effects", "ВЫКЛ", "OFF"),
        srow("Масштаб HUD", "HUD scale", "125 %", "125 %"),
        srow("Индикаторы стиков", "Stick indicators", "ВКЛ", "ON", vcls="ok"),
        srow("Вспышки и анимации", "Flashes & animations", "УМЕНЬШЕНЫ", "REDUCED"),
        srow("Подсказки", "Hints", "ВКЛ", "ON", vcls="ok"),
        srow("Прозрачность OSD", "OSD opacity", "100 %", "100 %"),
    ]
    right_html = note_box(
        "ДОСТУПНОСТЬ", "ACCESSIBILITY",
        "WCAG 2.x: основной текст ≥ 7:1 (AAA), dim ≥ 4.5:1 (AA), фокус ≥ 3:1. «Читаемый» OSD: белый + чёрная обводка после грейда. Цвет не единственный носитель смысла: статусы дублируются текстом и формой. Индикаторы стиков — опция HUD (по умолчанию ВКЛ, можно скрыть). Рекомендуемые значения: читаемый OSD, без скан-линий и CRT-эффектов, HUD 125 %, OSD 100 %.",
        "WCAG 2.x: body text ≥ 7:1 (AAA), dim ≥ 4.5:1 (AA), focus ≥ 3:1. Readable OSD: white + black outline after grade. Color is not the only carrier of meaning: statuses are duplicated by text and shape. Stick indicators are a HUD option (ON by default, can be hidden). Recommended: readable OSD, no scanlines/CRT effects, HUD 125 %, OSD 100 %.")
    return settings_screen(
        "SETTINGS_A11Y", 4, "ДОСТУПНОСТЬ", "ACCESSIBILITY", left, right_html,
        "Доступность не меняет физику и управление. «Снижение мерцания CRT» отключает интерлейс/мерцание скан-линий; в рантайме связано с профилем качества и RR_FLAG_OSD_READABLE. Индикаторы стиков — слой ui_layer поверх OSD, не дублируют OSD-поля.",
        "Accessibility does not change physics or controls. Reduce CRT flicker disables interlace/scanline flicker; in runtime it is tied to quality profile and RR_FLAG_OSD_READABLE. Stick indicators are a ui_layer overlay above OSD and do not duplicate OSD fields.")


def screen_settings_sys():
    left = [
        srow("Версия", "Version", "v0.1 MVP", "v0.1 MVP", arrows="none"),
        srow("Движок", "Engine", "GL 2.1 / WebGL1", "GL 2.1 / WebGL1", arrows="none"),
        srow("FC", "FC", "Betaflight 4.5.1 SITL", "Betaflight 4.5.1 SITL", arrows="none"),
        srow("Звук", "Audio", "НЕТ В MVP", "NONE IN MVP", disabled=True, arrows="none"),
        srow("Лицензии", "Licenses", "ОТКРЫТЬ", "OPEN", action=True),
        srow("Сбросить настройки", "Reset settings", "ОТКРЫТЬ", "OPEN", action=True, focus=True,
             tip_ru="Сбрасывает все вкладки к значениям по умолчанию; требует подтверждения (UI_MODAL_RESET_SETTINGS, ADR).",
             tip_en="Resets all tabs to defaults; requires confirmation (UI_MODAL_RESET_SETTINGS, ADR)."),
        srow("Выход из приложения", "Quit app", "ВЫХОД", "QUIT", action=True),
    ]
    licenses = [
        "FuckPV — GPL-3.0-or-later",
        "Betaflight 4.5.1 — GPL-3.0",
        "IBM Plex Sans — SIL OFL 1.1",
        "JetBrains Mono — SIL OFL 1.1",
        "ui_font: 191 глифов, 16 px, 256×256 R8",
        "ui_font_small: 191 глифов, 12 px, 256×256 R8",
        "UI_API v1.0 · render_retro v0.6 · OSD MAX7456 30×16",
    ]
    lic_rows = "".join(f'<div class="kv"><span class="k sm" data-text="{esc(x)}"></span></div>' for x in licenses[:4])
    lic_rows += f'<div class="kv"><span class="k sm">{sp("ui_font: 9 strikes 8–48 px, 191 глиф, 512×256 R8 AA", "ui_font: 9 strikes 8–48 px, 191 glyphs, 512×256 R8 AA")}</span></div>'
    lic_rows += f'<div class="kv"><span class="k sm">{sp("ui_font_3x: 48 px, 1024×1024 R8 AA", "ui_font_3x: 48 px, 1024×1024 R8 AA")}</span></div>'
    lic_rows += f'<div class="kv" style="border-bottom:none"><span class="k sm">{sp("UI_API v1.0 · render_retro v0.6 · OSD MAX7456 30×16", "UI_API v1.0 · render_retro v0.6 · OSD MAX7456 30×16")}</span></div>'
    right_html = '<div class="sm cyan" style="margin-bottom:8px">' + sp("ЛИЦЕНЗИИ И СБОРКА", "LICENSES AND BUILD") + '</div>' + lic_rows + note_box(
        "ИСТОЧНИКИ", "SOURCES",
        "Полный текст лицензий — в LICENSES/ и SOURCE_OFFER.md; TTF в дистрибутив не входят. Сброс настроек требует модального окна, которого нет в ui_modal v1.0 (открытый вопрос / ADR).",
        "Full license texts live in LICENSES/ and SOURCE_OFFER.md; TTF files are not shipped. Reset settings needs a modal not present in ui_modal v1.0 (open question / ADR).")
    return settings_screen(
        "SETTINGS_SYS", 5, "СИСТЕМА / О ПРОГРАММЕ", "SYSTEM / ABOUT", left, right_html,
        "Настройки сохраняются на выходе (Esc). Сброс возвращает значения по умолчанию. Сторонние компоненты и лицензии перечислены для соблюдения GPL-3.0-or-later и OFL 1.1.",
        "Settings are saved on exit (Esc). Reset restores defaults. Third-party components and licenses are listed to comply with GPL-3.0-or-later and OFL 1.1.")


# ---------------------------------------------------------------- CALIBRATION
def screen_calibration():
    steps = [
        ("done", "Устройство", "Device", "HID RADIO", "HID RADIO"),
        ("done", "Центр стиков", "Center sticks", "1500", "1500"),
        ("cur", "Края и углы", "Extremes & corners", "4/4", "4/4"),
        ("todo", "Газ: мин/макс", "Throttle min/max", "0", "0"),
        ("todo", "Мёртвая зона / trim", "Deadzone / trim", "15 %", "15 %"),
        ("todo", "Проверка и сохранение", "Verify & save", "—", "—"),
    ]
    step_html = ""
    for i, (st, ru, en, sru, sen) in enumerate(steps, 1):
        mark = "✓" if st == "done" else (">" if st == "cur" else "·")
        smeta = f'<span class="smeta sm">{sp(sru, sen)}</span>'
        step_html += (f'<div class="step {st}"><span class="snum sm" data-text="{mark}"></span>'
                      f'<span class="stitle sm">{fx(f"{i:02d} ")}{sp(ru, en)}</span>{smeta}</div>')

    def calbar(lo, hi, live, zero=False):
        z = '<span class="zeroline"></span>' if zero else ""
        return (f'<div class="calbar"><span class="cap" style="left:{lo}%;right:{100 - hi}%"></span>'
                f'{z}<span class="live" style="left:{live}%"></span></div>')

    chans = [
        ("ROLL", 4, 96, 82, "1503 · 1004–1997", True),
        ("PITCH", 5, 95, 17, "1498 · 1005–1996", True),
        ("YAW", 5, 95, 36, "1501 · 1004–1998", True),
        ("THR", 4, 96, 92, "1992 · 1004–1998", False),
    ]
    ch_html = ""
    for name, lo, hi, live, val, zero in chans:
        ch_html += (f'<div class="calchan"><span class="cname sm" data-text="{name}"></span>'
                    f'{calbar(lo, hi, live, zero)}<span class="cval sm" data-text="{val}"></span></div>')

    return f"""
<section class="screen" id="scr-CALIBRATION">
 <div class="hdr">
   {sp("МАСТЕР КАЛИБРОВКИ", "CALIBRATION WIZARD", "h1 b")}
   {sp("ШАГ 3/6 · КРАЙНИЕ ПОЛОЖЕНИЯ", "STEP 3/6 · STICK EXTREMES", "sub sm")}
   <span class="right sm">{sp("HID-ПУЛЬТ · MODE 2", "HID RADIO · MODE 2")}</span>
 </div>
 <div class="panel cal-left">
   <span class="pt sm">{sp("ЭТАПЫ", "STEPS")}{fx(" / 6", "dim")}</span>
   <div class="cal-body">
     {step_html}
     <div class="mini-progress" style="margin-top:12px"><div class="fill" style="width:50%"></div></div>
     <div class="sm dim" style="margin-top:6px">{sp("ШАГ 3 ИЗ 6 · 50 %", "STEP 3 OF 6 · 50 %")}</div>
     <div class="note-box sm" style="margin-top:14px">{sp("Таймаут шага 20 с: подсказка и повтор. Esc — отмена без сохранения профиля.", "Step timeout 20 s: hint and retry. Esc cancels without saving the profile.", wrap=270)}</div>
   </div>
 </div>
 <div class="panel cal-mid">
   <span class="pt sm">{sp("ШАГ 3 · КРАЙНИЕ ПОЛОЖЕНИЯ", "STEP 3 · STICK EXTREMES")}{fx(" / RANGE", "dim")}</span>
   <div class="cal-body">
     <div class="cal-instruction sm">{sp("Переведите оба стика по очереди в 4 угла и на полный газ, затем верните в центр.", "Move both sticks one by one to all 4 corners and full throttle, then return to center.", wrap=430)}</div>
     <div class="cal-sticks">
       <div class="stickwrap"><div class="sticklbl sm">{sp("L · ГАЗ/РЫСК", "L · THR/YAW")}</div>{stickbox("thr", 88, 12, True, ticks=True)}<div class="stickst sm">{sp("КРАЙ 4/4", "EDGE 4/4")}</div></div>
       <div class="stickwrap"><div class="sticklbl sm">{sp("R · КРЕН/ТАНГАЖ", "R · ROLL/PITCH")}</div>{stickbox("center", 86, 16, True)}<div class="stickst sm">{sp("УГОЛ 4/4", "CORNER 4/4")}</div></div>
     </div>
     <div class="cal-chans">{ch_html}</div>
     <div class="calhint sm" style="margin-top:12px">{sp("Подсказка: если канал не достигает края, проверьте MIXES на пульте; повторите шаг.", "Hint: if a channel does not reach the edge, check MIXES on the radio; retry the step.", wrap=430)}</div>
   </div>
 </div>
 <div class="panel cal-right">
   <span class="pt sm">{sp("ПРОВЕРКА", "VERIFY")}{fx(" / LIVE", "dim")}</span>
   <div class="cal-body">
     <div class="calkv"><span class="k sm">{sp("Устройство", "Device")}</span><span class="v sm" data-text="HID RADIO · 8 CH"></span></div>
     <div class="calkv"><span class="k sm">{sp("Режим", "Mode")}</span><span class="v sm" data-text="MODE 2"></span></div>
     <div class="calkv"><span class="k sm">{sp("Захват", "Captured")}</span><span class="v sm ok">{sp("4 / 4", "4 / 4")}</span></div>
      <div class="calkv"><span class="k sm withtip">{sp("Уход центра", "Center drift")}{tip("Дрейф центра после калибровки. Норма ≤ 3 %; при большем отклонении повторите шаг 2.", "Center drift after calibration. Norm ≤ 3 %; if larger, retry step 2.", small=True)}</span><span class="v sm" data-text="±1.2 %"></span></div>
     <div class="calkv" style="border-bottom:none"><span class="k sm">{sp("Таймаут шага", "Step timeout")}</span><span class="v sm" data-text="20 s"></span></div>
     <div class="btncol" style="margin-top:14px">
       <div class="btn focus">{sp("ДАЛЕЕ →", "NEXT →", "b")}</div>
       <div class="btn">{sp("← НАЗАД", "← BACK")}</div>
       <div class="btn">{sp("ПОВТОР ШАГА", "RETRY STEP")}</div>
       <div class="btn">{sp("ОТМЕНА", "CANCEL")}</div>
     </div>
     <div class="sm dim" style="margin-top:12px">{sp("Отмена не сохраняет профиль. Сохранение — шаг 6: settings_ui.json + профиль HID.", "Cancel discards the profile. Save — step 6: settings_ui.json + HID profile.", wrap=232)}</div>
   </div>
 </div>
 {hintbar([("Enter", "далее", "next"), ("Esc", "отмена", "cancel"), ("Q/E", "шаг", "step")])}
</section>"""


# ---------------------------------------------------------------- BINDINGS
def screen_bindings():
    rows = [
        ("ARM", "ARM", "AUX 1", "1700–2100", "MVP · FC", "ok", True, False),
        ("PREARM", "PREARM", "AUX 2", "1700–2100", "MVP", "ok", False, False),
        ("РЕЖИМ (ANGLE/HORIZON)", "MODE (ANGLE/HORIZON)", "AUX 3", "1300–1700", "MVP", "ok", False, False),
        ("FLIP / TURTLE", "FLIP / TURTLE", "AUX 4", "1700–2100", "POST-MVP", "warn", False, False),
        ("BEEPER", "BEEPER", "AUX 5", "1700–2100", "POST-MVP", "warn", False, False),
        ("VTX PIT", "VTX PIT", "AUX 6", "1700–2100", "POST-MVP", "warn", False, False),
        ("BLACKBOX", "BLACKBOX", "AUX 7", "1700–2100", "POST-MVP", "warn", False, False),
        ("СВОБОДНЫЙ AUX 8", "FREE AUX 8", "—", "—", "—", "dim", False, True),
    ]
    rhtml = ""
    for ru, en, ch, rng, tag_ru, tcls, foc, dis in rows:
        tag_en = {"MVP · FC": "MVP · FC", "MVP": "MVP", "POST-MVP": "POST-MVP", "—": "—"}[tag_ru]
        tag_html = f'<span class="tag sm {tcls} btag">{sp(tag_ru, tag_en)}</span>' if tag_ru != "—" else '<span class="sm dim btag" data-text="—"></span>'
        cls = "brow" + (" focus" if foc else "") + (" disabled" if dis else "")
        rhtml += (f'<div class="{cls}"><span class="bfn sm">{sp(ru, en)}</span>'
                  f'<span class="bch sm" data-text="{esc(ch)}"></span>'
                  f'<span class="brng sm" data-text="{esc(rng)}"></span>{tag_html}</div>')
    ax_bars = [
        ("AUX1", 4, 100, 2000, True),
        ("AUX2", 0, 4, 1000, False),
        ("AUX3", 48, 52, 1500, False),
        ("AUX4", 0, 4, 1000, False),
    ]
    ax_html = ""
    for name, lo, hi, val, hot in ax_bars:
        ax_html += (f'<div class="axbar{" hot" if hot else ""}"><span class="axname sm" data-text="{name}"></span>'
                    f'<div class="axtrack"><div class="axfill" style="left:{lo}%;right:{100 - hi}%"></div></div>'
                    f'<span class="axval sm" data-text="{val}"></span></div>')
    return f"""
<section class="screen" id="scr-BINDINGS">
 <div class="hdr">
   {sp("НАСТРОЙКИ ПУЛЬТА", "REMOTE SETTINGS", "h1 b")}
   {sp("ПРИВЯЗКИ ФУНКЦИЙ · АВТООПРЕДЕЛЕНИЕ ТУМБЛЕРА", "FUNCTION BINDINGS · SWITCH AUTO-DETECT", "sub sm")}
   <span class="right sm" data-text="AUX 1–12 · 8 SW"></span>
 </div>
 <div class="panel bind-left">
   <span class="pt sm">{sp("ФУНКЦИИ И ПРИВЯЗКИ", "FUNCTIONS AND BINDINGS")}{fx(" / BIND", "dim")}</span>
   <div class="cal-body">
     <div class="bind-grid-hdr sm"><span>{sp("ФУНКЦИЯ", "FUNCTION")}</span><span>{sp("КАНАЛ", "CH")}</span><span>{sp("ДИАПАЗОН", "RANGE")}</span><span>{sp("ЭТАП", "STAGE")}</span></div>
     {rhtml}
     <div class="note-box sm" style="margin-top:10px">{sp("AUX1 (ARM) не используется меню; UI читает свитчи только вне FLIGHT и при cms_active = 0. Занятый канал требует подтверждения замены.", "AUX1 (ARM) is never used by UI menus; UI reads switches only outside FLIGHT and when cms_active = 0. A busy channel asks to confirm replacement.", wrap=490)}</div>
   </div>
 </div>
 <div class="panel bind-right">
   <span class="pt sm">{sp("АВТООПРЕДЕЛЕНИЕ ТУМБЛЕРА", "SWITCH AUTO-DETECT")}{fx(" / AUTO", "dim")}</span>
   <div class="cal-body">
     <div class="calkv"><span class="k sm">{sp("Функция", "Function")}</span><span class="v sm b">{sp("ARM", "ARM")}</span></div>
     <div class="calkv"><span class="k sm">{sp("Канал", "Channel")}</span><span class="v sm">{sp("AUX 1 · ожидание", "AUX 1 · waiting")}</span></div>
     <div class="detectbox" style="margin-top:10px;padding:8px 12px">
       <div class="dtitle sm">{sp("НАЖМИТЕ ПЕРЕКЛЮЧАТЕЛЬ ARM", "FLIP THE ARM SWITCH")}</div>
       <div class="sm">{sp("Удерживайте 0.3 с; захват по фронту.", "Hold 0.3 s; capture on the edge.", wrap=470)}</div>
       <div class="mini-progress" style="margin-top:6px"><div class="fill" style="width:40%;background:var(--amber)"></div></div>
       <div class="sm dim" style="margin-top:4px">{sp("ОЖИДАНИЕ ВВОДА… 4 с / 10 с", "WAITING FOR INPUT… 4 s / 10 s")}</div>
     </div>
     <div style="margin-top:8px">{ax_html}</div>
     <div class="calkv" style="margin-top:4px"><span class="k sm">{sp("Результат", "Result")}</span><span class="v sm ok">{sp("AUX 1 · ↑ · 1700–2100", "AUX 1 · ↑ · 1700–2100")}</span></div>
      <div style="display:flex; gap:8px; margin-top:8px"><div class="btn" style="height:var(--plate-btn-h-compact)">{sp("ОТМЕНА", "CANCEL")}</div><div class="btn focus" style="height:var(--plate-btn-h-compact)">{sp("ПОВТОРИТЬ", "RETRY", "b")}</div></div>
     <div class="sm dim" style="margin-top:8px">{sp("Таймаут 10 с → возврат без изменения привязки; занятый канал → подтверждение замены.", "10 s timeout → return without changing the binding; busy channel → confirm replacement.", wrap=470)}</div>
   </div>
 </div>
 {hintbar([("Esc", "отмена", "cancel"), ("Enter", "назначить", "assign"), ("Del", "сброс", "clear")])}
</section>"""


# ---------------------------------------------------------------- SCROLLBARS
def screen_scrollbars():
    rows_html = ""
    for i in range(1, 17):
        foc = ' focus' if i == 5 else ''
        rows_html += (f'<div class="srow{foc}"><span class="sk">{sp("Параметр", "Option")}{fx(f" {i:02d}")}</span>'
                      f'<span class="sv"><span class="arr off"></span><span class="val">{sp("ВКЛ", "ON")}</span><span class="arr off"></span></span></div>')
    tb_lines = [
        'FuckPV — GPL-3.0-or-later', 'Betaflight 4.5.1 — GPL-3.0',
        'IBM Plex Sans — SIL OFL 1.1', 'ui_font_xs: 8 px, 191 glyphs, 256×128 R8',
        'ui_font_small: 12 px, 191 glyphs, 256×256 R8', 'ui_font: 16 px, 191 glyphs, 512×256 R8',
        'ui_font_small_lg: 18 px, 191 glyphs, 512×256 R8', 'ui_font_lg: 24 px, 191 glyphs, 512×512 R8',
        'ui_font_2x: 32 px, 191 glyphs, 1024×512 R8', 'ui_font_small_2x: 24 px, 191 glyphs, 512×512 R8',
        'ui_font_3x: 48 px, 191 glyphs, 1024×1024 R8', 'ui_font_small_3x: 36 px, 191 glyphs, 1024×512 R8',
    ]
    tb_rows = "".join(f'<div class="mini-row" style="height:28px"><span class="sm">{fx(x)}</span></div>' for x in tb_lines)
    tb_rows += f'<div class="mini-row" style="height:28px"><span class="sm">{sp("TTF в дистрибутив не входят; тексты — в LICENSES/.", "TTF files are not shipped; texts live in LICENSES/.")}</span></div>'

    def sample(cls, label_ru, label_en):
        return (f'<div style="width:72px"><div class="sbar-sample compact {cls}">'
                f'<div class="vtrack"></div><div class="vthumb" style="top:6px;height:16px"></div></div>'
                f'<div class="sm dim" style="margin-top:4px">{sp(label_ru, label_en)}</div></div>')

    samples = (sample("", "ОБЫЧН.", "IDLE") + sample("hover", "НАВЕД.", "HOVER") +
               sample("active", "АКТИВ.", "ACTIVE") + sample("disabled", "ОТКЛ.", "DISABLED"))

    return f"""
<section class="screen" id="scr-SCROLLBARS">
 <div class="hdr">
   {sp("СКРОЛЛБАРЫ", "SCROLLBARS", "h1 b")}
   {sp("МАЛЕНЬКИЕ ОКНА · ПЕРЕПОЛНЕНИЕ · 640×360", "SMALL WINDOWS · OVERFLOW · 640×360", "sub sm")}
   <span class="right sm">{sp("ТРЕК 16 px · ПОЛЗУНОК ≥ 24 px", "TRACK 16 px · THUMB ≥ 24 px")}</span>
 </div>
 <div class="panel scr-left">
   <span class="pt sm">{sp("СПИСОК НАСТРОЕК · 16 СТРОК", "SETTINGS LIST · 16 ROWS")}{sp(" / 9 ВИДНО", " / 9 VISIBLE", "dim")}</span>
   <div class="scrollbox" style="position:absolute;left:18px;right:18px;top:44px;bottom:58px">
     <div class="scrollview">
       <div class="scrollinner" style="margin-top:-176px">{rows_html}</div>
     </div>
     <div class="vscroll">
       <div class="varr sm" data-text="↑"></div>
       <div class="vtrack"><div class="vthumb" style="top:78px;height:270px"></div></div>
       <div class="varr sm" data-text="↓"></div>
     </div>
   </div>
   <div class="foot sm">{sp("Фокус виден; колесо — 1 строка; PgUp/PgDn — страница.", "Focus stays visible; wheel — 1 row; PgUp/PgDn — page.")}</div>
 </div>
 <div class="panel scr-right-top">
   <span class="pt sm">{sp("TEXT BOX · ПЕРЕПОЛНЕНИЕ", "TEXT BOX · OVERFLOW")}{fx(" / SCROLL", "dim")}</span>
   <div class="textbox" style="position:absolute;left:20px;right:20px;top:42px;bottom:14px">
     <div class="tb-title sm">{sp("ТЕКСТ · ЛИЦЕНЗИИ", "TEXT · LICENSES")}</div>
     <div class="scrollbox tb-box">
       <div class="scrollview"><div class="scrollinner" style="margin-top:-28px">{tb_rows}</div></div>
       <div class="vscroll">
         <div class="varr sm" data-text="↑"></div>
         <div class="vtrack"><div class="vthumb active" style="top:14px;height:24px"></div></div>
         <div class="varr sm" data-text="↓"></div>
       </div>
     </div>
   </div>
 </div>
 <div class="panel scr-right-bot">
   <span class="pt sm">{sp("СОСТОЯНИЯ И ПРАВИЛА", "STATES AND RULES")}{fx(" / 640×360", "dim")}</span>
   <div class="cal-body">
     <div style="display:flex; gap:10px">{samples}</div>
     <div style="margin-top:8px">
       <div class="legend-line sm">{sp("Помещается → скрыт; переполнение → трек виден.", "Fits → hidden; overflow → track visible.", wrap=510)}</div>
       <div class="legend-line sm">{sp("Колесо — 1 строка; PgUp/PgDn — страница; ↑↓ — фокус.", "Wheel — 1 row; PgUp/PgDn — page; ↑↓ — focus.", wrap=510)}</div>
       <div class="legend-line sm">{sp("Трек 16 px (8 px при 640×360); ползунок ≥ 24 px.", "Track 16 px (8 px at 640×360); thumb ≥ 24 px.", wrap=510)}</div>
       <div class="legend-line sm">{sp("Модалка растёт по высоте (без скролла); много текста → TEXT BOX.", "Modal grows in height (no scroll); lots of text → TEXT BOX.", wrap=510)}</div>
       <div class="legend-line sm dim">{sp("Контраст: dim 6.06:1 · ok 10.5:1 · amber 10.9:1.", "Contrast: dim 6.06:1 · ok 10.5:1 · amber 10.9:1.", wrap=510)}</div>
     </div>
   </div>
 </div>
 {hintbar([("↑↓", "фокус", "focus"), ("PgUp/PgDn", "страница", "page"), ("Колесо", "строка", "row"), ("Esc", "назад", "back")])}
</section>"""


# ---------------------------------------------------------------- TIPS / ELLIPSIS / TEXT BOX
def screen_tips():
    long1_ru = "Калибровка пульта: центр, крайние положения, газ, мёртвая зона, trim и проверка профиля"
    long1_en = "Radio calibration: center, stick extremes, throttle, deadzone, trim and profile verification"
    long2_ru = "UI_MODAL_CONFIRM_EXIT_FLIGHT · Полёт будет остановлен; текущая сессия не сохраняется без рекордов и таймера"
    long2_en = "UI_MODAL_CONFIRM_EXIT_FLIGHT · The flight stops; the current session is not saved (MVP has no records or timer)"
    long3_ru = "Пресет 5\" FREESTYLE: 2306 1750KV · 6S 1300 LiPo · пропеллеры 51466 · VTX 500 мВт · OSD читаемый"
    long3_en = "Preset 5\" FREESTYLE: 2306 1750KV · 6S 1300 LiPo · 51466 props · VTX 500 mW · readable OSD"
    tip_ru = "Подсказка показывается по ховеру или фокусу сразу (0 мс); окно следует за мышью; цвет знака и обводки равен цвету текста."
    tip_en = "The hint opens on hover or focus instantly (0 ms); the window follows the mouse; icon and border use the current text color."

    trows = (
        f'<div class="trow"><span class="sm" id="demo-ell" data-ru="{esc(long1_ru)}" data-en="{esc(long1_en)}" data-ellipsis="430"></span></div>'
        f'<div class="trow"><span class="sm" data-ru="{esc(long2_ru)}" data-en="{esc(long2_en)}" data-ellipsis="300"></span></div>'
        f'<div class="trow focus"><span class="sm" data-ru="{esc(long3_ru)}" data-en="{esc(long3_en)}" data-ellipsis="430"></span></div>'
        f'<div class="trow">{sp("Короткая строка — помещается целиком.", "Short line — fits completely.", "sm")}</div>'
    )

    lines = [
        'FuckPV — GPL-3.0-or-later',
        'Betaflight 4.5.1 — GPL-3.0',
        'IBM Plex Sans — SIL OFL 1.1',
        'ui_font_lg: 24 px, 512×512 R8',
        'ui_font_3x: 48 px, 1024×1024 R8',
    ]
    tb_rows = "".join(f'<div class="mini-row" style="height:24px"><span class="sm">{fx(x)}</span></div>' for x in lines)
    tb_rows += f'<div class="mini-row" style="height:24px"><span class="sm">{sp("TTF в поставку не входят.", "TTF files are not shipped.")}</span></div>'

    return f"""
<section class="screen" id="scr-TIPS">
 <div class="hdr">
   {sp("ПОДСКАЗКИ", "TIPS", "h1 b")}
   {sp("ELLIPSIS · TIP «?» · TEXT BOX · МОДАЛКИ", "ELLIPSIS · TIP «?» · TEXT BOX · MODALS", "sub sm")}
   <span class="right sm">{sp("ХОВЕР 0 мс · СЛЕДУЕТ ЗА МЫШЬЮ · SAFE AREA 64×36", "HOVER 0 ms · FOLLOWS MOUSE · SAFE AREA 64×36")}</span>
 </div>
 <div class="panel" style="left:64px;top:98px;width:520px;height:530px">
   <span class="pt sm">{sp("ELLIPSIS · ДЛИННЫЕ СТРОКИ", "ELLIPSIS · LONG LINES")}{fx(" / TEXT", "dim")}</span>
   <div class="cal-body">
     <div class="sm dim" style="margin-bottom:8px">{sp("Обрезка по метрикам advance; шрифт, кегль и высота строки те же, что у обычного текста; … (U+2026) из атласа; пунктир — признак полного текста. Ховер 0 мс, окно следует за мышью; Tab/геймпад — фокус.", "Truncation by advance metrics; font, size and line height match normal text; ellipsis … (U+2026) from the atlas; dotted = full text. Hover 0 ms, window follows the mouse; Tab/gamepad — focus.", wrap=470)}</div>
     {trows}
     <div class="sm cyan" style="margin-top:10px;margin-bottom:4px">{sp("ПРАВИЛА ДЛЯ UI_LAYER", "RULES FOR UI_LAYER")}</div>
     <div class="sm" style="margin-top:4px">{sp("Переполнение: сумма advance + spacing > W·scale → префикс + … из атласа; кегль/высота не меняются.", "Overflow: sum(advance) + spacing > W·scale → prefix + … from the atlas; size/height stay unchanged.", wrap=470)}</div>
     <div class="sm" style="margin-top:4px">{sp("Пунктир — признак обрезки; тултип 360 px, перенос, safe area, снизу/сверху.", "Dotted = truncated; tooltip 360 px, wrap, safe area, below/above.", wrap=470)}</div>
     <div class="sm" style="margin-top:4px">{sp("Ховер 0/0 мс (сразу), окно следует за мышью; фокус — сразу; Esc закрывает.", "Hover 0/0 ms (instant), window follows the mouse; focus — immediate; Esc hides.", wrap=470)}</div>
   </div>
 </div>
 <div class="panel" style="left:600px;top:98px;width:616px;height:250px">
   <span class="pt sm">{sp("TIP «?» · ПОДСКАЗКИ", "TIP «?» · HINTS")}{fx(" / TIP", "dim")}</span>
   <div class="cal-body">
     <div class="sm dim" style="margin-bottom:8px">{sp("Значок «?»: обводка 1 px dotted по высоте строки (22 px body / 18 px small), фон прозрачный, цвет знака и обводки = цвет текста (currentColor); глиф ? из атласа.", "Tip «?»: 1 px dotted border matching the line height (22 px body / 18 px small), transparent background, glyph and border in the current text color; ? from the atlas.", wrap=560)}</div>
     <div class="c-row" style="margin-bottom:8px">
       <span class="sm">{sp("Обычный", "Normal")}</span>{tip(tip_ru, tip_en, "demo-tip", small=True)}
       <span class="sm dim withtip">{sp("Тусклый", "Dim")}{tip(tip_ru, tip_en, small=True)}</span>
       <span class="sm amber withtip">{sp("Акцент", "Accent")}{tip(tip_ru, tip_en, small=True)}</span>
     </div>
     <div class="c-row" style="margin-bottom:8px">
       <span class="tip-focus">{sp("Фокус", "Focus", "sm")}{tip(tip_ru, tip_en, small=True)}</span>
       <span class="sm dim withtip">{sp("Недоступно", "Disabled")}{tip(tip_ru, tip_en, small=True)}</span>
     </div>
     <div class="sm dim">{sp("Фокус Tab/геймпад — тултип сразу; цвет = цвет текста: hi 17.13:1, dim 5.63:1, focus-fg 12.39:1.", "Tab/gamepad focus — tooltip immediately; color = text color: hi 17.13:1, dim 5.63:1, focus-fg 12.39:1.", wrap=560)}</div>
   </div>
 </div>
 <div class="panel" style="left:600px;top:364px;width:616px;height:264px">
   <span class="pt sm">{sp("TEXT BOX И МОДАЛКИ", "TEXT BOX AND MODALS")}{fx(" / RULES", "dim")}</span>
   <div class="cal-body">
     <div class="textbox mini" style="height:90px">
       <div class="tb-title sm">{sp("TEXT BOX", "TEXT BOX")}</div>
       <div class="scrollbox tb-box">
         <div class="scrollview"><div class="scrollinner" style="margin-top:-24px">{tb_rows}</div></div>
         <div class="vscroll"><div class="varr sm" data-text="↑"></div><div class="vtrack"><div class="vthumb" style="top:8px;height:20px"></div></div><div class="varr sm" data-text="↓"></div></div>
       </div>
     </div>
     <div class="sm" style="margin-top:8px">{sp("Модалка растёт по высоте; скролл в ней не нужен.", "A modal grows in height; no inner scroll needed.", wrap=560)}</div>
     <div class="sm" style="margin-top:4px">{sp("Много текста → отдельный TEXT BOX со скроллом.", "Lots of text → a separate TEXT BOX with scroll.", wrap=560)}</div>
     <div class="sm dim" style="margin-top:4px">{sp("В модалке — заголовок, 2–3 строки, кнопки.", "A modal holds a title, 2–3 lines, buttons.", wrap=560)}</div>
   </div>
 </div>
 {hintbar([("Tab", "фокус/тултип", "focus/tip"), ("↑↓", "список", "list"), ("Esc", "закрыть", "close")])}
</section>"""


# ---------------------------------------------------------------- PID_RATES
def screen_pid():
    def prow(axis, p, i, d, ff, sel=None):
        cells = []
        for idx, v in enumerate([p, i, d, ff]):
            if sel == idx:
                cells.append(f'<span class="pcell sel"><span data-text="{esc(str(v))}"></span></span>')
            else:
                cells.append(f'<span class="pcell"><span data-text="{esc(str(v))}"></span></span>')
        return f'<div class="ptable-row"><span class="pcell label">{fx(axis)}</span>{"".join(cells)}</div>'
    rows = (prow("ROLL", 45, 80, 30, 120, sel=0) + prow("PITCH", 47, 84, 34, 125) + prow("YAW", 45, 80, 0, 120))
    filters = [
        ("ГИРО LPF", "GYRO LPF", "250 Гц", "250 Hz"),
        ("D-TERM LPF", "D-TERM LPF", "120 Гц", "120 Hz"),
        ("DYNAMIC NOTCH", "DYNAMIC NOTCH", "ВКЛ", "ON"),
        ("RPM-ФИЛЬТР", "RPM FILTER", "ВКЛ", "ON"),
    ]
    fhtml = "".join(f'<div class="kv" style="height:26px"><span class="k sm">{sp(a, b)}</span><span class="v sm">{sp(c, d)}</span></div>' for a, b, c, d in filters)
    return f"""
<section class="screen" id="scr-PID_RATES">
 <div class="hdr">
   {sp("PID И РЕЙТЫ", "PID & RATES", "h1 b")}
   {sp("ПРОФИЛЬ 1 / 3", "PROFILE 1 / 3", "sub sm")}
   <span class="right sm"><span class="tag warn sm">{sp("POST-MVP · МАКЕТ", "POST-MVP · MOCKUP")}</span></span>
 </div>
 <div class="postmvp-banner sm">
   <span class="tag warn sm">{sp("POST-MVP", "POST-MVP")}</span>
   {sp("ДИЗАЙН-МАКЕТ, РЕАЛИЗАЦИЯ ПОСЛЕ MVP; ТРЕБУЕТ РАСШИРЕНИЯ ui_screen (ADR). В MVP НЕДОСТУПНО.", "DESIGN MOCKUP, IMPLEMENTED AFTER MVP; REQUIRES EXTENDING ui_screen (ADR). NOT AVAILABLE IN MVP.")}
 </div>
 <div class="panel pid-panel">
   <span class="pt sm">{sp("PID", "PID")}{fx(" / PID TUNING", "dim")}</span>
   <div class="pid-table">
      <div class="ptable-hdr"><span class="pcell label">{sp("ОСЬ", "AXIS")}</span><span class="pcell"><span data-text="P"></span></span><span class="pcell"><span data-text="I"></span></span><span class="pcell"><span data-text="D"></span></span><span class="pcell withtip"><span data-text="FF"></span>{tip("FF (feedforward) — упреждающая добавка к газу; в MVP недоступно, значения Betaflight 4.5.1.", "FF (feedforward) — proactive throttle term; not in MVP, values from Betaflight 4.5.1.")}</span></div>
     {rows}
   </div>
   <div class="pid-filters">
     <div class="sm cyan" style="margin-bottom:8px">{sp("ФИЛЬТРЫ", "FILTERS")}</div>
     {fhtml}
   </div>
   <div class="abs sm dim" style="left:24px;right:24px;bottom:56px">
     {sp("Значения — иллюстрация (5\" 6S); гейны — из профиля Betaflight.", "Values are illustrative (5\" 6S); gains come from the Betaflight profile.", wrap=700)}
   </div>
   <div class="foot sm">{sp("PID P/I/D/FF; фильтры гиро/D-term/notch/RPM. В MVP недоступно.", "PID P/I/D/FF; gyro/D-term/notch/RPM filters. Not available in MVP.", wrap=700)}</div>
 </div>
 <div class="panel rates-panel">
   <span class="pt sm">{sp("РЕЙТЫ", "RATES")}{fx(" / RATES", "dim")}</span>
   <div class="rates-body">
     <div class="seg"><span class="sg on sm" data-text="1"></span><span class="sg sm" data-text="2"></span><span class="sg sm" data-text="3"></span></div>
     <div style="height:12px"></div>
     <div class="rrow sel"><span class="sm">{sp("RC RATE", "RC RATE")}</span><span class="sm">{fx("← 1.00 →")}</span></div>
     <div class="rrow"><span class="sm">{sp("SUPER RATE", "SUPER RATE")}</span><span class="sm">{fx("← 0.70 →")}</span></div>
     <div class="rrow"><span class="sm">{sp("EXPO", "EXPO")}</span><span class="sm">{fx("← 0.20 →")}</span></div>
     <div style="height:12px"></div>
     <div class="sm cyan" style="margin-bottom:6px">{sp("THROTTLE CURVE", "THROTTLE CURVE")}</div>
     <div class="rrow"><span class="sm">{sp("MID", "MID")}</span><span class="sm">{fx("← 0.50 →")}</span></div>
     <div class="rrow"><span class="sm">{sp("EXPO", "EXPO")}</span><span class="sm">{fx("← 0.00 →")}</span></div>
     <div class="rrow" style="border-bottom:none"><span class="sm">{sp("ОСЬ", "AXIS")}</span><span class="sm">{sp("ROLL / PITCH / YAW", "ROLL / PITCH / YAW")}</span></div>
     <div class="sm dim" style="margin-top:14px">
       {sp("Rates и throttle — иллюстрация; Betaflight 4.5.1 defaults.", "Rates and throttle — illustrative; Betaflight 4.5.1 defaults.", wrap=330)}
     </div>
   </div>
   <div class="foot sm">{sp("Профили PID/рейтов 1–3. Не в MVP.", "PID/rate profiles 1–3. Not in MVP.")}</div>
 </div>
 {hintbar([("↑↓", "строка", "row"), ("←→", "значение", "value"), ("Q/E", "раздел", "section"), ("S", "применить", "apply"), ("Esc", "назад", "back")])}
</section>"""


# ---------------------------------------------------------------- GARAGE
def screen_garage():
    rows = [
        ("APEX 5\" TRUE X", "118 г · 30.5 мм · стек 20 мм · до 5.1\"", "118 g · 30.5 mm · stack 20 mm · up to 5.1\"", True),
        ("SOURCE ONE V5", "126 г · 30.5 мм · стек 20 мм · до 5.1\"", "126 g · 30.5 mm · stack 20 mm · up to 5.1\"", False),
        ("IFLIGHT XL5", "109 г · 30.5 мм · стек 25.5 мм · до 5.1\"", "109 g · 30.5 mm · stack 25.5 mm · up to 5.1\"", False),
    ]
    rhtml = ""
    for name, meta_ru, meta_en, foc in rows:
        rhtml += (f'<div class="grow-item{" focus" if foc else ""}"><span class="gcur" data-text="›"></span>'
                  f'<span class="b" data-text="{esc(name)}"></span>'
                  f'<span class="dim sm" style="margin-left:auto">{sp(meta_ru, meta_en)}</span></div>')
    kvs = [
        ("СБОРКА", "BUILD", '5" FREESTYLE', '5" FREESTYLE'),
        ("AUW", "AUW", "534.7 г", "534.7 g"),
        ("СУХАЯ МАССА", "DRY MASS", "329.7 г", "329.7 g"),
        ("ТЯГА (4)", "THRUST (4)", "6.03 кгс", "6.03 kgf"),
        ("T/W", "T/W", "11.3", "11.3"),
        ("ГАЗ ВИСЕНИЯ", "HOVER THR.", "30 %", "30 %"),
        ("ТОК ПИК", "PEAK CURRENT", "130 А", "130 A"),
        ("ВРЕМЯ (ВИС.)", "TIME (HOVER)", "8.8 мин", "8.8 min"),
        ("ВРЕМЯ (МИКС)", "TIME (MIXED)", "3.0 мин", "3.0 min"),
        ("ДИСК. НАГРУЗКА", "DISK LOADING", "1.01 г/см²", "1.01 g/cm²"),
    ]
    khtml = "".join(f'<div class="kv" style="height:29px"><span class="k sm">{sp(a, b)}</span><span class="v sm">{sp(c, d)}</span></div>' for a, b, c, d in kvs)
    tabs_html = []
    gtabs = [("РАМА", "FRAME"), ("МОТОРЫ", "MOTORS"), ("ПРОПЫ", "PROPS"), ("АКБ", "BATTERY"), ("ESC", "ESC"), ("КАМЕРА/VTX", "CAMERA/VTX")]
    for i, (ru, en) in enumerate(gtabs):
        tabs_html.append(f'<span class="tab sm{" on" if i == 0 else ""}">{sp(ru, en)}</span>')
    return f"""
<section class="screen" id="scr-GARAGE">
 <div class="hdr">
   {sp("ГАРАЖ", "GARAGE", "h1 b")}
   <div class="tabs">{''.join(tabs_html)}</div>
   <span class="right sm">{fx('5" FREESTYLE')}<span class="tag warn sm">{sp("POST-MVP", "POST-MVP")}</span></span>
 </div>
 <div class="postmvp-banner sm">
   <span class="tag warn sm">{sp("POST-MVP", "POST-MVP")}</span>
   {sp("ДИЗАЙН-МАКЕТ POST-MVP · 6 ВКЛАДОК (= UI_MAX_TABS) · СВОДКА — ПОСТОЯННАЯ ПАНЕЛЬ.", "POST-MVP MOCKUP · 6 TABS (= UI_MAX_TABS) · SUMMARY IS A PERMANENT PANEL.")}
 </div>
 <div class="panel garage-list">
   <span class="pt sm">{sp("РАМА", "FRAME")}{fx(" / FRAME", "dim")}</span>
   <div class="garage-rows">{rhtml}</div>
   <div class="garage-detail sm">
     <div>{sp("КРЕПЁЖ 30.5×30.5 мм · СТЕК 20 мм · МАКС. ПРОП 5.1\"", "MOUNT 30.5×30.5 mm · STACK 20 mm · MAX PROP 5.1\"")}</div>
     <div style="margin-top:6px">{sp("Значения каталога — иллюстрация для вёрстки; реальные — из ui_parts_catalog.", "Catalog values are illustrative for layout; real ones come from ui_parts_catalog.", wrap=700)}</div>
   </div>
   <div class="foot sm">{sp("↑↓ деталь · ←→ выбрать · Enter применить · F летать · S сохранить", "↑↓ part · ←→ select · Enter apply · F fly · S save")}</div>
 </div>
 <div class="panel garage-summary">
   <span class="pt sm">{sp("СВОДКА", "SUMMARY")}{fx(" / SUMMARY", "dim")}</span>
   <div class="garage-sum-body">
     {khtml}
     <div class="kv" style="height:29px"><span class="k sm">{sp("СТАТУС", "STATUS")}</span><span class="v sm ok">{sp("К ПОЛЁТУ ГОТОВ", "READY TO FLY")}</span></div>
   </div>
   <div class="garage-warn sm">
     <div>{sp("! C-RATE: ПИК 130 А > 80 %", "! C-RATE: PEAK 130 A > 80 %")}</div>
     <div>{sp("! МОТОР: 784 ВТ > 700 ВТ", "! MOTOR: 784 W > 700 W")}</div>
   </div>
   <div class="foot sm">{sp("Сводка — постоянная панель (не вкладка).", "Summary is a permanent panel (not a tab).", wrap=330)}</div>
 </div>
 {hintbar([("Q/E", "вкладка", "tab"), ("↑↓", "деталь", "part"), ("←→", "выбор", "select"), ("F", "летать", "fly"), ("S", "сохранить", "save"), ("Esc", "назад", "back")])}
</section>"""


# ---------------------------------------------------------------- BOOT
def screen_boot():
    return f"""
<section class="screen" id="scr-BOOT">
 <div class="scanline-top"></div>
 {corners()}
 <div class="panel boot-panel">
   <span class="pt sm">{sp("ЗАГРУЗКА УРОВНЯ", "LOADING LEVEL")}{fx(" / LOADING", "dim")}</span>
   <div class="boot-body">
     <div class="bigline b" data-text="FUCKPV // FPV SIM"></div>
     <div class="sm" style="margin-top:4px" data-text='RACE_RING · 5" FREESTYLE'></div>
     <div class="progress"><div class="fill" style="width:64%"></div></div>
     <div class="row" style="margin-top:10px">{sp("ЗАГРУЗКА ГЕОМЕТРИИ И ФИЗИКИ… 64 %", "LOADING GEOMETRY AND PHYSICS… 64 %", "sm")}<span style="margin-left:auto" class="sm dim">{sp("Esc — отмена", "Esc — cancel")}</span></div>
     <div class="sm dim" style="margin-top:12px">{sp("Подготовка OSD и видеотракта…", "Preparing OSD and video link…")}</div>
     <div class="sm dim" style="margin-top:14px">{sp("Переходный экран: показ до готовности cp_world/fc_ctx; анимация — шагами по тику (UI_CFG_NO_ANIM отключает).", "Transition screen: shown until cp_world/fc_ctx are ready; animation is tick-stepped (UI_CFG_NO_ANIM disables it).", wrap=540)}</div>
   </div>
 </div>
 {hintbar([("Esc", "отмена", "cancel"), ("F3", "статистика", "stats")])}
</section>"""


# ---------------------------------------------------------------- COMPONENTS
def comp_card(pos, title_ru, title_en, body, extra_cls=""):
    return (f'<div class="c-card {extra_cls}" style="{pos}">'
            f'<div class="c-h sm">{sp(title_ru, title_en)}</div>{body}</div>')


def comp_title(idx):
    return (f'<div class="comp-title"><span class="b" data-ru="ЭЛЕМЕНТЫ / COMPONENTS · ЧАСТЬ {idx}/3" '
            f'data-en="ELEMENTS / COMPONENTS · PART {idx}/3"></span>'
            f'<span class="sub sm" data-ru="ВСЕ ТЕКСТЫ — АТЛАС IBM PLEX SANS 8–48 px AA · ХОЛСТ 1280×720 · ПОЛЯ 64×36" '
            f'data-en="ALL TEXT FROM IBM PLEX SANS ATLAS 8–48 px AA · 1280×720 CANVAS · 64×36 MARGINS"></span>'
            f'<span class="right sm" data-text="night-crt-osd"></span></div>')


def screen_comp1():
    c1 = comp_card(
        "left:64px;top:84px;width:368px;height:184px", "9-SLICE ПАНЕЛИ / PANELS", "9-SLICE PANELS",
        '<div class="c-panel-demo" style="height:52px"><span class="pt sm">' + fx("WINDOW / 9-SLICE") + '</span>'
        '<span class="inner-note sm">' + fx("32×32 · inset 8 · NEAREST") + '</span></div>'
        '<div class="c-well sm" style="margin-top:6px;height:28px">' + sp("WELL · вдавленное поле", "WELL · inset field") + '</div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("9 квадов на панель; углы 8×8 не тянутся.", "9 quads per panel; 8×8 corners do not stretch.", wrap=320) + '</div>')
    c2 = comp_card(
        "left:456px;top:84px;width:368px;height:184px", "КНОПКИ / BUTTONS", "BUTTONS",
        '<div class="c-row" style="margin-bottom:10px;gap:4px"><div class="btn" style="flex:0 0 108px">' + sp("ОТМЕНА", "CANCEL") + '</div>'
        '<div class="btn focus" style="flex:0 0 108px">' + sp("ПРИМЕНИТЬ", "APPLY", "b") + '</div>'
        '<div class="btn disabled" style="flex:0 0 108px">' + sp("НЕДОСТУПНО", "DISABLED") + '</div></div>'
        '<div class="c-row" style="margin-bottom:8px"><span class="tag sm">' + sp("НОРМА", "NORMAL") + '</span><span class="tag sm amber">' + sp("ФОКУС", "FOCUS") + '</span>'
        '<span class="tag sm dim">' + sp("DISABLED", "DISABLED") + '</span></div>'
        '<div class="sm dim">' + sp("Высота 42 px; фокус = инверсия + рамка.", "Height 42 px; focus = inversion + border.", wrap=320) + '</div>')
    c3 = comp_card(
        "left:848px;top:84px;width:368px;height:184px", "ПЕРЕКЛЮЧАТЕЛЬ ← ЗНАЧЕНИЕ →", "SELECTOR ← VALUE →",
        '<div class="sel-strip" style="margin-bottom:5px"><span class="sm">' + sp("Язык", "Language") + '</span><span class="arr sm" data-text="←"></span><span class="sm" data-text="RU"></span><span class="arr sm" data-text="→"></span></div>'
        '<div class="sel-strip focus" style="margin-bottom:5px"><span class="sm">' + sp("Язык", "Language") + '</span><span class="sm arr" data-text="←"></span><span class="sm b" data-text="RU"></span><span class="sm arr" data-text="→"></span></div>'
        '<div class="sel-strip disabled" style="margin-bottom:5px"><span class="sm">' + sp("Мощность VTX", "VTX power") + '</span><span class="sm arr" data-text="←"></span><span class="sm" data-text="500 мВт"></span><span class="sm arr" data-text="→"></span></div>'
        '<div class="sel-strip"><span class="sm">' + sp("Профиль камеры", "Camera profile") + '</span><span class="sm arr" data-text="←"></span><span class="sm" data-text="P1"></span><span class="sm arr" data-text="→"></span></div>')
    c4 = comp_card(
        "left:64px;top:276px;width:368px;height:168px", "ФЛАЖКИ / РАДИО / ПЕРЕКЛЮЧАТЕЛИ", "CHECKBOX / RADIO / TOGGLES",
        '<div class="c-row" style="margin-bottom:8px"><span class="check on"></span><span class="sm">' + sp("ПОДСКАЗКИ ВКЛ", "HINTS ON") + '</span>'
        '<span class="check"></span><span class="sm">' + sp("FPS ВЫКЛ", "FPS OFF") + '</span></div>'
        '<div class="c-row" style="margin-bottom:8px"><span class="radio on"></span><span class="sm">' + sp("ВЫБРАНО", "SELECTED") + '</span>'
        '<span class="radio"></span><span class="sm">' + sp("НЕТ", "OFF") + '</span></div>'
        '<div class="c-row" style="margin-bottom:8px"><span class="toggle on"><span class="knob"></span></span><span class="sm">' + sp("ВКЛ", "ON") + '</span>'
        '<span class="toggle"><span class="knob"></span></span><span class="sm">' + sp("ВЫКЛ", "OFF") + '</span>'
        '<span class="toggle on focus"><span class="knob"></span></span><span class="sm">' + sp("ФОКУС", "FOCUS") + '</span></div>'
        '<div class="c-row"><span class="tab sm on">' + sp("ВКЛАДКА", "TAB") + '</span><span class="tab sm">' + sp("ДРУГАЯ", "OTHER") + '</span></div>')
    c5 = comp_card(
        "left:456px;top:276px;width:368px;height:168px", "СПИСОК / СТРОКИ", "LIST / ROWS",
        '<div class="mini-row" style="height:24px"><span class="sm">' + sp("ОБЫЧНАЯ СТРОКА", "NORMAL ROW") + '</span></div>'
        '<div class="mini-row focus" style="height:24px"><span class="sm b">' + fx("› ") + sp("ФОКУС (ИНВЕРСИЯ)", "FOCUS (INVERSE)") + '</span></div>'
        '<div class="mini-row" style="height:24px"><span class="sm amber">' + sp("ВЫБРАНО (SELECTED)", "SELECTED") + '</span><span class="sm amber" style="margin-left:auto">' + sp("ВЫБРАНО", "SELECTED") + '</span></div>'
        '<div class="mini-row disabled" style="height:24px"><span class="sm">' + sp("НЕДОСТУПНО · POST-MVP", "DISABLED · POST-MVP") + '</span></div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("Disabled пропускается фокусом.", "Disabled is skipped by focus.") + '</div>')
    c6 = comp_card(
        "left:848px;top:276px;width:368px;height:168px", "ПОЛЯ / СТЕППЕРЫ", "FIELDS / STEPPERS",
        '<div class="c-row" style="margin-bottom:8px"><span class="key sm" data-text="−"></span><span class="c-well sm" style="flex:1;justify-content:center;height:28px">' + sp("400 мс", "400 ms") + '</span><span class="key sm" data-text="+"></span></div>'
        '<div class="c-well sm" style="border-color:var(--amber);justify-content:space-between;margin-bottom:8px;height:28px"><span>' + sp("Мёртвая зона", "Deadzone") + '</span><span>' + fx("← 15 % →") + '</span></div>'
        '<div class="sm dim">' + sp("Поля: квады + ←→; шаг 100 мс.", "Fields: quads + ←→; step 100 ms.") + '</div>')
    c7 = comp_card(
        "left:64px;top:452px;width:368px;height:176px", "СЛАЙДЕРЫ / ПРОГРЕСС", "SLIDERS / PROGRESS",
        '<div class="c-row" style="margin-bottom:10px"><span class="sm" style="width:72px">' + sp("МАСШТАБ", "SCALE") + '</span><div class="slider" style="flex:1"><div class="s-fill" style="width:60%"></div><div class="s-pos" style="left:58%"></div></div><span class="sm" data-text="75"></span></div>'
        '<div class="c-row" style="margin-bottom:12px"><span class="sm" style="width:72px">' + sp("ПРОЗРАЧ.", "OPACITY") + '</span><div class="slider" style="flex:1"><div class="s-fill" style="width:80%"></div><div class="s-pos" style="left:78%"></div></div><span class="sm" data-text="80"></span></div>'
        '<div class="bar" style="margin-bottom:6px"><div class="b-fill" style="width:64%"></div></div>'
        '<div class="sm dim">' + sp("Прогресс загрузки 64 % (8 сегментов).", "Loading progress 64 % (8 segments).") + '</div>')
    c8 = comp_card(
        "left:456px;top:452px;width:368px;height:176px", "ФОКУС / КУРСОР / ПОДСКАЗКИ", "FOCUS / CURSOR / HINTS",
        '<div class="c-row" style="margin-bottom:8px"><span class="sm ok">' + fx("›") + '</span><span class="sm">' + sp("маркер фокуса", "focus marker") + '</span>'
        '<span class="sm amber">' + fx("_") + '</span><span class="sm">' + sp("каретка 500 мс", "caret 500 ms") + '</span></div>'
        '<div class="c-row" style="margin-bottom:10px"><span class="key sm" data-text="Enter"></span><span class="sm">' + sp("выбрать", "select") + '</span>'
        '<span class="key sm" data-text="Esc"></span><span class="sm">' + sp("назад", "back") + '</span>'
        '<span class="key sm" data-text="Q/E"></span><span class="sm">' + sp("вкладка", "tab") + '</span></div>'
        '<div class="hintbar" style="position:relative;left:0;top:0;width:344px;height:34px;gap:12px"><span class="hk"><span class="key sm" data-text="↑↓"></span><span class="sm">' + sp("выбор", "select") + '</span></span><span class="hk"><span class="key sm" data-text="F3"></span><span class="sm">' + sp("статистика", "stats") + '</span></span></div>')
    c9 = comp_card(
        "left:848px;top:452px;width:368px;height:176px", "МОДАЛКА / TOAST / БАННЕР", "MODAL / TOAST / BANNER",
        '<div class="c-panel-demo" style="height:62px;border-color:var(--amber)"><span class="pt" style="top:2px;color:var(--amber)">' + sp("ВЫЙТИ В МЕНЮ?", "EXIT TO MENU?", "b") + '</span>'
        '<div class="c-row" style="position:absolute;left:10px;right:10px;bottom:4px;gap:8px"><div class="btn focus mini" style="flex:1">' + sp("ОТМЕНА", "CANCEL") + '</div><div class="btn mini" style="flex:1">' + sp("ВЫЙТИ", "EXIT") + '</div></div></div>'
        '<div class="c-well sm" style="margin-top:4px;height:24px;border-color:var(--ok);color:var(--ok)">' + sp("✓ СОХРАНЕНО", "✓ SAVED") + '</div>'
        '<div class="c-well sm" style="margin-top:4px;height:24px;border-color:var(--err);color:var(--err)">' + sp("! ОШИБКА: ПРЕСЕТ НЕ НАЙДЕН", "! ERROR: PRESET NOT FOUND") + '</div>')
    return f"""
<section class="screen" id="scr-COMP_1">
 {comp_title(1)}
 {c1}{c2}{c3}{c4}{c5}{c6}{c7}{c8}{c9}
 {hintbar([(None, "КАРТОЧКИ: панели, кнопки, переключатели, флажки, списки, поля, слайдеры, фокус, модалка", "CARDS: panels, buttons, selectors, toggles, lists, fields, sliders, focus, modal")])}
</section>"""


def screen_comp2(variant):
    pal = PALETTES[variant["id"]]
    c1 = comp_card(
        "left:64px;top:84px;width:368px;height:184px", "БЕЙДЖИ / СТАТУСЫ", "BADGES / STATUSES",
        '<div class="c-row" style="margin-bottom:8px"><span class="badge ok sm">' + sp("ГОТОВ", "READY") + '</span>'
        '<span class="badge amber sm">' + sp("ВЫБРАНО", "SELECTED") + '</span>'
        '<span class="badge warn sm">' + sp("ВНИМАНИЕ", "WARN") + '</span></div>'
        '<div class="c-row" style="margin-bottom:8px"><span class="badge err sm">' + sp("ОШИБКА", "ERROR") + '</span>'
        '<span class="badge sm">' + sp("POST-MVP", "POST-MVP") + '</span>'
        '<span class="badge cyan sm">' + sp("НОВОЕ", "NEW") + '</span></div>'
        '<div class="c-row" style="margin-bottom:8px"><span class="dot"></span><span class="dot amber"></span><span class="dot warn"></span><span class="dot err"></span><span class="dot dim"></span></div>'
        '<div class="sm dim">' + sp("Статус = текст + цвет + форма.", "Status = text + color + shape.") + '</div>')
    c2 = comp_card(
        "left:456px;top:84px;width:368px;height:184px", "БАННЕРЫ / TOAST / CMS", "BANNERS / TOAST / CMS",
        '<div class="c-well sm" style="border-color:var(--ok);color:var(--ok);margin-bottom:6px;height:26px">' + sp("✓ НАСТРОЙКИ СОХРАНЕНЫ", "✓ SETTINGS SAVED") + '</div>'
        '<div class="c-well sm" style="border-color:var(--err);color:var(--err);margin-bottom:6px;height:26px;justify-content:space-between"><span>' + sp("! CMS НЕ ОТВЕЧАЕТ", "! CMS NOT RESPONDING") + '</span><span data-text="[OK]"></span></div>'
        '<div class="c-well sm" style="border-color:var(--warn);color:var(--warn);height:26px">' + sp("CMS: СТИКИ У FC", "CMS: STICKS → FC") + '</div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("Тост 3 с · баннер CMS 250 мс.", "Toast 3 s · CMS banner 250 ms.") + '</div>')
    c3 = comp_card(
        "left:848px;top:84px;width:368px;height:184px", "СКРОЛЛБАР / ПРОКРУТКА", "SCROLLBAR / SCROLLING",
        '<div class="c-row" style="gap:8px"><div style="flex:1"><div class="mini-row focus" style="height:24px"><span class="sm">' + sp("СТРОКА 01", "ROW 01") + '</span></div>'
        '<div class="mini-row" style="height:24px"><span class="sm">' + sp("СТРОКА 02", "ROW 02") + '</span></div>'
        '<div class="mini-row" style="height:24px"><span class="sm">' + sp("СТРОКА 03", "ROW 03") + '</span></div>'
        '<div class="mini-row" style="height:24px"><span class="sm">' + sp("СТРОКА 04", "ROW 04") + '</span></div></div>'
        '<div style="width:12px;height:96px;border:1px solid var(--line2);background:var(--bg2);position:relative"><div style="position:absolute;left:1px;right:1px;top:12px;height:28px;background:var(--ok)"></div><span class="sm" style="position:absolute;left:1px;top:-2px;color:var(--dim)" data-text="↑"></span><span class="sm" style="position:absolute;left:1px;bottom:-2px;color:var(--dim)" data-text="↓"></span></div></div>'
        '<div class="sm dim" style="margin-top:6px">' + sp("Колесо — строка; PgUp/PgDn — экран.", "Wheel — row; PgUp/PgDn — page.") + '</div>')
    c4 = comp_card(
        "left:64px;top:276px;width:368px;height:168px", "КЛЮЧ-ЗНАЧЕНИЕ / РАЗДЕЛИТЕЛИ", "KEY-VALUE / SEPARATORS",
        '<div class="kv" style="height:22px"><span class="k sm">' + sp("AUW", "AUW") + '</span><span class="v sm">' + sp("600 г", "600 g") + '</span></div>'
        '<div class="kv" style="height:22px"><span class="k sm">' + sp("T/W", "T/W") + '</span><span class="v sm" data-text="9.3"></span></div>'
        '<div class="kv" style="height:22px"><span class="k sm">' + sp("ВРЕМЯ (МИКС)", "TIME (MIXED)") + '</span><span class="v sm">' + sp("~3.0 мин", "~3.0 min") + '</span></div>'
        '<div class="kv" style="border-bottom:none;height:22px"><span class="k sm">' + sp("РАЗДЕЛИТЕЛЬ", "SEPARATOR") + '</span><span class="v sm">' + sp("1 px / 2 px", "1 px / 2 px") + '</span></div>'
        '<div style="border-top:2px solid var(--line2);margin-top:4px;padding-top:4px" class="sm dim">' + sp("Пунктир — строки; 2 px — фокус.", "Dotted — rows; 2 px — focus.") + '</div>')
    c5 = comp_card(
        "left:456px;top:276px;width:368px;height:168px", "ИКОНКИ / ГЛИФЫ", "ICONS / GLYPHS",
        '<div class="c-row" style="margin-bottom:10px"><span class="icon-box ok sm" data-text="✓"></span><span class="icon-box err sm" data-text="×"></span>'
        '<span class="icon-box sm" data-text="←"></span><span class="icon-box sm" data-text="→"></span>'
        '<span class="icon-box sm" data-text="↑"></span><span class="icon-box sm" data-text="↓"></span>'
        '<span class="icon-box sm" data-text="№"></span><span class="icon-box sm" data-text="°"></span></div>'
        '<div class="sm">' + sp("Глифы атласа: ✓ × ← → ↑ ↓ № °", "Atlas glyphs: ✓ × ← → ↑ ↓ № °") + '</div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("ui_icons 16×16 — отдельный атлас.", "ui_icons 16×16 — separate atlas.", wrap=330) + '</div>')
    c6 = comp_card(
        "left:848px;top:276px;width:368px;height:168px", "HUD-ПЛАШКИ / OSD 30×16", "HUD PLATES / OSD 30×16",
        '<div class="scene-mini" style="height:80px"><div class="horizon" style="top:44px"></div><div class="gate" style="top:22px;left:150px"></div>'
        '<div class="hudplate sm" style="position:absolute;left:8px;top:8px"><span class="dot"></span><span>' + fx("RACE_RING") + '</span></div>'
        '<div class="hudplate sm" style="position:absolute;right:8px;top:8px" data-text="FPS 60"></div>'
        '<div class="sm" style="position:absolute;left:8px;bottom:6px;color:#e8f4ef" data-text="LQ 98  ALT 12"></div>'
        '<div class="sm" style="position:absolute;right:8px;bottom:6px;color:#e8f4ef" data-text="21.2V  47%"></div></div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("HUD — ui_layer; OSD — RR_FLAG_OSD.", "HUD — ui_layer; OSD — RR_FLAG_OSD.") + '</div>')
    c7 = comp_card(
        "left:64px;top:452px;width:368px;height:176px", "ТИПОГРАФИКА 16 / 12 AA", "TYPOGRAPHY 16 / 12 AA",
        '<div class="typo-line"><span class="typo-box">' + sp("АБВГДЕЁЖЗИЙ 0123456789", "ABCDEFGHIJ 0123456789") + '</span></div>'
        '<div class="typo-line"><span class="typo-box sm">' + sp("абвгдеёжзий · 16 px / 12 px · AA 8–24", "abcdefghij · 16 px / 12 px · AA 8–24") + '</span></div>'
        '<div class="typo-line"><span class="typo-box"><span class="b">' + sp("ЖИРНЫЙ = ДВОЙНОЙ ЭМИТ +1 px", "BOLD = DOUBLE EMIT +1 px") + '</span></span></div>'
        '<div class="sm dim">' + sp("R8 AA · хинтинг · 9 strikes 8–48 px", "R8 AA · hinting · 9 strikes 8–48 px") + '</div>'
        '<div class="sm dim">' + sp("роли: H1 · body 16 · small 12 · plate", "roles: H1 · body 16 · small 12 · plate") + '</div>')
    c8 = comp_card(
        "left:456px;top:452px;width:368px;height:176px", "ПАЛИТРА", "PALETTE",
        '<div class="swatch sm"><span class="sq" style="background:var(--bg)"></span>' + fx("bg " + pal["bg"]) +
        '<span class="sq" style="background:var(--panel)"></span>' + fx("panel " + pal["panel"]) + '</div>'
        '<div class="swatch sm"><span class="sq" style="background:var(--line2)"></span>' + fx("line2 " + pal["line2"]) +
        '<span class="sq" style="background:var(--hi)"></span>' + fx("hi " + pal["hi"]) + '</div>'
        '<div class="swatch sm"><span class="sq" style="background:var(--amber)"></span>' + fx("amber " + pal["amber"]) +
        '<span class="sq" style="background:var(--ok)"></span>' + fx("ok " + pal["ok"]) + '</div>'
        '<div class="swatch sm"><span class="sq" style="background:var(--cyan)"></span>' + fx("cyan " + pal["cyan"]) +
        '<span class="sq" style="background:var(--err)"></span>' + fx("err " + pal["err"]) + '</div>')
    c9 = comp_card(
        "left:848px;top:452px;width:368px;height:176px", "SAFE AREA 64×36 / СЕТКА", "SAFE AREA 64×36 / GRID",
        '<div class="safe-mini" style="height:74px"><div class="safe-area"></div><span class="sm" style="position:absolute;left:22px;top:18px;color:var(--cyan)">' + sp("БЕЗОПАСНАЯ ЗОНА 1152×648", "SAFE AREA 1152×648") + '</span>'
        '<span class="sm dim" style="position:absolute;left:22px;bottom:14px">' + sp("поля 64×36 = 5 %", "margins 64×36 = 5 %") + '</span></div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("Масштаб 0.5× / 1× / 1.5×; NEAREST.", "Scale 0.5× / 1× / 1.5×; NEAREST.") + '</div>')
    return f"""
<section class="screen" id="scr-COMP_2">
 {comp_title(2)}
 {c1}{c2}{c3}{c4}{c5}{c6}{c7}{c8}{c9}
 {hintbar([(None, "КАРТОЧКИ: статусы, баннеры, скроллбар, таблица, иконки, HUD/OSD, типографика, палитра, safe area", "CARDS: statuses, banners, scrollbar, table, icons, HUD/OSD, typography, palette, safe area")])}
</section>"""


def screen_comp3():
    steps = ""
    for st, mark, ru, en, meta in (("done", "✓", "Центр", "Center", "OK"),
                                  ("cur", ">", "Края", "Extremes", "3/6"),
                                  ("todo", "·", "Газ", "Throttle", "0")):
        steps += (f'<div class="step {st}" style="height:24px"><span class="snum sm" data-text="{mark}"></span>'
                  f'<span class="stitle sm">{sp(ru, en)}</span><span class="smeta sm" data-text="{meta}"></span></div>')
    c1 = comp_card(
        "left:64px;top:84px;width:368px;height:184px", "КАЛИБРОВКА: ШАГИ / ПРОГРЕСС", "CALIBRATION: STEPS / PROGRESS",
        steps +
        '<div class="mini-progress" style="margin-top:8px"><div class="fill" style="width:50%"></div></div>'
        '<div class="sm dim" style="margin-top:4px">' + sp("Шаг 3/6 · таймаут 20 с · Esc — отмена", "Step 3/6 · 20 s timeout · Esc cancels") + '</div>')
    c2 = comp_card(
        "left:456px;top:84px;width:368px;height:184px", "ИНДИКАТОР СТИКА · MODE 2", "STICK INDICATOR · MODE 2",
        '<div class="sticks-pair sticks-wide">'
        '<div class="stickwrap"><div class="sticklbl sm">' + sp("ГАЗ 47 % · РЫСК 0", "THR 47 % · YAW 0") + '</div>' + stickbox("thr", 50, 53, True, ticks=True) + '<div class="stickst sm">' + sp("ЦЕНТР ПО РЫСК", "YAW CENTER") + '</div></div>'
        '<div class="stickwrap"><div class="sticklbl sm">' + sp("КРЕН / ТАНГАЖ", "ROLL / PITCH") + '</div>' + stickbox("center", 62, 38, True) + '<div class="stickst sm">' + sp("DEADZONE 15 %", "DEADZONE 15 %") + '</div></div>'
        '</div>')
    c3 = comp_card(
        "left:848px;top:84px;width:368px;height:184px", "СТИКИ В ПОЛЁТЕ · ARM / DISARM", "FLIGHT STICKS · ARM / DISARM",
        '<div class="sticks-pair" style="gap:8px">'
        '<div class="stickwrap"><div class="sticklbl sm" data-text="M2 ARM"></div>' + stickbox("thr", 50, 53, True, ticks=True) + '<div class="stickst sm" data-text="ARMED"></div></div>'
        '<div class="stickwrap disarm"><div class="sticklbl sm" data-text="M2 OFF"></div>' + stickbox("thr", 50, 100, False, ticks=True) + '<div class="stickst sm" data-text="DISARMED"></div></div>'
        '<div class="stickwrap"><div class="sticklbl sm" data-text="M1 ARM"></div>' + stickbox("center", 38, 62, True) + '<div class="stickst sm" data-text="ARMED"></div></div>'
        '</div>')
    c4 = comp_card(
        "left:64px;top:276px;width:368px;height:168px", "КАНАЛ КАЛИБРОВКИ", "CALIBRATION CHANNEL",
        '<div class="calchan"><span class="cname sm" data-text="ROLL"></span><div class="calbar"><span class="cap" style="left:4%;right:4%"></span><span class="zeroline"></span><span class="live" style="left:82%"></span></div><span class="cval sm" data-text="1503"></span></div>'
        '<div class="calchan"><span class="cname sm" data-text="THR"></span><div class="calbar"><span class="cap" style="left:4%;right:4%"></span><span class="live" style="left:92%"></span></div><span class="cval sm" data-text="1992"></span></div>'
        '<div class="sm dim" style="margin-top:8px">' + sp("MIN / CENTER / MAX; live-маркер янтарный.", "MIN / CENTER / MAX; amber live marker.", wrap=320) + '</div>')
    c5 = comp_card(
        "left:456px;top:276px;width:368px;height:168px", "АВТООПРЕДЕЛЕНИЕ ТУМБЛЕРА", "SWITCH AUTO-DETECT",
        '<div class="detectbox" style="padding:8px 10px"><div class="dtitle sm">' + sp("НАЖМИТЕ ПЕРЕКЛЮЧАТЕЛЬ", "FLIP THE SWITCH") + '</div>'
        '<div class="sm">' + sp("Канал и направление — по фронту.", "Channel and direction on edge.") + '</div>'
        '<div class="mini-progress" style="margin-top:6px"><div class="fill" style="width:40%;background:var(--amber)"></div></div>'
        '<div class="sm dim" style="margin-top:4px">' + sp("ОЖИДАНИЕ 4 с / 10 с", "WAITING 4 s / 10 s") + '</div></div>')
    c6 = comp_card(
        "left:848px;top:276px;width:368px;height:168px", "ПРИВЯЗКИ: СТРОКИ И СТАТУСЫ", "BINDING ROWS / STATES",
        '<div class="bind-mini">'
        '<div class="brow focus" style="height:28px"><span class="bfn sm" data-text="ARM"></span><span class="bch sm" data-text="AUX 1"></span><span class="brng sm" data-text="1700–2100"></span><span class="tag ok sm btag" data-text="MVP"></span></div>'
        '<div class="brow" style="height:28px"><span class="bfn sm" data-text="FLIP / TURTLE"></span><span class="bch sm" data-text="AUX 4"></span><span class="brng sm" data-text="1700–2100"></span><span class="tag warn sm btag" data-text="POST-MVP"></span></div>'
        '<div class="brow" style="height:28px"><span class="bfn sm">' + sp("КОНФЛИКТ AUX 1", "AUX 1 CONFLICT") + '</span><span class="bch sm" data-text="AUX 1"></span><span class="brng sm" data-text="—"></span><span class="tag err sm btag">' + sp("ЗАНЯТ", "BUSY") + '</span></div>'
        '</div>'
        '<div class="sm dim" style="margin-top:6px">' + sp("Занятый канал → замена.", "Busy channel → replace.") + '</div>')
    c7 = comp_card(
        "left:64px;top:452px;width:368px;height:176px", "СКРОЛЛБАР: СОСТОЯНИЯ", "SCROLLBAR: STATES",
        '<div style="display:flex;gap:12px">'
        + ''.join(f'<div style="width:66px"><div class="sbar-sample {cls}" style="height:64px"><div class="vtrack"></div><div class="vthumb" style="top:8px;height:22px"></div></div><div class="sm dim" style="margin-top:4px">{sp(ru, en)}</div></div>'
                  for cls, ru, en in (("", "ОБЫЧН.", "IDLE"), ("hover", "НАВЕД.", "HOVER"), ("active", "АКТИВ.", "ACTIVE"), ("disabled", "ОТКЛ.", "DISABLED")))
        + '</div>'
        '<div class="sm dim" style="margin-top:6px">' + sp("Трек 16 px; ползунок ≥ 24 px.", "Track 16 px; thumb ≥ 24 px.") + '</div>')
    mini_rows = ""
    for i, name in enumerate(['3" CINEWHOOP', '5" FREESTYLE', '7" LONG-RANGE', "APEX 5", "SOURCE ONE V5", "IFLIGHT XL5"]):
        mini_rows += f'<div class="mini-row{" focus" if i == 1 else ""}" style="height:24px"><span class="sm">{fx(name)}</span></div>'
    c8 = comp_card(
        "left:456px;top:452px;width:368px;height:176px", "СКРОЛЛБАР: ПЕРЕПОЛНЕНИЕ", "SCROLLBAR: OVERFLOW",
        '<div class="scrollbox" style="height:78px;border:1px solid var(--line);background:var(--bg2)">'
        '<div class="scrollview">' + f'<div class="scrollinner" style="margin-top:-24px">{mini_rows}</div>' + '</div>'
        '<div class="vscroll"><div class="varr sm" data-text="↑"></div><div class="vtrack"><div class="vthumb active" style="top:8px;height:24px"></div></div><div class="varr sm" data-text="↓"></div></div>'
        '</div>'
        '<div class="sm dim" style="margin-top:6px">' + sp("6 строк в окне 78 px: полоса видна, фокус не теряется.", "6 rows in a 78 px window: bar visible, focus stays.", wrap=330) + '</div>')
    c9 = comp_card(
        "left:848px;top:452px;width:368px;height:176px", "ТАБЛИЦА PID: ЛЕВАЯ СЕТКА", "PID TABLE: LEFT GRID",
        '<div class="pt-mini pid-table" style="position:relative;left:0;top:0;right:auto">'
        '<div class="ptable-hdr"><span class="pcell label">' + sp("ОСЬ", "AXIS") + '</span><span class="pcell"><span data-text="P"></span></span><span class="pcell"><span data-text="I"></span></span><span class="pcell"><span data-text="D"></span></span><span class="pcell"><span data-text="FF"></span></span></div>'
        '<div class="ptable-row"><span class="pcell label" data-text="ROLL"></span><span class="pcell sel"><span data-text="45"></span></span><span class="pcell"><span data-text="80"></span></span><span class="pcell"><span data-text="30"></span></span><span class="pcell"><span data-text="120"></span></span></div>'
        '<div class="ptable-row"><span class="pcell label" data-text="PITCH"></span><span class="pcell"><span data-text="47"></span></span><span class="pcell"><span data-text="84"></span></span><span class="pcell"><span data-text="34"></span></span><span class="pcell"><span data-text="125"></span></span></div>'
        '</div>'
        '<div class="sm dim" style="margin-top:6px">' + sp("Слева; границы — тот же пунктир.", "Left-aligned; same dotted borders.") + '</div>')
    return f"""
<section class="screen" id="scr-COMP_3">
 {comp_title(3)}
 {c1}{c2}{c3}{c4}{c5}{c6}{c7}{c8}{c9}
 {hintbar([(None, "КАРТОЧКИ: калибровка, стики, каналы, автоопределение, привязки, скроллбары, PID-таблица", "CARDS: calibration, sticks, channels, auto-detect, bindings, scrollbars, PID table")])}
</section>"""


PALETTES = {
    "fosfor": {"bg": "#050A0C", "panel": "#0C1B1F", "line2": "#2B6A6E", "hi": "#D8F4EC", "amber": "#FFC24D", "ok": "#35E29A", "cyan": "#4BE0FF", "err": "#FF5A36"},
}


def all_screens(variant):
    parts = [
        screen_main(), screen_levels(), screen_flight(), screen_pause(), screen_modals(),
        screen_settings_ui(), screen_settings_gfx(), screen_settings_input(),
        screen_calibration(), screen_bindings(), screen_scrollbars(), screen_tips(),
        screen_settings_drone(), screen_settings_a11y(), screen_settings_sys(),
        screen_pid(), screen_garage(), screen_boot(),
    ]
    return "\n".join(parts)


def topbar(variant):
    links = []
    for sid, _, short in SCREENS:
        links.append(f'<button data-mock-screen="{sid}"><span data-text="{esc(short)}"></span></button>')
    return f"""<header class="topbar">
 <a class="tb-link" href="../../index.html" data-ru="← ГАЛЕРЕЯ" data-en="← GALLERY"></a>
 <a class="tb-link" href="components.html?part=1" data-ru="КОМПОНЕНТЫ" data-en="COMPONENTS"></a>
 <span class="sp"></span>
 <span data-ru="{esc(variant['title_ru'])}" data-en="{esc(variant['title_en'])}"></span>
 <span class="sp"></span>
 {''.join(links)}
 <span class="sp"></span>
 <button data-mock-lang="ru" data-text="RU"></button><button data-mock-lang="en" data-text="EN"></button>
 <button data-mock-safe data-ru="ПОЛЯ" data-en="SAFE"></button>
 <button data-mock-res="640x360" data-text="640×360"></button>
 <button data-mock-res="1280x720" data-text="1280×720"></button>
 <button data-mock-res="1920x1080" data-text="1920×1080"></button>
 <button data-mock-res="2560x1440" data-text="2560×1440"></button>
 <button data-mock-res="3840x2160" data-text="3840×2160"></button>
</header>"""


def page(variant, title, screens_html, is_components=False):
    return f"""<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="utf-8">
<title>{esc(title)}</title>
<link rel="stylesheet" href="../../shared/mock.css">
<link rel="stylesheet" href="style.css">
</head>
<body class="variant {variant['id']}">
{topbar(variant)}
<div class="stage-wrap"><div class="viewport"><div class="stage" id="stage">
{screens_html}
<div class="safe-overlay"><div class="safe-rect"></div><span class="safe-label sm" data-text="SAFE AREA 64×36 · 1280×720"></span></div>
</div></div></div>
<script src="../../atlas/metrics.js"></script>
<script src="../../shared/atlas-text.js"></script>
<script src="../../shared/tooltip.js"></script>
<script src="../../shared/mock.js"></script>
</body>
</html>
"""


def main():
    for v in VARIANTS:
        d = os.path.join(ROOT, "variants", v["id"])
        os.makedirs(d, exist_ok=True)
        idx = page(v, f"FuckPV · {v['title_ru']} · UI mockups", all_screens(v))
        with open(os.path.join(d, "index.html"), "w", encoding="utf-8", newline="\n") as f:
            f.write(idx)
        comp = page(v, f"FuckPV · {v['title_ru']} · Components",
                    screen_comp1() + "\n" + screen_comp2(v) + "\n" + screen_comp3(), True)
        with open(os.path.join(d, "components.html"), "w", encoding="utf-8", newline="\n") as f:
            f.write(comp)
        print("built", v["id"])


if __name__ == "__main__":
    main()
