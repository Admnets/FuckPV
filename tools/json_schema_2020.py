#!/usr/bin/env python3
"""json_schema_2020.py — JSON Schema Draft 2020-12 validator (stdlib only).

Implements the Draft 2020-12 validation vocabulary:
  * boolean schemas, $ref/$dynamicRef, $defs/$id/$anchor/$dynamicAnchor,
    JSON Pointer fragments and in-document/registry resource resolution;
  * type/const/enum, numeric (minimum/maximum/exclusive*/multipleOf),
    string (minLength/maxLength/pattern/format assertions), array
    (minItems/maxItems/uniqueItems/prefixItems/items/contains/minContains/
    maxContains), object (minProperties/maxProperties/required/properties/
    patternProperties/additionalProperties/propertyNames/dependentRequired/
    dependentSchemas);
  * composition: allOf/anyOf/oneOf/not/if-then-else;
  * annotation-driven unevaluatedItems/unevaluatedProperties.

External $ref targets are resolved from the optional registry mapping
(uri -> schema); there is no network or filesystem access.  `format` is an
assertion by default for backward compatibility with the level validator
(pass assert_formats=False for annotation-only behaviour).
"""
from __future__ import annotations

import ipaddress
import math
import re
from datetime import date, datetime
from urllib.parse import unquote, urldefrag, urljoin

__all__ = ["SchemaError", "Validator", "validate"]

DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
TIME_RE = re.compile(
    r"^(?:[01]\d|2[0-3]):[0-5]\d:[0-5]\d(?:\.\d+)?(?:[Zz]|[+-](?:[01]\d|2[0-3]):[0-5]\d)$")
DATETIME_RE = re.compile(
    r"^\d{4}-\d{2}-\d{2}[Tt ](?:[01]\d|2[0-3]):[0-5]\d:[0-5]\d(?:\.\d+)?"
    r"(?:[Zz]|[+-](?:[01]\d|2[0-3]):[0-5]\d)$")
DURATION_RE = re.compile(
    r"^P(?:(?:\d+W)|(?:(?:\d+Y)?(?:\d+M)?(?:\d+D)?"
    r"(?:T(?:\d+H)?(?:\d+M)?(?:\d+(?:\.\d+)?S)?)?))$")
EMAIL_RE = re.compile(r"^[^@\s]+@[^@\s]+\.[^@\s]+$")
HOSTNAME_RE = re.compile(
    r"^(?=.{1,253}$)(?!-)[A-Za-z0-9-]{1,63}(?<!-)(?:\.(?!-)[A-Za-z0-9-]{1,63}(?<!-))*$")
UUID_RE = re.compile(
    r"^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-"
    r"[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$")
JSON_POINTER_RE = re.compile(r"^(?:/(?:[^~]|~[01])*)*$")
REL_JSON_POINTER_RE = re.compile(r"^(?:0|[1-9]\d*)(?:#|(?:/(?:[^~]|~[01])*)*)$")
URI_RE = re.compile(r"^[A-Za-z][A-Za-z0-9+.-]*:[^\s]*$")


class SchemaError(ValueError):
    """Malformed schema, unresolved reference or unsupported construct."""


def _json_equal(a, b) -> bool:
    if isinstance(a, bool) or isinstance(b, bool):
        return isinstance(a, bool) and isinstance(b, bool) and a == b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        if math.isnan(a) or math.isnan(b):
            return False
        return a == b
    if type(a) is not type(b):
        return False
    if isinstance(a, dict):
        if len(a) != len(b):
            return False
        return all(k in b and _json_equal(v, b[k]) for k, v in a.items())
    if isinstance(a, list):
        return len(a) == len(b) and all(_json_equal(x, y) for x, y in zip(a, b))
    return a == b


def _is_type(inst, t: str) -> bool:
    if t == "object":
        return isinstance(inst, dict)
    if t == "array":
        return isinstance(inst, list)
    if t == "string":
        return isinstance(inst, str)
    if t == "boolean":
        return isinstance(inst, bool)
    if t == "null":
        return inst is None
    if t == "integer":
        if isinstance(inst, bool):
            return False
        if isinstance(inst, int):
            return True
        if isinstance(inst, float) and math.isfinite(inst):
            return inst.is_integer()
        return False
    if t == "number":
        return isinstance(inst, (int, float)) and not isinstance(inst, bool)
    raise SchemaError(f"unknown type '{t}'")


