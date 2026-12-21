#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""compare_flight_parity.py - T-133: прямое сравнение cleanroom и Betaflight
4.5.1 на одинаковых входах e2e-набора `flight_control_parity`.

Оба бинарника `test_flight_control_parity` (собраны с разными MT_FC_BACKEND)
гоняют одну и ту же матрицу сценариев и пишут машиночитаемые метрики в JSON.
Компаратор сверяет метрики напрямую CR vs BF с допусками Level A/B из
research/08 sec5.3 и ADR-040 (Acro, air mode в BF отключён — решение PO T-133):

  Предусловия Level A: air mode выключен у обоих (cleanroom: airmode-off
           scaling профиля; BF: FEATURE_AIRMODE снят тестовым хуком),
           cfg.tune == 0, общий yaw-limit 3.6 рад/с (T-133/PO: плато
           air mode off 3.595 рад/с; anti-taz в host-HAL отключён), одинаковый профиль.

  Уточнение критериев Level A — решение PO 2026-12-21 (T-133, вариант A):
    - post-release: вместо абсолютного max|omega| на [T+0.1, T+1] <= 0.05
      проверяется время успокоения (последний момент после release, когда
      |omega основной оси| > 0.05 рад/с): <= 0.25 с для roll/pitch и <= 1.5 с
      для yaw у обоих, для step и doublet применяется одинаковая семантика;
      относительная проверка |post_max CR-BF| <= 0.03 сохранена. Center/offset
      оставлены на прежней проверке post_max <= 0.05 у обоих и |CR-BF| <= 0.03
      (фактически 0.001-0.005 рад/с, строгость не потеряна);
    - rms steady yaw: для yaw (axis == 2) на шагах с |want| > 0.1 рад/с и для
      doublet_yaw абсолютный rms <= tol заменён на относительный
      |rms_CR - rms_BF| <= tol (tol = max(0.02; 2% команды)) + отсутствие
      нарастающей раскачки rms <= 0.10 * |mean| у обоих; для roll/pitch и yaw
      с |want| <= 0.1 сохранена абсолютная проверка rms <= tol.

  Level A (обязательные):
    - знаки осей/стиков и направление импульсов doublet;
    - установившаяся скорость (mean): |CR-BF| <= 2% команды или 0.02 рад/с;
    - перерегулирование: |CR-BF| <= 5 п.п.;
    - время нарастания (10-90%) и фаза/лаг синуса: |CR-BF| <= 5 мс;
    - rms установившейся omega: roll/pitch и yaw |want| <= 0.1 — у обоих
      <= 2% команды или 0.02 рад/с; yaw |want| > 0.1 и doublet_yaw — см. выше;
    - перекрёстная связь cross (max |omega_other|): <= 2% или 0.02 рад/с;
    - затухание после отпускания: время успокоения (см. выше) + относительный
      |post_max CR-BF| <= 0.03 рад/с;
    - угол поворота на шаге <=60 град: |CR-BF| <= max(2 град, 3%);
    - синус: разность усиления <= 2% или 0.02 рад/с, разность лага <= 5 мс,
      разность rms ошибки слежения <= 2% амплитуды или 0.02 рад/с;
    - центр: deadband +/-2 мкс -> |mean| <= 0.02 рад/с у обоих; смещения
      >2 мкс -> знак совпадает, |CR-BF| <= 2% или 0.02 рад/с; дрейф в воздухе
      <= 0.001 рад/с; смещение за 5 с <= 0.2 м;
    - газ -> motor_cmd: |CR-BF| <= 3 мкс (T-131: карта <=2 мкс + PWM усечение
      1 мкс; facade motor_cmd проверяется smoke-тестом <=3 мкс);
    - земля 10 с: |roll|, |pitch| <= 0.05 град у обоих;
    - hover-hold: найденный порог газа висения |CR-BF| <= 3 мкс.
    - выше порога паритета yaw 3.6 рад/с (T-146: порог Level A, не production-
      лимит; рейты ACTUAL 670 dps = 11.694 рад/с): CR<->BF паритет по-прежнему
      не требуется, но у каждого проверяются знак, нормальное слежение
      |mean-want| <= 0.15*|want|+0.05, ограниченность |mean| <= 13 рад/с,
      rms <= 0.15*|mean|+0.05 (порог берётся из yaw_limit_rps JSON и
      сверяется предусловием).

  Level B (целевые, по умолчанию WARN; --strict-b делает ошибкой):
    - Delta pos за 1 с (горизонталь и вертикаль): |CR-BF| <= 0.1 м;
    - угол на длинном манёвре (>60 град): |CR-BF| <= 5 град;
    - взлёт с земли: |CR-BF| pos за 1 с <= 0.1 м.

