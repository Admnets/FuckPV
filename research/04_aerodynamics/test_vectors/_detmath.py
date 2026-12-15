"""Float32 reference implementation of mt_det_math (bit-exact model of the C spec).

Every arithmetic operation is performed in IEEE-754 binary32 with explicit rounding,
mirroring the C code specified in det_math.md. Used only for offline generation of
reference vectors; never shipped.
"""
import math
import numpy as np

F = np.float32


def f(x):
    return F(x)


def bits(x):
    return int(np.float32(x).view(np.uint32))


def from_bits(b):
    return np.uint32(b & 0xFFFFFFFF).view(np.float32)


def add(a, b):
    with np.errstate(all="ignore"):
        return F(F(a) + F(b))


def sub(a, b):
    with np.errstate(all="ignore"):
        return F(F(a) - F(b))


def mul(a, b):
    with np.errstate(all="ignore"):
        return F(F(a) * F(b))


def div(a, b):
    with np.errstate(divide="ignore", invalid="ignore"):
        return F(F(a) / F(b))


def neg(a):
    return F(-F(a))


def copysignf(mag, sgn):
    return F(np.copysign(np.float32(mag), np.float32(sgn)))


def fabsf(a):
    return F(abs(F(a)))


INF = F(np.inf)
NAN = F(np.nan)

# ---------------------------------------------------------------- constants
PIO2_1 = from_bits(0x3FC90000)    # 1.5703125
PIO2_2 = from_bits(0x39FDA000)    # 4.8375129699707031e-4
PIO2_3 = from_bits(0x33A22000)    # 7.5495336204767227e-8
PIO2_4 = from_bits(0x2C346000)    # 2.5632829192545614e-12
INV_PIO2 = from_bits(0x3F22F983)  # 0.6366197466850281
PIO2 = from_bits(0x3FC90FDB)
PI = from_bits(0x40490FDB)
PI_4 = from_bits(0x3F490FDB)
TAN_PI_8 = from_bits(0x3ED413CD)

LN2_HI = from_bits(0x3F317180)    # 6.9313812255859375e-1
LN2_LO = from_bits(0x3717F7D1)    # 9.05800061445916e-6
INV_LN2 = from_bits(0x3FB8AA3B)
LN2 = from_bits(0x3F317218)

S = [from_bits(0xBE2AAAAB), from_bits(0x3C088889), from_bits(0xB9500CFF),
     from_bits(0x3638ECD2), from_bits(0xB2D51327)]
C = [from_bits(0x3D2AAAAB), from_bits(0xBAB60B61), from_bits(0x37D00CF7),
     from_bits(0xB493ED17), from_bits(0x310CE912)]
A = [from_bits(0x3F800000), from_bits(0xBEAAAAA2), from_bits(0x3E4CC809),
     from_bits(0xBE11D015), from_bits(0x3DD87858), from_bits(0xBD76D664)]
E = [from_bits(0x3F800000), from_bits(0x3F800000), from_bits(0x3F000000),
     from_bits(0x3E2AAA02), from_bits(0x3D2AAA56), from_bits(0x3C0937D3),
     from_bits(0x3AB6BA99)]
L = [from_bits(0x3F800000), from_bits(0x3EAAAAAD), from_bits(0x3E4CCB1C),
     from_bits(0x3E128914), from_bits(0x3DDB1F0B), from_bits(0x3DF9CB2B)]


def horner(coef, z):
    acc = coef[-1]
    for c in coef[-2::-1]:
        acc = add(mul(acc, z), c)
    return acc


def mt_floorf(x):
    x = F(x)
    b = bits(x)
    e = ((b >> 23) & 0xFF) - 127
    if e >= 23:
        return x
    if e < 0:
        if x == 0:
            return x
        return F(-1.0) if x < 0 else F(0.0)
    mask = 0x007FFFFF >> e
    if (b & mask) == 0:
        return x
    b &= ~mask & 0xFFFFFFFF
    if b >> 31:
        b = (b + (0x00800000 >> e)) & 0xFFFFFFFF
    return from_bits(b)


def mt_ceilf(x):
    x = F(x)
    b = bits(x)
    e = ((b >> 23) & 0xFF) - 127
    if e >= 23:
        return x
    if e < 0:
        if x == 0:
            return x
        return F(0.0) if x < 0 else F(1.0)
    mask = 0x007FFFFF >> e
    if (b & mask) == 0:
        return x
    b &= ~mask & 0xFFFFFFFF
    if not (b >> 31):
        b = (b + (0x00800000 >> e)) & 0xFFFFFFFF
    return from_bits(b)


def mt_rintf(x):
    x = F(x)
    t = fabsf(x)
    if not (t < F(8388608.0)):
        return x
    fl = mt_floorf(t)
    d = sub(t, fl)
    r = fl
    if d > F(0.5):
        r = add(fl, F(1.0))
    elif d == F(0.5):
        if (bits(fl) & 1) != 0:
            r = add(fl, F(1.0))
    return copysignf(r, x)


def mt_roundf(x):
    x = F(x)
    t = fabsf(x)
    if not (t < F(8388608.0)):
        return x
    r = mt_floorf(add(t, F(0.5)))
    return copysignf(r, x)


def sin_poly(r):
    z = mul(r, r)
    return add(r, mul(mul(r, z), horner(S, z)))


def cos_poly(r):
    z = mul(r, r)
    q = horner(C, z)
    return add(sub(F(1.0), mul(F(0.5), z)), mul(mul(z, z), q))


