# SPDX-License-Identifier: MIT
"""Registry of procedural mesh generators (mt_meshgen-1.0)."""
from __future__ import annotations

from .meshlib import MeshBuilder
from . import meshbase as mb
from . import meshind as mi
from . import meshind2 as mi2


def _weeds(params, b):
    mi2.gen_weeds(params, b)


def _rubble(params, b):
    mi2.gen_rubble(params, b)


def _prop(item):
    def fn(params, b):
        mi2.gen_prop_kit(params, b, fixed_item=item)
    return fn


class MeshTypeDef:
    def __init__(self, fn, default_format=1, allowed=None, generator_name=None,
                 fixed_item=None):
        self.fn = fn
        self.default_format = default_format
        self.allowed = set(allowed) if allowed is not None else None
        self.generator_name = generator_name
        self.fixed_item = fixed_item


BASE_COMMON = {"tile_m"}

MESH_TYPES = {
    "quad": MeshTypeDef(mb.gen_quad, 1, {
        "width_m", "height_m", "width", "height", "size_m", "size",
        "axis", "plane", "orientation", "two_sided", "tile_m"}),
    "box": MeshTypeDef(mb.gen_box, 1, {
        "size_m", "size", "width_m", "height_m", "depth_m", "width",
        "height", "depth", "anchor", "tile_m"}),
    "pole": MeshTypeDef(mb.gen_pole, 1, {
        "radius_m", "radius", "height_m", "height", "length_m", "sides",
        "cap", "tile_m"}),
    "terrain": MeshTypeDef(mb.gen_terrain, 0, {
        "origin_m", "origin", "size_m", "size", "base_y_m", "base_y",
        "amp_m", "amp", "feature_m", "feature", "freq", "frequency",
        "octaves", "gain", "ridged_mix", "flatten", "flatten_zones",
        "cells", "resolution", "tile_m", "seed"}),
    "gate": MeshTypeDef(mb.gen_gate, 1, {
        "shape", "inner_size", "width_m", "width", "height_m", "height",
        "frame", "thickness_m", "depth_m", "feet", "pole", "radius_m",
        "length_m", "sides", "banner", "width_ratio", "number_plate",
        "arrow", "size_m", "placement", "lights", "strip_width_m",
        "segments", "hoop_segments", "arc_segments", "uv", "vertex_color",
        "tile_m", "lightmap_density_lpm", "pad_texels", "ao_strength",
        "number", "plate"}),
    "container": MeshTypeDef(mb.gen_container, 1, {
        "size_m", "size", "length_m", "length", "height_m", "height",
        "width_m", "width", "tile_m", "doors", "panels",
        "corrugation_depth_m"}),
    "ramp": MeshTypeDef(mb.gen_ramp, 1, {
        "width_m", "width", "length_m", "length", "height_m", "height",
        "tile_m", "rails"}),
    "building": MeshTypeDef(mi.gen_building, 0, {
        "footprint_m", "width_m", "width", "length_m", "depth_m", "depth",
        "height_m", "height", "size_m", "size", "module_m", "module",
        "wall_thickness_m", "wall_thickness", "openings", "roof",
        "roof_kind", "roof_thickness_m", "roof_rise_m", "floors", "stairs",
        "trim", "interior", "tile_m", "door", "floor", "floor_thickness_m"}),
    "hangar": MeshTypeDef(mi.gen_hangar, 0, {
        "footprint_m", "width_m", "width", "length_m", "depth_m", "depth",
        "height_m", "height", "size_m", "size", "module_m", "module",
        "wall_thickness_m", "wall_thickness", "openings", "roof",
        "roof_kind", "roof_thickness_m", "roof_rise_m", "floors", "stairs",
        "trim", "interior", "tile_m", "door", "floor", "floor_thickness_m"}),
    "flag": MeshTypeDef(mb.gen_flag, 1, {
        "width_m", "width", "height_m", "height", "cols", "rows",
        "top_color", "bottom_color", "tile_m"}),
    "banner": MeshTypeDef(mb.gen_banner, 1, {
        "width_m", "width", "height_m", "height", "rods", "tile_m"}),
    "tree": MeshTypeDef(mb.gen_tree, 1, {
        "trunk_radius_m", "trunk_radius", "trunk_height_m", "trunk_height",
        "canopy_radius_m", "canopy_radius", "blobs", "sides", "style",
        "tile_m", "seed"}),
    "bush": MeshTypeDef(mb.gen_bush, 1, {
        "radius_m", "radius", "blobs", "tile_m", "seed"}),
    "frame": MeshTypeDef(mi.gen_frame, 0, {
        "footprint_m", "width_m", "width", "length_m", "depth_m", "depth",
        "height_m", "height", "size_m", "floors", "columns_x", "columns_z",
        "columns", "openings", "column_size_m", "column_thickness_m",
        "slab_thickness_m", "slab_opening_m", "opening_m", "beams",
        "tile_m"}),
    "scaffold": MeshTypeDef(mi.gen_scaffold, 0, {
        "width_m", "width", "length_m", "length", "height_m", "height",
        "bay_m", "sides", "pole_radius_m", "decks", "deck_levels",
        "levels", "levels_m", "tile_m"}),
    "silo": MeshTypeDef(mi.gen_silo, 0, {
        "radius_m", "radius", "height_m", "height", "sides",
        "platform_y_m", "platform", "tile_m", "ladder"}),
    "pipe": MeshTypeDef(mi.gen_pipe, 0, {
        "radius_m", "radius", "length_m", "length", "sides", "axis",
        "cap", "caps", "tile_m"}),
    "pipe_rack": MeshTypeDef(mi.gen_pipe_rack, 0, {
        "length_m", "length", "pipe_radius_m", "radius_m", "pipe_diameter_m",
        "pipe_y_m", "height_m", "pipe_count", "pipes", "pipe_spacing_m",
        "support_spacing_m", "sides", "tile_m"}),
    "tower_crane": MeshTypeDef(mi2.gen_tower_crane, 0, {
        "mast_size_m", "mast_height_m", "mast_height", "height_m",
        "jib_length_m", "jib_length", "counter_jib_m", "counter_jib",
        "jib_y_m", "tile_m"}),
    "arch_portal": MeshTypeDef(mi2.gen_arch_portal, 0, {
        "size_m", "width_m", "width", "height_m", "height", "depth_m",
        "depth", "opening", "opening_width_m", "opening_width",
        "opening_height_m", "opening_height", "tile_m", "trim_height_m",
        "buttress_m"}),
    "fence": MeshTypeDef(mi2.gen_fence, 0, {
        "height_m", "height", "section_m", "post_size_m", "post_radius_m",
        "tile_m", "width_m", "depth_m", "size_m", "length_m", "length",
        "perimeter", "closed"}),
    "perimeter": MeshTypeDef(mi2.gen_fence, 0, {
        "height_m", "height", "section_m", "post_size_m", "post_radius_m",
        "tile_m", "width_m", "depth_m", "size_m", "length_m", "length",
        "perimeter", "closed"}),
    "ground_slab": MeshTypeDef(mi2.gen_ground_slab, 0, {
        "width_m", "width", "depth_m", "depth", "size_m", "size",
        "thickness_m", "thickness", "cells_x", "cells_z", "tile_m"}),
    "prop_kit": MeshTypeDef(mi2.gen_prop_kit, 1, {
        "item", "kind", "size_m", "size", "width_m", "width", "height_m",
        "height", "depth_m", "depth", "length_m", "length", "radius_m",
        "radius", "sides", "arm_m", "tile_m"}),
    "weeds": MeshTypeDef(_weeds, 1, {
        "width_m", "width", "height_m", "height", "cards", "tile_m"}),
    "rubble": MeshTypeDef(_rubble, 1, {
        "seed", "count", "pieces", "radius_m", "spread_m", "size_m",
        "piece_size_m", "tile_m"}),
}