Выход: 0 - Level A пройден, 1 - есть нарушения, 77 - нет второго бинарника
(ctest SKIP_RETURN_CODE=77), 2 - ошибка запуска/разбора.
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile


def run_binary(path: str, fast: bool, filt: str, timeout: int):
    """Запустить C-тест, вернуть (данные, stdout, returncode)."""
    with tempfile.TemporaryDirectory(prefix="fc_parity_") as td:
        out_path = os.path.join(td, "metrics.json")
        cmd = [path, "--json", out_path]
        if fast:
            cmd.append("--fast")
        if filt:
            cmd += ["--filter", filt]
        proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, timeout=timeout, check=False)
        data = None
        try:
            with open(out_path, "r", encoding="utf-8") as fh:
                data = json.load(fh)
        except (OSError, ValueError):
            pass
        return data, proc.stdout, proc.returncode


class Report:
    def __init__(self):
        self.a_fail = []
        self.b_fail = []
        self.passed = 0
        self.skipped = 0

    def check(self, level, case, name, cond, detail):
        if cond:
            self.passed += 1
            return True
        entry = f"[{level}] {case}: {name} - {detail}"
        (self.a_fail if level == "A" else self.b_fail).append(entry)
        return False

    def skip(self, case, name, detail):
        self.skipped += 1
        print(f"  n/a   {case}: {name} - {detail}")


def num(d, key, default=0.0):
    v = d.get(key, default)
    return float(v) if isinstance(v, (int, float)) else default


def finite(v):
    return isinstance(v, (int, float)) and v == v and abs(v) < 1e30


def near(a, b, tol):
    return finite(a) and finite(b) and abs(a - b) <= tol


def tol_rate(want):
    return max(0.02, 0.02 * abs(want))


def settle_limit_ms(axis):
    """T-133/PO: время успокоения после release: yaw <=1.5 с, roll/pitch <=0.25 с."""
    return 1500.0 if axis == 2 else 250.0


def check_settle(ca, cb, r, cid, axis):
    lim = settle_limit_ms(axis)
    sa = num(ca, "settle_ms", -1.0)
    sb = num(cb, "settle_ms", -1.0)
    r.check("A", cid, "settle time",
            sa >= 0.0 and sb >= 0.0 and sa <= lim and sb <= lim,
            f"settle={sa:.0f}/{sb:.0f} мс > {lim:.0f} мс "
            f"(ось={'yaw' if axis == 2 else 'roll/pitch'})")


def check_rms(ca, cb, r, cid, axis, kind):
    """T-133/PO: yaw |want|>0.1 и doublet_yaw — относительный rms + 0.10*|mean|."""
    tol = tol_rate(num(ca, "want"))
    rmsa, rmsb = num(ca, "rms"), num(cb, "rms")
    ma, mb = num(ca, "mean"), num(cb, "mean")
    use_rel = (axis == 2 and (kind == 1 or abs(num(ca, "want")) > 0.1))
    if use_rel:
        r.check("A", cid, "rms diff", abs(rmsa - rmsb) <= tol,
                f"rms={rmsa:.4f}/{rmsb:.4f}, d={abs(rmsa - rmsb):.4f} > {tol:.4f}")
        r.check("A", cid, "rms no growth",
                rmsa <= 0.10 * abs(ma) and rmsb <= 0.10 * abs(mb),
                f"rms={rmsa:.4f}/{rmsb:.4f} > 0.10*|mean| "
                f"({0.10 * abs(ma):.4f}/{0.10 * abs(mb):.4f})")
    else:
        r.check("A", cid, "rms", rmsa <= tol and rmsb <= tol,
                f"rms={rmsa:.4f}/{rmsb:.4f} > {tol:.4f}")