def _check_format(fmt: str, value: str) -> bool:
    if fmt == "date":
        if DATE_RE.match(value) is None:
            return False
        try:
            y, m, d = value.split("-")
            date(int(y), int(m), int(d))
        except ValueError:
            return False
        return True
    if fmt == "time":
        return TIME_RE.match(value) is not None
    if fmt == "date-time":
        if DATETIME_RE.match(value) is None:
            return False
        try:
            datetime.fromisoformat(value.replace("z", "+00:00").replace("Z", "+00:00"))
        except ValueError:
            return False
        return True
    if fmt == "duration":
        return DURATION_RE.match(value) is not None
    if fmt == "email":
        return EMAIL_RE.match(value) is not None
    if fmt in ("hostname", "idn-hostname"):
        return HOSTNAME_RE.match(value) is not None
    if fmt == "ipv4":
        try:
            return isinstance(ipaddress.ip_address(value), ipaddress.IPv4Address)
        except ValueError:
            return False
    if fmt == "ipv6":
        try:
            return isinstance(ipaddress.ip_address(value), ipaddress.IPv6Address)
        except ValueError:
            return False
    if fmt in ("uri", "iri"):
        return URI_RE.match(value) is not None
    if fmt in ("uri-reference", "iri-reference"):
        return " " not in value and "\n" not in value and "\r" not in value
    if fmt == "uuid":
        return UUID_RE.match(value) is not None
    if fmt == "regex":
        try:
            re.compile(value)
        except re.error:
            return False
        return True
    if fmt == "json-pointer":
        return JSON_POINTER_RE.match(value) is not None
    if fmt == "relative-json-pointer":
        return REL_JSON_POINTER_RE.match(value) is not None
    return True


def _pointer_parts(pointer: str) -> list:
    if pointer == "":
        return []
    if not pointer.startswith("/"):
        raise SchemaError(f"invalid JSON Pointer '{pointer}'")
    return [p.replace("~1", "/").replace("~0", "~")
            for p in pointer[1:].split("/")]


