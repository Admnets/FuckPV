import json, re, sys, glob
import jsonschema
from jsonschema import Draft202012Validator

errs = []

# 1 schema meta-validation
schema = json.load(open("level_schema.json", encoding="utf-8"))
try:
    Draft202012Validator.check_schema(schema)
    print("schema: valid Draft 2020-12")
except Exception as e:
    errs.append("schema meta: %s" % e)

# 2 example
lvl = json.load(open("example_level.json", encoding="utf-8"))
v = Draft202012Validator(schema)
e = sorted(v.iter_errors(lvl), key=lambda x: list(x.path))
print("example: %d errors" % len(e))
for x in e[:5]:
    errs.append("/".join(map(str, x.path)) + ": " + x.message)

# 3 variants.json
var = json.load(open("shaders/variants.json", encoding="utf-8"))
progs = var["programs"]
print("variants: %d programs, %d linked" % (len(progs), sum(len(p["variants"]) for p in progs)))
budget = {"vs": 16, "fs": 16, "tex": 8, "vary": 8}
for p in progs:
    if p["fs_uniform_vec4"] > 16: errs.append("uniform budget: " + p["name"])
    if p["varyings"] > 8: errs.append("varying budget: " + p["name"])
    if p["fs_samplers"] > 8: errs.append("sampler budget: " + p["name"])

# 4 GLSL common-subset lint
bad = [(r"\btexture\s*\(", "texture()"),
       (r"\btextureLod\s*\(", "textureLod"),
       (r"^\s*(in|out)\s+\w+\s+\w+\s*;", "in/out at global scope"),
       (r"\blayout\s*\(", "layout()"),
       (r"\buint\b|\buvec[234]\b|\bivec[234]\b\s*\(", "integer vectors"),
       (r"\bgl_FragData\b", "MRT")]
for f in sorted(glob.glob("shaders/src/*.glsl")):
    src = open(f, encoding="utf-8").read()
    for pat, name in bad:
        for m in re.finditer(pat, src, re.M):
            errs.append("%s: %s at %d" % (f, name, src[:m.start()].count("\n") + 1))
    if "//#stage fragment" not in src:
        errs.append(f + ": no stage marker")
    # balanced braces
    if src.count("{") != src.count("}"):
        errs.append(f + ": unbalanced braces")

# 5 report placeholders
rep = open("report.md", encoding="utf-8").read()
if "@@HEADER@@" in rep: errs.append("report: placeholder not replaced")
if "mt_api_render_retro.h" not in rep: errs.append("report: header not embedded")

print("\n".join(errs) if errs else "ALL CHECKS PASSED")
sys.exit(1 if errs else 0)