def compare_case(ca, cb, r):
    cid = ca["id"]
    kind = int(ca.get("kind", 0))
    axis = int(ca.get("axis", 0))
    sat = bool(ca.get("sat", 0))
    off = int(ca.get("off", 0))
    want = num(ca, "want")
    ma, mb = num(ca, "mean"), num(cb, "mean")
    rmsa, rmsb = num(ca, "rms"), num(cb, "rms")
    cross_a, cross_b = num(ca, "cross_max"), num(cb, "cross_max")
    post_a, post_b = num(ca, "post_max"), num(cb, "post_max")
    ang_a, ang_b = num(ca, "angle_deg"), num(cb, "angle_deg")
    fin_a, fin_b = bool(ca.get("finite", 0)), bool(cb.get("finite", 0))
    sign_a, sign_b = bool(ca.get("sign_ok", 0)), bool(cb.get("sign_ok", 0))

    r.check("A", cid, "finite", fin_a and fin_b, f"finite={fin_a}/{fin_b}")

    # Общие предусловия T-133: hover-hold даёт одинаковый порог газа.
    if kind in (0, 1, 2, 3):
        ha, hb = num(ca, "hover_us"), num(cb, "hover_us")
        r.check("A", cid, "hover throttle", abs(ha - hb) <= 3.0,
                f"hover_us={ha:.1f}/{hb:.1f} (|d|={abs(ha - hb):.1f} > 3 мкс)")

    if kind == 0:  # step
        if sat:
            # T-146: высокий yaw выше порога Level A 3.6 рад/с; паритет CR<->BF
            # не требуется, но оба должны выходить на нормальные рейты ~670 dps.
            for tag, c in (("CR", ca), ("BF", cb)):
                mean = num(c, "mean")
                rms = num(c, "rms")
                r.check("A", cid, f"sign ({tag})", bool(c.get("sign_ok", 0)),
                        f"sign_ok=0 mean={mean:+.4f} want={want:+.4f}")
                r.check("A", cid, f"{tag} normal rate",
                        abs(mean - want) <= 0.15 * abs(want) + 0.05,
                        f"mean={mean:+.4f} want={want:+.4f} "
                        f"(d={abs(mean - want):.4f} > {0.15 * abs(want) + 0.05:.4f})")
                r.check("A", cid, f"{tag} bounded", abs(mean) <= 13.0,
                        f"|mean|={abs(mean):.3f} > 13.0")
                r.check("A", cid, f"{tag} steady", rms <= 0.15 * abs(mean) + 0.05,
                        f"rms={rms:.4f} > 0.15*|mean|+0.05")
                st = num(c, "settle_ms", -1.0)
                r.check("A", cid, f"{tag} settles", 0.0 <= st <= 1500.0,
                        f"settle={st:.0f} мс вне [0, 1500]")
            return

        r.check("A", cid, "sign", sign_a and sign_b and
                (abs(want) <= 0.05 or (ma * want > 0.0 and mb * want > 0.0)),
                f"sign_ok={sign_a}/{sign_b} mean={ma:+.4f}/{mb:+.4f} want={want:+.4f}")
        tol = tol_rate(want)
        r.check("A", cid, "steady mean", abs(ma - mb) <= tol,
                f"d={abs(ma - mb):.4f} > {tol:.4f} (mean {ma:+.4f}/{mb:+.4f})")
        ova, ovb = num(ca, "overshoot_pct"), num(cb, "overshoot_pct")
        r.check("A", cid, "overshoot", abs(ova - ovb) <= 5.0,
                f"d={abs(ova - ovb):.2f} п.п. > 5 ({ova:.1f}/{ovb:.1f})")
        ra, rb = num(ca, "rise_ms", -1.0), num(cb, "rise_ms", -1.0)
        if ra >= 0.0 and rb >= 0.0:
            r.check("A", cid, "rise", abs(ra - rb) <= 5.0,
                    f"d={abs(ra - rb):.2f} мс > 5 ({ra:.2f}/{rb:.2f})")
        else:
            r.skip(cid, "rise", f"не измерен ({ra:.2f}/{rb:.2f} мс)")
        check_rms(ca, cb, r, cid, axis, kind)
        tcross_a = max(0.02, 0.02 * abs(ma))
        tcross_b = max(0.02, 0.02 * abs(mb))
        r.check("A", cid, "cross", cross_a <= tcross_a and cross_b <= tcross_b,
                f"cross={cross_a:.4f}/{cross_b:.4f} > {tcross_a:.4f}/{tcross_b:.4f}")
        check_settle(ca, cb, r, cid, axis)
        r.check("A", cid, "post-release diff", abs(post_a - post_b) <= 0.03,
                f"post={post_a:.4f}/{post_b:.4f}, d={abs(post_a - post_b):.4f} > 0.03")
        if max(ang_a, ang_b) <= 60.0:
            tol_ang = max(2.0, 0.03 * max(ang_a, ang_b))
            r.check("A", cid, "angle", abs(ang_a - ang_b) <= tol_ang,
                    f"d={abs(ang_a - ang_b):.2f}deg > {tol_ang:.2f}deg "
                    f"({ang_a:.2f}/{ang_b:.2f})")
        else:
            r.check("B", cid, "long angle", abs(ang_a - ang_b) <= 5.0,
                    f"d={abs(ang_a - ang_b):.2f}deg > 5deg "
                    f"({ang_a:.2f}/{ang_b:.2f})")
        dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
        dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
        r.check("B", cid, "pos horizontal 1s", abs(dha - dhb) <= 0.1,
                f"dh={dha:.3f}/{dhb:.3f} м, d={abs(dha - dhb):.3f} > 0.1")
        r.check("B", cid, "pos vertical 1s", abs(dva - dvb) <= 0.1,
                f"dv={dva:.3f}/{dvb:.3f} м, d={abs(dva - dvb):.3f} > 0.1")

    elif kind == 1:  # doublet
        m2a, m2b = num(ca, "mean2"), num(cb, "mean2")
        r.check("A", cid, "sign pulses",
                sign_a and sign_b and ma * want > 0.0 and mb * want > 0.0 and
                m2a * want < 0.0 and m2b * want < 0.0,
                f"pulse1={ma:+.4f}/{mb:+.4f} pulse2={m2a:+.4f}/{m2b:+.4f} want={want:+.4f}")
        tol = tol_rate(want)
        r.check("A", cid, "steady pulse1", abs(ma - mb) <= tol,
                f"d={abs(ma - mb):.4f} > {tol:.4f} ({ma:+.4f}/{mb:+.4f})")
        r.check("A", cid, "steady pulse2", abs(m2a - m2b) <= tol,
                f"d={abs(m2a - m2b):.4f} > {tol:.4f} ({m2a:+.4f}/{m2b:+.4f})")
        r.check("A", cid, "symmetry", abs(m2a + ma) <= tol and abs(m2b + mb) <= tol,
                f"residual={abs(m2a + ma):.4f}/{abs(m2b + mb):.4f} > {tol:.4f}")
        check_rms(ca, cb, r, cid, axis, kind)
        tcross_a = max(0.02, 0.02 * abs(ma))
        tcross_b = max(0.02, 0.02 * abs(mb))
        r.check("A", cid, "cross", cross_a <= tcross_a and cross_b <= tcross_b,
                f"cross={cross_a:.4f}/{cross_b:.4f}")
        check_settle(ca, cb, r, cid, axis)
        r.check("A", cid, "post-release diff", abs(post_a - post_b) <= 0.03,
                f"post={post_a:.4f}/{post_b:.4f}, d={abs(post_a - post_b):.4f} > 0.03")
        r.check("A", cid, "net angle", abs(ang_a - ang_b) <= 3.0,
                f"d={abs(ang_a - ang_b):.2f}deg > 3deg ({ang_a:.2f}/{ang_b:.2f})")
        dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
        dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
        r.check("B", cid, "pos horizontal 1s", abs(dha - dhb) <= 0.1,
                f"dh={dha:.3f}/{dhb:.3f} м, d={abs(dha - dhb):.3f} > 0.1")
        r.check("B", cid, "pos vertical 1s", abs(dva - dvb) <= 0.1,
                f"dv={dva:.3f}/{dvb:.3f} м, d={abs(dva - dvb):.3f} > 0.1")

    elif kind == 2:  # sine
        ga, gb = ma, mb  # mean = амплитуда (gain) на частоте стика
        tol_g = max(0.02, 0.02 * max(abs(want), abs(ga), abs(gb)))
        r.check("A", cid, "gain", abs(ga - gb) <= tol_g,
                f"dgain={abs(ga - gb):.4f} > {tol_g:.4f} ({ga:.4f}/{gb:.4f})")
        la, lb = num(ca, "lag_ms"), num(cb, "lag_ms")
        r.check("A", cid, "phase lag", abs(la - lb) <= 5.0,
                f"dlag={abs(la - lb):.2f} мс > 5 ({la:.2f}/{lb:.2f})")
        tol_c = max(0.02, 0.02 * max(abs(ga), abs(gb)))
        r.check("A", cid, "cross", cross_a <= tol_c and cross_b <= tol_c,
                f"cross={cross_a:.4f}/{cross_b:.4f} > {tol_c:.4f}")
        r.check("A", cid, "rms error diff", abs(rmsa - rmsb) <= tol_g,
                f"rms={rmsa:.4f}/{rmsb:.4f}, d={abs(rmsa - rmsb):.4f} > {tol_g:.4f}")
        r.check("A", cid, "sign", sign_a and sign_b,
                f"sign_ok={sign_a}/{sign_b} gain={ga:.4f}/{gb:.4f}")
        dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
        dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
        r.check("B", cid, "pos horizontal 1s", abs(dha - dhb) <= 0.1,
                f"dh={dha:.3f}/{dhb:.3f} м, d={abs(dha - dhb):.3f} > 0.1")
        r.check("B", cid, "pos vertical 1s", abs(dva - dvb) <= 0.1,
                f"dv={dva:.3f}/{dvb:.3f} м, d={abs(dva - dvb):.3f} > 0.1")

    elif kind == 3:  # center / offset
        if off == 0:
            va, vb = num(ca, "value"), num(cb, "value")
            r.check("A", cid, "air drift", abs(va) <= 0.001 and abs(vb) <= 0.001,
                    f"max|omega|={va:.4f}/{vb:.4f} > 0.001 рад/с")
            roll_a, pitch_a = num(ca, "roll_deg"), num(ca, "pitch_deg")
            roll_b, pitch_b = num(cb, "roll_deg"), num(cb, "pitch_deg")
            r.check("A", cid, "air attitude",
                    max(abs(roll_a), abs(pitch_a), abs(roll_b), abs(pitch_b)) <= 0.05,
                    f"roll/pitch CR={roll_a:.4f}/{pitch_a:.4f} BF={roll_b:.4f}/{pitch_b:.4f}")
            dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
            dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
            r.check("A", cid, "drift 5s",
                    abs(dha) <= 0.2 and abs(dva) <= 0.2 and
                    abs(dhb) <= 0.2 and abs(dvb) <= 0.2,
                    f"CR dh/dv={dha:.3f}/{dva:.3f}, BF={dhb:.3f}/{dvb:.3f} (предел 0.2 м)")
        else:
            r.check("A", cid, "sign", sign_a and sign_b,
                    f"sign_ok={sign_a}/{sign_b} mean={ma:+.4f}/{mb:+.4f} off={off:+d}")
            if abs(off) <= 2:
                r.check("A", cid, "deadband snap",
                        abs(ma) <= 0.02 and abs(mb) <= 0.02 and abs(ma - mb) <= 0.02,
                        f"mean={ma:+.4f}/{mb:+.4f} (deadband +/-2 мкс -> <=0.02)")
            else:
                tol = max(0.02, 0.02 * max(abs(ma), abs(mb)))
                r.check("A", cid, "steady mean", abs(ma - mb) <= tol,
                        f"d={abs(ma - mb):.4f} > {tol:.4f} ({ma:+.4f}/{mb:+.4f})")
                r.check("A", cid, "rms", rmsa <= tol and rmsb <= tol,
                        f"rms={rmsa:.4f}/{rmsb:.4f} > {tol:.4f}")
            r.check("A", cid, "post-release",
                    post_a <= 0.05 and post_b <= 0.05 and abs(post_a - post_b) <= 0.03,
                    f"post={post_a:.4f}/{post_b:.4f}")
            r.check("A", cid, "angle", abs(ang_a - ang_b) <= 2.0,
                    f"d={abs(ang_a - ang_b):.2f}deg > 2deg ({ang_a:.2f}/{ang_b:.2f})")
            dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
            dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
            r.check("B", cid, "pos horizontal 1s", abs(dha - dhb) <= 0.1,
                    f"dh={dha:.3f}/{dhb:.3f} м")
            r.check("B", cid, "pos vertical 1s", abs(dva - dvb) <= 0.1,
                    f"dv={dva:.3f}/{dvb:.3f} м")

    elif kind == 4:  # throttle -> motor_cmd
        va, vb = num(ca, "value"), num(cb, "value")
        r.check("A", cid, "throttle motor", abs(va - vb) <= 0.003,
                f"motor_cmd={va:.5f}/{vb:.5f} d={abs(va - vb):.5f} > 0.003 "
                "(T-131: <=3 мкс)")

    elif kind == 5:  # ground
        if off == 0:
            ra, pa = num(ca, "roll_deg"), num(ca, "pitch_deg")
            rb, pb = num(cb, "roll_deg"), num(cb, "pitch_deg")
            r.check("A", cid, "ground tilt CR",
                    abs(ra) <= 0.05 and abs(pa) <= 0.05,
                    f"roll/pitch={ra:.5f}/{pa:.5f} > 0.05deg")
            r.check("A", cid, "ground tilt BF",
                    abs(rb) <= 0.05 and abs(pb) <= 0.05,
                    f"roll/pitch={rb:.5f}/{pb:.5f} > 0.05deg")
            r.check("A", cid, "ground tilt diff",
                    abs(ra - rb) <= 0.02 and abs(pa - pb) <= 0.02,
                    f"d={abs(ra - rb):.5f}/{abs(pa - pb):.5f} > 0.02deg")
        else:
            va, vb = num(ca, "value"), num(cb, "value")
            r.check("A", cid, "takeoff tilt",
                    va <= 5.0 and vb <= 5.0 and abs(va - vb) <= 1.0,
                    f"max tilt={va:.4f}/{vb:.4f} (предел 5deg, d<=1deg)")
            dha, dhb = num(ca, "pos_dh_m"), num(cb, "pos_dh_m")
            dva, dvb = num(ca, "pos_dv_m"), num(cb, "pos_dv_m")
            r.check("B", cid, "pos horizontal 1s", abs(dha - dhb) <= 0.1,
                    f"dh={dha:.3f}/{dhb:.3f} м, d={abs(dha - dhb):.3f} > 0.1")
            r.check("B", cid, "pos vertical 1s", abs(dva - dvb) <= 0.1,
                    f"dv={dva:.3f}/{dvb:.3f} м, d={abs(dva - dvb):.3f} > 0.1")