class Validator:
    """Compiled JSON Schema 2020-12 validator for one root document."""

    def __init__(self, schema, registry: dict | None = None,
                 assert_formats: bool = True):
        if not isinstance(schema, (dict, bool)):
            raise SchemaError("schema must be an object or boolean")
        self.root = schema
        self.assert_formats = assert_formats
        self.resources: dict = {}
        self.anchors: dict = {}
        self.dynamic_anchors: dict = {}
        self._node_base: dict = {}
        self._pattern_cache: dict = {}
        self._indexed: set = set()
        self._active: set = set()
        self._index(schema, "")
        if registry:
            for uri, doc in registry.items():
                if not isinstance(doc, (dict, bool)):
                    raise SchemaError(f"registry entry '{uri}' is not a schema")
                base = urldefrag(str(uri))[0]
                self._index(doc, base, root_uri=base)

    def _index(self, node, base: str, root_uri: str | None = None):
        key = id(node)
        if key in self._indexed:
            return
        self._indexed.add(key)
        if isinstance(node, dict):
            if isinstance(node.get("$id"), str):
                new_base = urljoin(base, node["$id"]) if base else node["$id"]
                new_base = urldefrag(new_base)[0]
                base = new_base
                self.resources.setdefault(base, node)
            elif root_uri is not None and (base not in self.resources):
                self.resources[base] = node
            self._node_base[key] = base
            if isinstance(node.get("$anchor"), str):
                self.anchors.setdefault((base, node["$anchor"]), node)
            if isinstance(node.get("$dynamicAnchor"), str):
                self.dynamic_anchors.setdefault((base, node["$dynamicAnchor"]), node)
            for val in node.values():
                if isinstance(val, (dict, list)):
                    self._index(val, base, root_uri)
        elif isinstance(node, list):
            for val in node:
                if isinstance(val, (dict, list)):
                    self._index(val, base, root_uri)

    def _ref_base(self, ref: str, base: str) -> str:
        return urljoin(base, ref) if base else ref

    def _resource(self, uri: str):
        if uri in self.resources:
            return self.resources[uri], uri
        if uri == "" and self.root is not None:
            return self.root, ""
        raise SchemaError(
            f"unresolved $ref target '{uri}' (not in document or registry)")

    def _resolve_pointer(self, resource, pointer: str):
        node = resource
        for part in _pointer_parts(pointer):
            if isinstance(node, dict):
                if part not in node:
                    raise SchemaError(f"$ref pointer '/{part}' not found")
                node = node[part]
            elif isinstance(node, list):
                if not part.isdigit() or int(part) >= len(node):
                    raise SchemaError(f"$ref pointer '/{part}' not found")
                node = node[int(part)]
            else:
                raise SchemaError(f"$ref pointer '/{part}' not found")
        return node

    def _resolve_ref(self, ref: str, base: str, dynamic_scope: tuple,
                     dynamic: bool):
        if not isinstance(ref, str):
            raise SchemaError("$ref must be a string")
        target = self._ref_base(ref, base)
        target_uri, frag = urldefrag(target)
        resource, res_base = self._resource(target_uri)
        if not frag:
            node = resource
        else:
            decoded = unquote(frag)
            if decoded.startswith("/"):
                node = self._resolve_pointer(resource, decoded)
            else:
                name = decoded
                if dynamic:
                    for scope_base in dynamic_scope:
                        cand = self.dynamic_anchors.get((scope_base, name))
                        if cand is not None:
                            node = cand
                            return node, scope_base
                node = self.anchors.get((res_base, name))
                if node is None:
                    node = self.dynamic_anchors.get((res_base, name))
                if node is None:
                    raise SchemaError(
                        f"unresolved $ref anchor '#{name}' in '{target_uri or '$'}'")
                return node, res_base
        node_base = self._node_base.get(id(node), res_base)
        return node, node_base

    def _pattern(self, pattern: str):
        rx = self._pattern_cache.get(pattern)
        if rx is None:
            try:
                rx = re.compile(pattern)
            except re.error as exc:
                raise SchemaError(f"invalid schema pattern '{pattern}': {exc}") from exc
            self._pattern_cache[pattern] = rx
        return rx

    def validate(self, instance) -> list:
        errors: list = []
        self._active = set()
        self._eval(instance, self.root, self._node_base.get(id(self.root), ""),
                   "$", (self._node_base.get(id(self.root), ""),), errors)
        return errors

    def is_valid(self, instance) -> bool:
        return not self.validate(instance)

    # -- evaluation ---------------------------------------------------------
    def _eval(self, inst, schema, base, path, scope, errors):
        """Validate inst; returns evaluated annotations {'props','items'}."""
        props_eval: set = set()
        items_eval: set = set()
        if schema is True:
            return {"props": props_eval, "items": items_eval}
        if schema is False:
            errors.append((path, "value is not allowed by false schema"))
            return {"props": props_eval, "items": items_eval}
        if not isinstance(schema, dict):
            raise SchemaError(f"schema at {path} must be an object or boolean")

        if isinstance(schema.get("$id"), str):
            new_base = self._ref_base(schema["$id"], base)
            new_base = urldefrag(new_base)[0]
            if new_base != base:
                base = new_base
        if not scope or scope[-1] != base:
            scope = scope + (base,)

        guard = (id(schema), id(inst))
        if guard in self._active:
            raise SchemaError("cyclic $ref without instance progress")
        self._active.add(guard)
        try:
            self._eval_body(inst, schema, base, path, scope, errors,
                            props_eval, items_eval)
        finally:
            self._active.discard(guard)
        return {"props": props_eval, "items": items_eval}

    def _merge_annotations(self, dst, src):
        dst["props"].update(src["props"])
        dst["items"].update(src["items"])

    def _eval_body(self, inst, schema, base, path, scope, errors,
                   props_eval, items_eval):
        # References (in 2020-12, siblings of $ref are evaluated too).
        for ref_key, dynamic in (("$ref", False), ("$dynamicRef", True)):
            if ref_key in schema:
                ref = schema[ref_key]
                node, node_base = self._resolve_ref(ref, base, scope, dynamic)
                before = len(errors)
                res = self._eval(inst, node, node_base, path, scope, errors)
                if len(errors) == before:
                    self._merge_annotations({"props": props_eval, "items": items_eval}, res)

        # type + non-finite guard
        t = schema.get("type")
        if t is not None:
            types = t if isinstance(t, list) else [t]
            if not types or not all(isinstance(x, str) for x in types):
                raise SchemaError("'type' must be a string or array of strings")
            if not any(_is_type(inst, one) for one in types):
                errors.append((path, f"expected type {'/'.join(types)}, "
                                     f"got {type(inst).__name__}"))
                return
        if isinstance(inst, float) and not math.isfinite(inst):
            errors.append((path, "non-finite number"))
            return

        # const / enum
        if "const" in schema:
            if not _json_equal(inst, schema["const"]):
                errors.append((path, f"expected const {schema['const']!r}"))
        if "enum" in schema:
            enum = schema["enum"]
            if not isinstance(enum, list):
                raise SchemaError("'enum' must be an array")
            if not any(_json_equal(inst, val) for val in enum):
                errors.append((path, f"value {inst!r} not in enum {enum!r}"))

        # numeric keywords
        if isinstance(inst, (int, float)) and not isinstance(inst, bool):
            if "multipleOf" in schema:
                m = schema["multipleOf"]
                if not isinstance(m, (int, float)) or isinstance(m, bool) or m <= 0:
                    raise SchemaError("'multipleOf' must be a number > 0")
                q = float(inst) / float(m)
                if not math.isfinite(q) or abs(q - round(q)) > 1e-9 * max(1.0, abs(q)):
                    errors.append((path, f"{inst} is not a multiple of {m}"))
            if "minimum" in schema and inst < schema["minimum"]:
                errors.append((path, f"{inst} < minimum {schema['minimum']}"))
            if "maximum" in schema and inst > schema["maximum"]:
                errors.append((path, f"{inst} > maximum {schema['maximum']}"))
            if "exclusiveMinimum" in schema and inst <= schema["exclusiveMinimum"]:
                errors.append((path, f"{inst} <= exclusiveMinimum "
                                     f"{schema['exclusiveMinimum']}"))
            if "exclusiveMaximum" in schema and inst >= schema["exclusiveMaximum"]:
                errors.append((path, f"{inst} >= exclusiveMaximum "
                                     f"{schema['exclusiveMaximum']}"))

        # string keywords
        if isinstance(inst, str):
            if "minLength" in schema and len(inst) < schema["minLength"]:
                errors.append((path, f"string shorter than {schema['minLength']}"))
            if "maxLength" in schema and len(inst) > schema["maxLength"]:
                errors.append((path, f"string longer than {schema['maxLength']}"))
            if "pattern" in schema:
                pat = schema["pattern"]
                if self._pattern(pat).search(inst) is None:
                    errors.append((path, f"string does not match pattern {pat}"))
            if self.assert_formats and "format" in schema:
                fmt = schema["format"]
                if isinstance(fmt, str) and not _check_format(fmt, inst):
                    if fmt == "date":
                        errors.append((path, "invalid date format "
                                             "(expected YYYY-MM-DD)"))
                    else:
                        errors.append((path, f"string does not match format '{fmt}'"))

        # array keywords
        if isinstance(inst, list):
            if "minItems" in schema and len(inst) < schema["minItems"]:
                errors.append((path, f"array has {len(inst)} items < "
                                     f"minItems {schema['minItems']}"))
            if "maxItems" in schema and len(inst) > schema["maxItems"]:
                errors.append((path, f"array has {len(inst)} items > "
                                     f"maxItems {schema['maxItems']}"))
            if schema.get("uniqueItems"):
                for i in range(len(inst)):
                    dup = False
                    for j in range(i):
                        if _json_equal(inst[i], inst[j]):
                            dup = True
                            break
                    if dup:
                        errors.append((path, "array items are not unique"))
                        break
            prefix = schema.get("prefixItems")
            if prefix is not None:
                if not isinstance(prefix, list):
                    raise SchemaError("'prefixItems' must be an array")
                for i, sub in enumerate(prefix[:len(inst)]):
                    self._eval(inst[i], sub, base, f"{path}[{i}]",
                               scope, errors)
                    items_eval.add(i)
            items_schema = schema.get("items")
            if isinstance(items_schema, list):
                if prefix is None:
                    prefix_list = items_schema
                    for i, sub in enumerate(prefix_list[:len(inst)]):
                        self._eval(inst[i], sub, base, f"{path}[{i}]",
                                   scope, errors)
                        items_eval.add(i)
                    items_schema = None
                else:
                    raise SchemaError("'items' array is not valid with 'prefixItems'")
            if items_schema is not None:
                start = len(prefix) if isinstance(prefix, list) else 0
                for i in range(start, len(inst)):
                    self._eval(inst[i], items_schema, base, f"{path}[{i}]",
                               scope, errors)
                    items_eval.add(i)
            if "contains" in schema:
                matched = []
                for i, item in enumerate(inst):
                    probe: list = []
                    self._eval(item, schema["contains"], base,
                               f"{path}[{i}]", scope, probe)
                    if not probe:
                        matched.append(i)
                min_c = schema.get("minContains", 1)
                max_c = schema.get("maxContains")
                bad = len(matched) < min_c or (
                    max_c is not None and len(matched) > max_c)
                if bad:
                    errors.append(
                        (path, f"array has {len(matched)} item(s) matching "
                               f"'contains' (expected "
                               f"{min_c}..{max_c if max_c is not None else 'n'})"))
                for i in matched:
                    items_eval.add(i)

        # object keywords
        if isinstance(inst, dict):
            if "minProperties" in schema and len(inst) < schema["minProperties"]:
                errors.append((path, f"object has {len(inst)} properties < "
                                     f"minProperties {schema['minProperties']}"))
            if "maxProperties" in schema and len(inst) > schema["maxProperties"]:
                errors.append((path, f"object has {len(inst)} properties > "
                                     f"maxProperties {schema['maxProperties']}"))
            for req in schema.get("required", []):
                if req not in inst:
                    errors.append((path, f"missing required property '{req}'"))
            props_schema = schema.get("properties")
            if props_schema is not None and not isinstance(props_schema, dict):
                raise SchemaError("'properties' must be an object")
            props_schema = props_schema or {}
            for key, sub in props_schema.items():
                if key in inst:
                    self._eval(inst[key], sub, base, f"{path}.{key}",
                               scope, errors)
                    props_eval.add(key)
            pat_props = schema.get("patternProperties")
            if pat_props is not None and not isinstance(pat_props, dict):
                raise SchemaError("'patternProperties' must be an object")
            for pat, sub in (pat_props or {}).items():
                rx = self._pattern(pat)
                for key, val in inst.items():
                    if rx.search(key) is not None:
                        self._eval(val, sub, base, f"{path}.{key}",
                                   scope, errors)
                        props_eval.add(key)
            if "additionalProperties" in schema:
                add_schema = schema["additionalProperties"]
                matched_any = set(props_schema.keys())
                for pat in (pat_props or {}):
                    rx = self._pattern(pat)
                    for key in inst:
                        if rx.search(key) is not None:
                            matched_any.add(key)
                for key, val in inst.items():
                    if key in matched_any:
                        continue
                    if add_schema is False:
                        errors.append((f"{path}.{key}",
                                       f"additional property '{key}' is not allowed"))
                    else:
                        self._eval(val, add_schema, base, f"{path}.{key}",
                                   scope, errors)
                        props_eval.add(key)
            if "propertyNames" in schema:
                for key in inst:
                    probe: list = []
                    self._eval(key, schema["propertyNames"], base,
                               f"{path}.{key}", scope, probe)
                    if probe:
                        errors.extend(probe)
            dep_req = schema.get("dependentRequired")
            if dep_req is not None:
                if not isinstance(dep_req, dict):
                    raise SchemaError("'dependentRequired' must be an object")
                for key, reqs in dep_req.items():
                    if key in inst:
                        for req in reqs:
                            if req not in inst:
                                errors.append(
                                    (path, f"missing required property '{req}' "
                                           f"(dependent of '{key}')"))
            dep_sch = schema.get("dependentSchemas")
            if dep_sch is not None:
                if not isinstance(dep_sch, dict):
                    raise SchemaError("'dependentSchemas' must be an object")
                for key, sub in dep_sch.items():
                    if key in inst:
                        before = len(errors)
                        res = self._eval(inst, sub, base, path, scope, errors)
                        if len(errors) == before:
                            self._merge_annotations(
                                {"props": props_eval, "items": items_eval}, res)

        # composition keywords
        if "allOf" in schema:
            branches = schema["allOf"]
            if not isinstance(branches, list):
                raise SchemaError("'allOf' must be an array")
            for sub in branches:
                before = len(errors)
                res = self._eval(inst, sub, base, path, scope, errors)
                if len(errors) == before:
                    self._merge_annotations(
                        {"props": props_eval, "items": items_eval}, res)
        if "anyOf" in schema:
            branches = schema["anyOf"]
            if not isinstance(branches, list) or not branches:
                raise SchemaError("'anyOf' must be a non-empty array")
            results = []
            for sub in branches:
                probe: list = []
                res = self._eval(inst, sub, base, path, scope, probe)
                results.append((probe, res))
            valid = [r for r in results if not r[0]]
            if not valid:
                if results:
                    shortest = min(results, key=lambda r: len(r[0]))[0]
                    errors.extend(shortest or [(path, "value does not match anyOf schema")])
                else:
                    errors.append((path, "value does not match anyOf schema"))
            else:
                for _probe, res in valid:
                    self._merge_annotations(
                        {"props": props_eval, "items": items_eval}, res)
        if "oneOf" in schema:
            branches = schema["oneOf"]
            if not isinstance(branches, list) or not branches:
                raise SchemaError("'oneOf' must be a non-empty array")
            results = []
            for sub in branches:
                probe: list = []
                res = self._eval(inst, sub, base, path, scope, probe)
                results.append((probe, res))
            matched = [r for r in results if not r[0]]
            if len(matched) == 0:
                if results:
                    shortest = min((r[0] for r in results), key=len)
                    errors.extend(shortest or
                                  [(path, "value does not match oneOf schema")])
                else:
                    errors.append((path, "value does not match oneOf schema"))
            elif len(matched) > 1:
                errors.append((path, "value matches more than one oneOf schema branch"))
            else:
                self._merge_annotations(
                    {"props": props_eval, "items": items_eval}, matched[0][1])
        if "not" in schema:
            probe: list = []
            self._eval(inst, schema["not"], base, path, scope, probe)
            if not probe:
                errors.append((path, "value must not match 'not' schema"))
        if "if" in schema:
            probe: list = []
            if_res = self._eval(inst, schema["if"], base, path, scope, probe)
            if not probe:
                self._merge_annotations(
                    {"props": props_eval, "items": items_eval}, if_res)
                if "then" in schema:
                    before = len(errors)
                    res = self._eval(inst, schema["then"], base, path, scope, errors)
                    if len(errors) == before:
                        self._merge_annotations(
                            {"props": props_eval, "items": items_eval}, res)
            elif "else" in schema:
                before = len(errors)
                res = self._eval(inst, schema["else"], base, path, scope, errors)
                if len(errors) == before:
                    self._merge_annotations(
                        {"props": props_eval, "items": items_eval}, res)

        # unevaluated keywords (last, after annotations from all others)
        if isinstance(inst, dict) and "unevaluatedProperties" in schema:
            sub = schema["unevaluatedProperties"]
            for key, val in inst.items():
                if key in props_eval:
                    continue
                if sub is False:
                    errors.append((path, f"unevaluated property '{key}' is not allowed"))
                else:
                    self._eval(val, sub, base, f"{path}.{key}", scope, errors)
                props_eval.add(key)
        if isinstance(inst, list) and "unevaluatedItems" in schema:
            sub = schema["unevaluatedItems"]
            for i, val in enumerate(inst):
                if i in items_eval:
                    continue
                if sub is False:
                    errors.append((f"{path}[{i}]",
                                   "unevaluated item is not allowed"))
                else:
                    self._eval(val, sub, base, f"{path}[{i}]", scope, errors)
                items_eval.add(i)


def validate(instance, schema, registry: dict | None = None,
             assert_formats: bool = True) -> list:
    """Validate an instance; returns a list of (path, message) tuples."""
    return Validator(schema, registry=registry,
                     assert_formats=assert_formats).validate(instance)
