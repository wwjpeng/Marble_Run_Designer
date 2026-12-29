"""Marble Run Maker (MRM) - Blender Companion Bridge Add-on.

1 Blender meter == 1 MRM grid unit.
Even-integer 1m x 1m connection port snapping & Z-up <-> Y-up conversion.
"""

bl_info = {
    "name": "MRM Blender Bridge",
    "author": "Marble Run Maker Contributors",
    "version": (0, 1, 0),
    "blender": (3, 6, 0),
    "location": "View3D > Sidebar > MRM Bridge",
    "description": "Export STL/glTF for MRM and import .mrm tracks for Cycles/Eevee",
    "category": "Import-Export",
}

import json
import os

try:
    import bpy
    from bpy.props import StringProperty, BoolProperty
except ImportError:
    bpy = None


def z_up_to_y_up(v):
    return (v[0], v[2], -v[1])


def y_up_to_z_up(v):
    return (v[0], -v[2], v[1])


def snap_even_integer(v):
    return (round(v[0] / 2.0) * 2.0, round(v[1] / 2.0) * 2.0, round(v[2] / 2.0) * 2.0)


def load_mrm_tracks(mrm_path):
    with open(mrm_path, "r", encoding="utf-8") as f:
        data = json.load(f)
    tracks = []
    for obj in data.get("objects", []):
        if obj.get("type") in ("track", "treadmill"):
            tr = obj.get("track", {})
            tracks.append({
                "uuid": obj.get("uuid", ""),
                "start": y_up_to_z_up(tr.get("start_pos", [0, 0, 0])),
                "finish": y_up_to_z_up(tr.get("finish_pos", [5, 0, 0])),
            })
    return tracks


if bpy is not None:
    class MRM_OT_export_stl(bpy.types.Operator):
        bl_idname = "mrm.export_stl"
        bl_label = "Export Selected to MRM STL"
        filepath: StringProperty(subtype="FILE_PATH", default="mrm_part.stl")
        snap_ports: BoolProperty(name="Snap to 2m Even Grid", default=True)

        def execute(self, context):
            if self.snap_ports and context.active_object:
                context.active_object.location = snap_even_integer(context.active_object.location)
            bpy.ops.wm.stl_export(filepath=self.filepath, export_selected_objects=True, global_scale=1.0)
            self.report({"INFO"}, f"Exported MRM STL: {self.filepath}")
            return {"FINISHED"}

    class MRM_OT_import_mrm(bpy.types.Operator):
        bl_idname = "mrm.import_mrm"
        bl_label = "Import .mrm Tracks"
        filepath: StringProperty(subtype="FILE_PATH", default="scene.mrm")

        def execute(self, context):
            tracks = load_mrm_tracks(self.filepath)
            self.report({"INFO"}, f"Loaded {len(tracks)} tracks from {self.filepath}")
            return {"FINISHED"}

    class MRM_PT_bridge_panel(bpy.types.Panel):
        bl_label = "MRM Bridge"
        bl_idname = "MRM_PT_bridge_panel"
        bl_space_type = "VIEW_3D"
        bl_region_type = "UI"
        bl_category = "MRM Bridge"

        def draw(self, context):
            layout = self.layout
            layout.operator("mrm.export_stl")
            layout.operator("mrm.import_mrm")


def register():
    if bpy is not None:
        bpy.utils.register_class(MRM_OT_export_stl)
        bpy.utils.register_class(MRM_OT_import_mrm)
        bpy.utils.register_class(MRM_PT_bridge_panel)


def unregister():
    if bpy is not None:
        bpy.utils.unregister_class(MRM_PT_bridge_panel)
        bpy.utils.unregister_class(MRM_OT_import_mrm)
        bpy.utils.unregister_class(MRM_OT_export_stl)