def case_line(a, b, ok):
    kind = int(a.get("kind", 0))
    cid = a["id"]
    if kind in (0, 1):
        return (f"  {'PASS' if ok else 'FAIL'}  {cid:<22} "
                f"mean={num(a,'mean'):+.4f}/{num(b,'mean'):+.4f} "
                f"rms={num(a,'rms'):.4f}/{num(b,'rms'):.4f} "
                f"ov={num(a,'overshoot_pct'):.1f}/{num(b,'overshoot_pct'):.1f} "
                f"rise={num(a,'rise_ms'):.1f}/{num(b,'rise_ms'):.1f} "
                f"post={num(a,'post_max'):.3f}/{num(b,'post_max'):.3f} "
                f"settle={num(a,'settle_ms'):.0f}/{num(b,'settle_ms'):.0f} "
                f"ang={num(a,'angle_deg'):.1f}/{num(b,'angle_deg'):.1f}")
    if kind == 2:
        return (f"  {'PASS' if ok else 'FAIL'}  {cid:<22} "
                f"gain={num(a,'mean'):.4f}/{num(b,'mean'):.4f} "
                f"lag={num(a,'lag_ms'):.1f}/{num(b,'lag_ms'):.1f} "
                f"rms={num(a,'rms'):.4f}/{num(b,'rms'):.4f}")
    if kind in (3, 4):
        return (f"  {'PASS' if ok else 'FAIL'}  {cid:<22} "
                f"val={num(a,'value'):+.5f}/{num(b,'value'):+.5f} "
                f"rms={num(a,'rms'):.4f}/{num(b,'rms'):.4f} "
                f"post={num(a,'post_max'):.3f}/{num(b,'post_max'):.3f} "
                f"ang={num(a,'angle_deg'):.2f}/{num(b,'angle_deg'):.2f}")
    return (f"  {'PASS' if ok else 'FAIL'}  {cid:<22} "
            f"tilt={num(a,'value'):.4f}/{num(b,'value'):.4f} "
            f"dh={num(a,'pos_dh_m'):.3f}/{num(b,'pos_dh_m'):.3f} "
            f"dv={num(a,'pos_dv_m'):.3f}/{num(b,'pos_dv_m'):.3f} "
            f"roll={num(a,'roll_deg'):.4f}/{num(b,'roll_deg'):.4f} "
            f"pitch={num(a,'pitch_deg'):.4f}/{num(b,'pitch_deg'):.4f}")


