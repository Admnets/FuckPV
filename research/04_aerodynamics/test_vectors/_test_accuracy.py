import math
import numpy as np
import _detmath as dm

F = np.float32


def ulp(got, ref):
    g = float(np.float32(got))
    r = float(ref)
    if r == 0.0:
        return abs(g) / 1.401298464324817e-45 if g != 0 else 0.0
    sp = float(np.spacing(np.float32(abs(r))))
    if sp == 0:
        return 0.0
    return abs(g - r) / sp


def report(name, vals, refs):
    e = [ulp(v, r) for v, r in zip(vals, refs)]
    e = np.array(e)
    print(f"{name:14s} n={len(e):7d} max={e.max():8.3f}  p99.9={np.percentile(e,99.9):8.3f} "
          f" mean={e.mean():6.3f}")


# sin / cos
xs = np.linspace(-math.pi, math.pi, 200001, dtype=np.float32)
report("sin[-pi,pi]", [dm.mt_sin(x) for x in xs], [math.sin(float(x)) for x in xs])
report("cos[-pi,pi]", [dm.mt_cos(x) for x in xs], [math.cos(float(x)) for x in xs])

xs = np.linspace(-8192, 8192, 200001, dtype=np.float32)
report("sin[-8192,8192]", [dm.mt_sin(x) for x in xs], [math.sin(float(x)) for x in xs])
report("cos[-8192,8192]", [dm.mt_cos(x) for x in xs], [math.cos(float(x)) for x in xs])

# exp
xs = np.linspace(-87.0, 88.0, 200001, dtype=np.float32)
report("exp", [dm.mt_exp(x) for x in xs], [math.exp(float(x)) for x in xs])

# log
xs = np.exp(np.linspace(math.log(1e-30), math.log(1e30), 200001)).astype(np.float32)
report("log", [dm.mt_log(x) for x in xs], [math.log(float(x)) for x in xs])
xs = np.linspace(0.5, 1.5, 200001, dtype=np.float32)
report("log[0.5,1.5]", [dm.mt_log(x) for x in xs], [math.log(float(x)) for x in xs])

# atan2
rng = np.random.default_rng(7)
ys = rng.uniform(-100, 100, 100000).astype(np.float32)
xs2 = rng.uniform(-100, 100, 100000).astype(np.float32)
report("atan2", [dm.mt_atan2(y, x) for y, x in zip(ys, xs2)],
       [math.atan2(float(y), float(x)) for y, x in zip(ys, xs2)])

# pow
bs = np.exp(rng.uniform(math.log(0.01), math.log(100.0), 20000)).astype(np.float32)
es = rng.uniform(-3, 3, 20000).astype(np.float32)
report("pow", [dm.mt_pow(b, e) for b, e in zip(bs, es)],
       [math.pow(float(b), float(e)) for b, e in zip(bs, es)])

# rsqrt
xs = np.exp(np.linspace(math.log(1e-6), math.log(1e6), 100000)).astype(np.float32)
report("rsqrt", [dm.mt_rsqrt(x) for x in xs], [1.0 / math.sqrt(float(x)) for x in xs])

# floor/ceil/round exactness
xs = np.linspace(-1000, 1000, 50001, dtype=np.float32)
assert all(float(dm.mt_floorf(x)) == math.floor(float(x)) for x in xs)
assert all(float(dm.mt_ceilf(x)) == math.ceil(float(x)) for x in xs)
print("floor/ceil exact on 50001 samples")

# edge cases
edges = [0.0, -0.0, 1e-38, -1e-38, 1.1754944e-38, 3.4028235e38, -3.4028235e38,
         float("inf"), float("-inf"), float("nan"), 1.0, -1.0, 0.5, 1e-45]
for e in edges:
    print(f"x={e!r:24s} sin={float(dm.mt_sin(F(e)))!r:24s} cos={float(dm.mt_cos(F(e)))!r:24s}"
          f" exp={float(dm.mt_exp(F(e)))!r:24s} log={float(dm.mt_log(F(e)))!r}")
