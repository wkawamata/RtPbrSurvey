"""Generate alpha coverage fixtures, kept separate from optical transmission."""

import argparse
import base64
import copy
import json
from pathlib import Path
import struct

from PIL import Image

from transmission_texture_fixture import write_fixture, write_json
from validate_emissive import fixture as write_emissive_fixture

ALPHAS = (0, 64, 128, 255)
PLATE = (.2, .4, .8)


def write_alpha_fixture(folder, factor=1, cutoff=.5, mode="MASK", texture=True, thin=False,
                        backface=False, double_sided=False, layer=None, review=False):
    folder = Path(folder)
    scene = write_fixture(folder, rate=False, tint=False, review=review)
    gltf = json.loads((folder / "panes.gltf").read_text(encoding="utf-8"))
    image = Image.new("RGBA", (16, 16))
    image.putdata([(255, 255, 255, ALPHAS[(y // 8) * 2 + x // 8]) for y in range(16) for x in range(16)])
    image.save(folder / "alpha.png")
    gltf["textures"].append(dict(source=len(gltf["images"])))
    gltf["images"].append(dict(uri="alpha.png"))
    texture_index = len(gltf["textures"]) - 1
    for index in range(3 if review else 1):
        material = gltf["materials"][index]
        current_thin = index == 2 if review else thin
        current_mode = ("OPAQUE" if index == 0 else "MASK") if review else mode
        material.update(alphaMode=current_mode, alphaCutoff=cutoff, doubleSided=double_sided or review)
        pbr = material["pbrMetallicRoughness"]
        pbr.update(baseColorFactor=[*PLATE, factor], roughnessFactor=0, metallicFactor=0)
        pbr.pop("baseColorTexture", None)
        if texture:
            pbr["baseColorTexture"] = dict(index=texture_index)
        material["extensions"] = ({"KHR_materials_transmission": {"transmissionFactor": 1},
                                    "KHR_materials_ior": {"ior": 1}} if current_thin else {"KHR_materials_unlit": {}})
        material["name"] = current_mode + (" thin" if current_thin else " surface")
        gltf["nodes"][index]["name"] = material["name"]
    if backface:
        gltf["nodes"][0]["rotation"] = [0, 1, 0, 0]
    if layer:
        gltf["nodes"][0]["translation"] = [0, 0, -1 if layer == "transmission" else 8]
        if layer == "reflection":
            gltf["nodes"][0]["scale"] = [3, 3, 1]
            gltf["materials"][0]["doubleSided"] = True
            gltf["materials"][1]["doubleSided"] = True
            gltf["nodes"][1]["translation"] = [0, 0, 10]
        material_index = len(gltf["materials"])
        gltf["materials"].append(dict(pbrMetallicRoughness=dict(baseColorFactor=[1, 1, 1, 1],
            metallicFactor=1 if layer == "reflection" else 0, roughnessFactor=0)))
        if layer == "transmission":
            gltf["materials"][-1]["extensions"] = {"KHR_materials_transmission": {"transmissionFactor": 1},
                                                    "KHR_materials_ior": {"ior": 1}}
        gltf["meshes"].append(dict(primitives=[dict(attributes=dict(POSITION=0, NORMAL=1, TEXCOORD_0=2),
            indices=3, material=material_index)]))
        gltf["nodes"].append(dict(mesh=len(gltf["meshes"]) - 1))
        gltf["scenes"][0]["nodes"].append(len(gltf["nodes"]) - 1)
    write_json(folder / "panes.gltf", gltf)
    if review:
        scene.update(sceneId="alpha-mask-thin-transmission", name="PT Alpha MASK and Thin Transmission",
                     description="目的: alpha coverageと光学透過を区別して確認。左OPAQUE / 中央MASK / 右MASK+透過。\n"
                                 "Alphaは0/64/128/255。cutoff=0.5で下回る部分だけ表面を捨てる。\n"
                                 "右の残った部分は青く透過する。OPAQUEはtexture alphaを無視する。\n"
                                 "Native PT限定。BLEND、体積、色付き透過影は未対応。薄膜透過のためNRDはNative fallback。")
        write_json(folder / "scene.json", scene)
    return scene


def write_nrd_alpha_fixture(folder):
    """Write scene 41: lit OPAQUE/MASK panes over a lit checker, without transmission."""
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=False)
    image = Image.new("RGBA", (16, 16))
    image.putdata([(255, 255, 255, ALPHAS[(y // 8) * 2 + x // 8]) for y in range(16) for x in range(16)])
    image.save(folder / "alpha.png")

    positions = (-1.4, -1.2, 0, 1.4, -1.2, 0, 1.4, 1.2, 0, -1.4, 1.2, 0)
    data = (struct.pack("<12f", *positions) + struct.pack("<12f", *([0, 0, 1] * 4))
            + struct.pack("<8f", 0, 0, 1, 0, 1, 1, 0, 1) + struct.pack("<6H", 0, 1, 2, 0, 2, 3))

    def material(name, color, roughness, alpha_mode=None):
        result = {
            "name": name,
            "doubleSided": True,
            "pbrMetallicRoughness": {
                "baseColorFactor": [*color, 1],
                "baseColorTexture": {"index": 0},
                "metallicFactor": 0,
                "roughnessFactor": roughness,
            },
        }
        if alpha_mode is not None:
            result.update(alphaMode=alpha_mode, alphaCutoff=.5)
        return result

    materials = [
        material("OPAQUE control", PLATE, .55, "OPAQUE"),
        material("MASK blue", PLATE, .55, "MASK"),
        material("MASK orange", (.85, .35, .08), .25, "MASK"),
        material("Checker dark", (.03, .03, .03), 1),
        material("Checker light", (.9, .9, .9), 1),
    ]
    # The checker uses the same alpha texture; remove it so only the panes test coverage.
    for checker in materials[3:]:
        checker["pbrMetallicRoughness"].pop("baseColorTexture")
    meshes = [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                               "indices": 3, "material": index}]} for index in range(len(materials))]
    nodes = []
    for index, x in enumerate((-2.2, 0, 2.2)):
        nodes.append({"name": materials[index]["name"], "mesh": index,
                      "translation": [x, 0, 0], "scale": [1.9 / 2.8, 3.2 / 2.4, 1]})
    for row in range(5):
        for column in range(10):
            material_index = 3 + ((row + column) % 2)
            nodes.append({"name": "Checker", "mesh": material_index,
                          "translation": [-3.15 + column * .7, -1.6 + row * .8, 3],
                          "scale": [.25, 1 / 3, 1]})
    gltf = {
        "asset": {"version": "2.0", "generator": "RtPbrSurvey NRD alpha MASK fixture"},
        "buffers": [{"byteLength": len(data),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(data).decode("ascii")}],
        "bufferViews": [{"buffer": 0, "byteOffset": offset, "byteLength": length}
                        for offset, length in ((0, 48), (48, 48), (96, 32), (128, 12))],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3",
             "min": [-1.4, -1.2, 0], "max": [1.4, 1.2, 0]},
            {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": 6, "type": "SCALAR"},
        ],
        "images": [{"uri": "alpha.png"}],
        "textures": [{"source": 0}],
        "materials": materials,
        "meshes": meshes,
        "nodes": nodes,
        "scenes": [{"nodes": list(range(len(nodes)))}],
        "scene": 0,
    }
    write_json(folder / "panes.gltf", gltf)

    root = Path(__file__).resolve().parents[2]
    source = root / "Assets/Scene/PathTracingValidation/26-alpha-mask-thin-transmission"
    scene = json.loads((source / "scene.json").read_text(encoding="utf-8"))
    scene.update(
        sceneId="nrd-alpha-mask",
        name="PT NRD Alpha MASK",
        description="目的: 透過材なしでAlpha MASK単体のNRD RELAX出力を確認。左OPAQUE / 中央MASK / 右MASK。\n"
                    "Alphaは0/64/128/255。cutoff=0.5で下回る部分だけ表面を捨て、奥の格子が見える。\n"
                    "確認: 穴越しの深度・法線・モーションが奥の面を指し、境界に色にじみや残像がない。\n"
                    "制約: NRD SDK有効ビルドで実機検証が必要。薄膜透過とvolumeは引き続きNRD対象外。",
        assets=[dict(id="panes", type="gltf", path="panes.gltf")],
    )
    scene["nodes"] = [node for node in scene["nodes"] if node["id"] == "Textured panes" or node["id"].startswith("Frame ")]
    write_json(folder / "scene.json", scene)

    preset = json.loads((root / "Assets/Scene/PathTracingValidation/13-nrd-stable-radiance/render-preset.json")
                        .read_text(encoding="utf-8"))
    combined = json.loads((root / "Assets/Scene/PathTracingValidation/12-combined-lighting/render-preset.json")
                          .read_text(encoding="utf-8"))
    preset["lighting"] = copy.deepcopy(combined["lighting"])
    preset["lighting"]["iblIntensity"] = .5
    preset["pathTracing"].update(maxBounces=4, directLightingEnabled=True, nrdPreview=True)
    write_json(folder / "render-preset.json", preset)
    return scene


def write_visibility_fixture(folder, variant, point=False, masked_emitter=False, emitter_backface=None):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=False)
    scene, preset = write_emissive_fixture(folder)
    write_alpha_fixture(folder / "blocker", texture=False, factor=0 if variant == "hole" else 1, double_sided=True)
    blocker_gltf = json.loads((folder / "blocker/panes.gltf").read_text(encoding="utf-8"))
    blocker_gltf["materials"] = blocker_gltf["materials"][:1]
    blocker_gltf["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][:3] = [0, 0, 0]
    blocker_gltf["meshes"] = blocker_gltf["meshes"][:1]
    blocker_gltf["nodes"] = blocker_gltf["nodes"][:1]
    blocker_gltf["scenes"][0]["nodes"] = [0]
    write_json(folder / "blocker/panes.gltf", blocker_gltf)
    scene["assets"].append(dict(id="blocker", type="gltf", path="blocker/panes.gltf"))
    scene["nodes"].append(dict(id="blocker", name="MASK blocker", parentId=None, type="gltf", assetId="blocker",
        translation=[0, 1.5, 0], rotation=[.7071067811865476, 0, 0, .7071067811865476],
        scale=[1, 1, 1], visible=variant != "clear"))
    preset["pathTracing"].update(pixelCenterPrimary=True, samplesPerFrame=1, randomSeed=7,
        nrdPreview=False, denoiserDistanceDiagnostics=True, emissiveSamplingMode=1)
    if point:
        scene["assets"] = [asset for asset in scene["assets"] if asset["id"] != "emitter"]
        scene["nodes"] = [node for node in scene["nodes"] if node["id"] != "emitter"]
        light = json.loads((Path(__file__).resolve().parents[2] /
            "Assets/Scene/PathTracingValidation/12-combined-lighting/render-preset.json").read_text(encoding="utf-8"))["lighting"]["lights"][0]
        light.update(color=[1, 1, 1], intensity=10, position=[0, 3, 0], range=100)
        preset["lighting"].update(lights=[light], directLightEnabled=True, emissiveEnabled=False)
        preset["pathTracing"].update(directLightingEnabled=True, emissiveEnabled=False, maxBounces=1)
    if masked_emitter:
        emitter = json.loads((folder / "emitter.gltf").read_text(encoding="utf-8"))
        emitter["materials"][0].update(alphaMode="MASK", alphaCutoff=.5)
        emitter["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][3] = 0
        write_json(folder / "emitter.gltf", emitter)
    if emitter_backface is not None:
        emitter = json.loads((folder / "emitter.gltf").read_text(encoding="utf-8"))
        emitter["materials"][0].update(alphaMode="MASK", alphaCutoff=.5, doubleSided=emitter_backface)
        write_json(folder / "emitter.gltf", emitter)
        node = next(node for node in scene["nodes"] if node["id"] == "emitter")
        node.update(rotation=[1, 0, 0, 0], translation=[0, 6, 0])
    write_json(folder / "scene.json", scene)
    write_json(folder / "preset.json", preset)
    return scene


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--review", action="store_true")
    parser.add_argument("--nrd-review", action="store_true")
    args = parser.parse_args()
    if args.review and args.nrd_review:
        parser.error("--review and --nrd-review are mutually exclusive")
    if args.nrd_review:
        write_nrd_alpha_fixture(args.output)
    else:
        write_alpha_fixture(args.output, review=args.review)