def check_preconditions(da, db, r):
    r.check("A", "pre", "airmode disabled (cleanroom alias)",
            da.get("airmode") == 0 and db.get("airmode") == 0,
            f"airmode CR/BF={da.get('airmode')}/{db.get('airmode')}")
    r.check("A", "pre", "tune zero",
            da.get("tune_zero") == 1 and db.get("tune_zero") == 1,
            f"tune_zero={da.get('tune_zero')}/{db.get('tune_zero')}")
    ya = float(da.get("yaw_limit_rps", 0.0))
    yb = float(db.get("yaw_limit_rps", 0.0))
    r.check("A", "pre", "shared yaw limit",
            abs(ya - 3.6) <= 1e-3 and abs(yb - 3.6) <= 1e-3 and abs(ya - yb) <= 1e-3,
            f"yaw_limit_rps={ya}/{yb} (T-133/PO, ADR-040: 3.6)")
    r.check("A", "pre", "same mode", da.get("mode") == db.get("mode"),
            f"mode={da.get('mode')}/{db.get('mode')}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--a", required=True, help="первый бинарник test_flight_control_parity")
    ap.add_argument("--b", required=True, help="второй бинарник (другой MT_FC_BACKEND)")
    ap.add_argument("--fast", action="store_true", help="быстрый набор сценариев")
    ap.add_argument("--filter", default="", help="подстрока в id сценария")
    ap.add_argument("--json-out", default="", help="путь для сводного отчёта")
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--strict-b", action="store_true", help="считать Level B ошибкой")
    args = ap.parse_args()

    for tag, path in (("A", args.a), ("B", args.b)):
        if not path or not os.path.isfile(path):
            print(f"SKIP: второй бинарник недоступен ({tag}={path!r}). "
                  "Прямое сравнение CR vs BF требует двух build-деревьев "
                  "(-DMT_FC_BACKEND=cleanroom и =betaflight).")
            return 77

    runs = []
    for tag, path in (("A", args.a), ("B", args.b)):
        try:
            data, output, rc = run_binary(path, args.fast, args.filter, args.timeout)
        except subprocess.TimeoutExpired:
            print(f"ERROR: таймаут запуска {path}")
            return 2
        if data is None:
            print(f"ERROR: {path} не выдал JSON (rc={rc}):\n{output[-4000:]}")
            return 2
        if rc != 0:
            print(f"NOTE: {path} завершился с rc={rc} (внутренние smoke-проверки):\n"
                  f"{output[-2000:]}")
        runs.append((tag, data))
        print(f"backend {tag}={data.get('backend')} cases={len(data.get('cases', []))} "
              f"mode={data.get('mode')} airmode={data.get('airmode')} "
              f"smoke_fails={data.get('fails')}")

    da, db = runs[0][1], runs[1][1]
    backends = [da.get("backend"), db.get("backend")]
    if sorted(backends) != ["betaflight", "cleanroom"]:
        print(f"NOTE: сравниваются backend={backends} (ожидается cleanroom и "
              f"betaflight) - self-check-режим.")

    ca = {c["id"]: c for c in da.get("cases", [])}
    cb = {c["id"]: c for c in db.get("cases", [])}
    ids = sorted(set(ca) & set(cb))
    missing = sorted(set(ca) ^ set(cb))
    if not ids:
        print("ERROR: нет общих сценариев для сравнения")
        return 2
    if missing:
        print(f"NOTE: сценарии только в одной сборке: {missing}")

    r = Report()
    check_preconditions(da, db, r)
    print("--- Level A/B: CR vs BF (Acro, air mode off) ---")
    for cid in ids:
        before = (len(r.a_fail), len(r.b_fail))
        compare_case(ca[cid], cb[cid], r)
        ok = before == (len(r.a_fail), len(r.b_fail))
        print(case_line(ca[cid], cb[cid], ok))

    print(f"--- Summary: cases={len(ids)} checks_passed={r.passed} n/a={r.skipped} "
          f"LevelA_fails={len(r.a_fail)} LevelB_fails={len(r.b_fail)}")
    for entry in r.a_fail:
        print(f"FAIL {entry}")
    for entry in r.b_fail:
        print(f"WARN {entry}")

    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as fh:
            json.dump({"backends": backends, "airmode": [da.get("airmode"), db.get("airmode")],
                       "cases": len(ids), "checks_passed": r.passed, "skipped": r.skipped,
                       "level_a_fails": r.a_fail, "level_b_fails": r.b_fail},
                      fh, indent=2, sort_keys=True, ensure_ascii=False)
            fh.write("\n")

    if r.a_fail or (args.strict_b and r.b_fail):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