for _item in ("crate", "barrel", "pallet", "cone", "light_pole",
              "light_tower", "trailer", "generator", "barrier"):
    MESH_TYPES[_item] = MeshTypeDef(
        _prop(_item), 1,
        {"size_m", "size", "width_m", "width", "height_m", "height",
         "depth_m", "depth", "length_m", "length", "radius_m", "radius",
         "sides", "arm_m", "tile_m"},
        generator_name="prop_kit:" + _item, fixed_item=_item)

for _td in MESH_TYPES.values():
    if _td.allowed is not None:
        _td.allowed |= {"lods", "ratios"}


def generate_mesh(mesh_type: str, params: dict, seed: int, lod_count: int = 3,
                  vertex_format=None, budget_tris_lod0=None):
    if mesh_type not in MESH_TYPES:
        raise ValueError("unknown mesh type %r" % (mesh_type,))
    td = MESH_TYPES[mesh_type]
    params = params if isinstance(params, dict) else {}
    if td.allowed is not None:
        unknown = sorted(set(params.keys()) - td.allowed)
        if unknown:
            raise ValueError("unknown parameter(s) for %s: %s"
                             % (mesh_type, ", ".join(unknown)))
    vfmt = td.default_format if vertex_format is None else int(vertex_format)
    b = MeshBuilder(vertex_format=vfmt)
    b._seed = int(seed) & 0xFFFFFFFF
    if mesh_type == "terrain":
        td.fn(params, b, lod_count=lod_count)
    else:
        td.fn(params, b)
    return b
