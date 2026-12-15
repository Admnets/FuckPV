#!/usr/bin/env python3
"""mtlvl_hash.py — deterministic primitives for the .mtlvl toolchain (T-009).

Pure stdlib: xxHash64/xxHash32 (seed 0, per spec), FNV-1a64, canonical JSON
(keys sorted, no whitespace, numbers in %.9g form, UTF-8, no LF in compact form),
and float32 helpers. No time/rand/OS-dependent data.
"""
from __future__ import annotations

import json
import math
import struct

M64 = (1 << 64) - 1
M32 = (1 << 32) - 1

_P1 = 11400714785074694791
_P2 = 14029467366897019727
_P3 = 1609587929392839161
_P4 = 9650029242287828579
_P5 = 2870177450012600261

_X1 = 2654435761
_X2 = 2246822519
_X3 = 3266489917
_X4 = 668265263
_X5 = 374761393


def _rotl64(x: int, r: int) -> int:
    return ((x << r) | (x >> (64 - r))) & M64


def _rotl32(x: int, r: int) -> int:
    return ((x << r) | (x >> (32 - r))) & M32


def xxh64(data: bytes, seed: int = 0) -> int:
    """xxHash64 (v0.8.x specification), little-endian reads."""
    n = len(data)
    p = 0
    if n >= 32:
        v1 = (seed + _P1 + _P2) & M64
        v2 = (seed + _P2) & M64
        v3 = seed & M64
        v4 = (seed - _P1) & M64
        while p <= n - 32:
            k = int.from_bytes(data[p:p + 8], "little"); p += 8
            v1 = (_rotl64((v1 + k * _P2) & M64, 31) * _P1) & M64
            k = int.from_bytes(data[p:p + 8], "little"); p += 8
            v2 = (_rotl64((v2 + k * _P2) & M64, 31) * _P1) & M64
            k = int.from_bytes(data[p:p + 8], "little"); p += 8
            v3 = (_rotl64((v3 + k * _P2) & M64, 31) * _P1) & M64
            k = int.from_bytes(data[p:p + 8], "little"); p += 8
            v4 = (_rotl64((v4 + k * _P2) & M64, 31) * _P1) & M64
        h = (_rotl64(v1, 1) + _rotl64(v2, 7) + _rotl64(v3, 12) + _rotl64(v4, 18)) & M64
        for v in (v1, v2, v3, v4):
            k = (v * _P2) & M64
            k = (_rotl64(k, 31) * _P1) & M64
            h ^= k
            h = (h * _P1 + _P4) & M64
    else:
        h = (seed + _P5) & M64
    h = (h + n) & M64
    while p <= n - 8:
        k = int.from_bytes(data[p:p + 8], "little")
        k = (_rotl64((k * _P2) & M64, 31) * _P1) & M64
        h ^= k
        h = (_rotl64(h, 27) * _P1 + _P4) & M64
        p += 8
    if p <= n - 4:
        k = int.from_bytes(data[p:p + 4], "little")
        h ^= (k * _P1) & M64
        h = (_rotl64(h, 23) * _P2 + _P3) & M64
        p += 4
    while p < n:
        h ^= (data[p] * _P5) & M64
        h = (_rotl64(h, 11) * _P1) & M64
        p += 1
    h ^= h >> 33
    h = (h * _P2) & M64
    h ^= h >> 29
    h = (h * _P3) & M64
    h ^= h >> 32
    return h & M64


def xxh32(data: bytes, seed: int = 0) -> int:
    """xxHash32 (v0.8.x specification), little-endian reads."""
    n = len(data)
    p = 0
    M = M32
    if n >= 16:
        v1 = (seed + _X1 + _X2) & M
        v2 = (seed + _X2) & M
        v3 = seed & M
        v4 = (seed - _X1) & M
        while p <= n - 16:
            k = int.from_bytes(data[p:p + 4], "little"); p += 4
            v1 = (_rotl32((v1 + k * _X2) & M, 13) * _X1) & M
            k = int.from_bytes(data[p:p + 4], "little"); p += 4
            v2 = (_rotl32((v2 + k * _X2) & M, 13) * _X1) & M
            k = int.from_bytes(data[p:p + 4], "little"); p += 4
            v3 = (_rotl32((v3 + k * _X2) & M, 13) * _X1) & M
            k = int.from_bytes(data[p:p + 4], "little"); p += 4
            v4 = (_rotl32((v4 + k * _X2) & M, 13) * _X1) & M
        h = (_rotl32(v1, 1) + _rotl32(v2, 7) + _rotl32(v3, 12) + _rotl32(v4, 18)) & M
    else:
        h = (seed + _X5) & M
    h = (h + n) & M
    while p <= n - 4:
        k = int.from_bytes(data[p:p + 4], "little")
        h = (h + k * _X3) & M
        h = (_rotl32(h, 17) * _X4) & M
        p += 4
    while p < n:
        h = (h + data[p] * _X5) & M
        h = (_rotl32(h, 11) * _X1) & M
        p += 1
    h ^= h >> 15
    h = (h * _X2) & M
    h ^= h >> 13
    h = (h * _X3) & M
    h ^= h >> 16
    return h & M32


def fnv1a64(data: bytes, seed: int = 14695981039346656037) -> int:
    h = seed & M64
    for b in data:
        h ^= b
        h = (h * 1099511628211) & M64
    return h


def _canon_number(value) -> str:
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float):
        if not math.isfinite(value):
            raise ValueError("non-finite number in canonical JSON")
        s = "%.9g" % value
        return s
    raise TypeError(f"unsupported number type {type(value)!r}")


def _canon_value(value) -> str:
    if value is None:
        return "null"
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, (int, float)):
        return _canon_number(value)
    if isinstance(value, str):
        return json.dumps(value, ensure_ascii=False)
    if isinstance(value, list):
        return "[" + ",".join(_canon_value(v) for v in value) + "]"
    if isinstance(value, dict):
        keys = sorted(value.keys())
        parts = []
        for k in keys:
            if not isinstance(k, str):
                raise TypeError("JSON object keys must be strings")
            parts.append(json.dumps(k, ensure_ascii=False) + ":" + _canon_value(value[k]))
        return "{" + ",".join(parts) + "}"
    raise TypeError(f"unsupported JSON type {type(value)!r}")


def canonical_json(obj) -> bytes:
    """Canonical UTF-8 JSON: keys sorted, no whitespace, %.9g floats, no BOM."""
    return _canon_value(obj).encode("utf-8")


def f32(x) -> float:
    """Round a Python number to IEEE-754 binary32."""
    return struct.unpack("<f", struct.pack("<f", float(x)))[0]


def pack_f32(x) -> bytes:
    v = float(x)
    if not math.isfinite(v):
        raise ValueError("non-finite f32")
    return struct.pack("<f", v)


def is_f32_finite_from_bits(u: int) -> bool:
    return (u & 0x7F800000) != 0x7F800000
