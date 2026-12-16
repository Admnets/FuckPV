# SPDX-License-Identifier: MIT
"""mtgen - deterministic procedural content generators for FuckPV (T-044).

Pure Python 3.11+ standard library.  Texture and mesh generators never use
``time``, ``random``, ``secrets``, ``uuid``, ``math`` (procedural math is
fixed-point/Taylor), ``os.urandom``, ``os.getenv`` or the builtin ``hash()``.
"""
__all__ = ["texspec", "meshspec"]
