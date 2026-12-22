"""Create the Blender scene or export its mesh for the headless renderer."""

import json
import sys
from pathlib import Path

import bpy
from mathutils import Vector


def material(name, rgb):
    item = bpy.data.materials.new(name)
    item.diffuse_color = (*rgb, 1)
    return item


def cylinder(name, radius, depth, z, color):
    bpy.ops.mesh.primitive_cylinder_add(
        vertices=96, radius=radius, depth=depth, location=(0, 0, z)
    )
    item = bpy.context.object
    item.name = name
    item.data.materials.append(color)
    return item


def make_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    gold = material("Gold alloy", (0.82, 0.47, 0.14))
    heads = material("Heads enamel", (0.07, 0.33, 0.29))
    tails = material("Tails enamel", (0.40, 0.10, 0.07))
    slate = material("Slate ground", (0.12, 0.15, 0.20))

    coin = cylinder("Coin", 0.34, 0.074, 0, gold)
    bevel = coin.modifiers.new("Rounded rim", "BEVEL")
    bevel.width = 0.008
    bevel.segments = 3
    coin.rotation_mode = "QUATERNION"

    for sign, digit, color in [(1, "1", heads), (-1, "0", tails)]:
        disc = cylinder(f"{digit} enamel", 0.285, 0.003, sign * 0.0365, color)
        disc.parent = coin
        if digit == "1":
            # A wide foot and angled flag distinguish 1 at any landed rotation.
            outline = [(-0.087, -0.116), (0.087, -0.116), (0.087, -0.080),
                       (0.025, -0.080), (0.025, 0.132), (-0.012, 0.132),
                       (-0.086, 0.080), (-0.062, 0.048), (-0.025, 0.074),
                       (-0.025, -0.080), (-0.087, -0.080)]
            mesh = bpy.data.meshes.new("One stamp")
            mesh.from_pydata([(x, y, 0) for x, y in outline], [], [list(range(len(outline)))])
            label = bpy.data.objects.new("One stamp", mesh)
            scene.collection.objects.link(label)
            label.location.z = 0.039
        else:
            bpy.ops.object.text_add(location=(0, 0, -0.0382))
            label = bpy.context.object
            label.rotation_euler.x = 3.141592653589793
            label.data.body = digit
            label.data.align_x = "CENTER"
            label.data.align_y = "CENTER"
            label.data.size = 0.39
            label.data.extrude = 0.001
        label.name = f"{digit} face"
        label.parent = coin
        label.data.materials.append(gold)
    coin.location.z = 0.75

    bpy.ops.mesh.primitive_plane_add(size=200)
    ground = bpy.context.object
    ground.name = "Ground"
    ground.data.materials.append(slate)

    bpy.ops.object.camera_add(location=(2.8, -4.7, 4.0))
    camera = bpy.context.object
    target = Vector((0, 0, 0.78))
    camera.rotation_euler = (target - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera.data.type = "ORTHO"
    camera.data.ortho_scale = 3.65
    scene.camera = camera

    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "MATERIAL"
    scene.display.shading.show_shadows = True
    scene.display.shading.show_cavity = True
    scene.display.render_aa = "8"
    scene.render.resolution_x = 640
    scene.render.resolution_y = 480
    scene.render.resolution_percentage = 100
    scene.render.fps = 30
    scene.render.filepath = ""
    return scene, coin


def export_mesh(destination):
    scene = bpy.context.scene
    coin = scene.objects["Coin"]
    bpy.context.view_layer.update()
    depsgraph = bpy.context.evaluated_depsgraph_get()

    def values(vector):
        return [round(value, 6) for value in vector]

    meshes = []
    for obj in [coin, *coin.children]:
        evaluated = obj.evaluated_get(depsgraph)
        mesh = evaluated.to_mesh()
        transform = coin.matrix_world.inverted() @ evaluated.matrix_world
        orientation = transform.to_3x3()
        meshes.append({
            "side": 0 if obj == coin else (1 if obj.location.z > 0 else -1),
            "layer": 0 if obj == coin else (1 if obj.name.endswith("enamel") else 2),
            "color": values(mesh.materials[0].diffuse_color[:3]),
            "vertices": [values(transform @ v.co) for v in mesh.vertices],
            "faces": [[list(p.vertices), values(orientation @ p.normal)]
                      for p in mesh.polygons],
        })
        evaluated.to_mesh_clear()
    camera = scene.camera
    destination.write_text(json.dumps({
        "meshes": sorted(meshes, key=lambda mesh: mesh["layer"]),
        "ground": values(bpy.data.materials["Slate ground"].diffuse_color[:3]),
        "camera": [values(camera.rotation_euler.to_matrix().col[i]) for i in range(3)],
        "target_height": 0.78,
        "scale": camera.data.ortho_scale,
    }, separators=(",", ":")), encoding="utf-8")


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1 :]
    if len(args) == 1:
        make_scene()
        bpy.context.preferences.filepaths.save_version = 0
        bpy.ops.wm.save_as_mainfile(filepath=str(Path(args[0]).resolve()))
    elif len(args) == 2 and args[0] == "--export-mesh":
        export_mesh(Path(args[1]))
    else:
        raise SystemExit("expected a .blend output path or --export-mesh OUTPUT.json")