def reduce_pio2(x):
    fn = mt_rintf(mul(x, INV_PIO2))
    n = fn
    r = sub(x, mul(n, PIO2_1))
    r = sub(r, mul(n, PIO2_2))
    r = sub(r, mul(n, PIO2_3))
    r = sub(r, mul(n, PIO2_4))
    j = int(np.float32(fn)) & 3
    return r, j


def mt_sincos(x):
    x = F(x)
    if not (fabsf(x) <= F(8192.0)):
        return NAN, NAN
    r, j = reduce_pio2(x)
    sr = sin_poly(r)
    cr = cos_poly(r)
    if j == 0:
        return sr, cr
    if j == 1:
        return cr, neg(sr)
    if j == 2:
        return neg(sr), neg(cr)
    return neg(cr), sr


def mt_sin(x):
    return mt_sincos(x)[0]


def mt_cos(x):
    return mt_sincos(x)[1]


def mt_tan(x):
    s, c = mt_sincos(x)
    return div(s, c)


def atan_poly(t):
    if t > TAN_PI_8:
        s = div(sub(t, F(1.0)), add(t, F(1.0)))
        w = mul(s, s)
        return add(PI_4, mul(s, horner(A, w)))
    w = mul(t, t)
    return mul(t, horner(A, w))


def mt_atan2(y, x):
    y = F(y)
    x = F(x)
    if x == 0 and y == 0:
        return F(0.0)
    ay = fabsf(y)
    ax = fabsf(x)
    if ay > ax:
        a = sub(PIO2, atan_poly(div(ax, ay)))
    else:
        a = atan_poly(div(ay, ax))
    if x < 0:
        a = sub(PI, a)
    if y < 0:
        a = neg(a)
    return a


def ldexp_f32(x, k):
    """x * 2^k, exact, two-step scaling to avoid intermediate overflow."""
    k = int(k)
    while k > 100:
        x = F(np.ldexp(np.float32(x), 100))
        k -= 100
    while k < -100:
        x = F(np.ldexp(np.float32(x), -100))
        k += 100
    with np.errstate(over="ignore", under="ignore"):
        x = F(np.ldexp(np.float32(x), k))
    if x != 0 and abs(float(x)) < 1.1754943508222875e-38:
        return F(0.0)
    return x


def mt_exp(x):
    x = F(x)
    if x != x:
        return x
    if x > F(88.72284):
        return INF
    if x < F(-87.33655):
        return F(0.0)
    k = mt_rintf(mul(x, INV_LN2))
    r = sub(x, mul(k, LN2_HI))
    r = sub(r, mul(k, LN2_LO))
    return ldexp_f32(horner(E, r), int(k))


def log2_parts(x):
    """returns (e:int, log2(m) with |.|<=0.5) for finite x>0"""
    b = bits(x)
    e = ((b >> 23) & 0xFF) - 127
    if e == -127:
        x = mul(x, F(16777216.0))
        b = bits(x)
        e = ((b >> 23) & 0xFF) - 127 - 24
    m = from_bits((b & 0x007FFFFF) | 0x3F800000)
    if m > F(1.4142135):
        m = mul(m, F(0.5))
        e += 1
    s = div(sub(m, F(1.0)), add(m, F(1.0)))
    w = mul(s, s)
    lam = mul(mul(F(2.0), s), horner(L, w))          # ln(m)
    return e, mul(lam, INV_LN2)


def mt_log(x):
    x = F(x)
    if x != x:
        return x
    if x < F(0.0):
        return NAN
    if x == 0:
        return F(-np.inf)
    if x == INF:
        return x
    e, lm = log2_parts(x)
    t1 = mul(F(e), LN2_HI)
    t2 = mul(F(e), LN2_LO)
    r = mul(lm, LN2)
    return add(add(r, t1), t2)


def mt_log2(x):
    x = F(x)
    if not (x > 0) or x == INF:
        if x == 0:
            return F(-np.inf)
        if x == INF:
            return INF
        return NAN
    e, lm = log2_parts(x)
    return add(F(e), lm)


def mt_rsqrt(x):
    x = F(x)
    i = 0x5F3759DF - (bits(x) >> 1)
    y = from_bits(i & 0xFFFFFFFF)
    yy = mul(y, y)
    hx = mul(F(0.5), x)
    return mul(y, sub(F(1.5), mul(hx, yy)))


def mt_pow(x, y):
    x = F(x)
    y = F(y)
    if y != y or x != x:
        return NAN
    if y == 0 or x == F(1.0):
        return F(1.0)
    if x == 0:
        return F(0.0) if y > 0 else INF
    if y == INF:
        return INF if x > F(1.0) else F(0.0)
    if y == F(-np.inf):
        return F(0.0) if x > F(1.0) else INF
    if x < 0:
        if y == mt_floorf(y):
            s = mt_pow(neg(x), y)
            return neg(s) if (int(y) & 1) != 0 else s
        return NAN
    if x == INF:
        return INF if y > 0 else F(0.0)
    e, lm = log2_parts(x)
    f = mul(y, lm)
    k = mt_rintf(f)
    fr = sub(f, k)
    ez = add(mul(F(e), y), k)
    if ez > F(200.0):
        return INF
    if ez < F(-200.0):
        return F(0.0)
    ei = int(ez)
    fr = add(fr, sub(ez, F(ei)))
    return ldexp_f32(mt_exp(mul(fr, LN2)), ei)
