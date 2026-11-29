"""Convert the RTXGI Bistro glTF into the RtPbrSurvey model layout."""

import argparse
import json
import math
import shutil
import struct
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory

from PIL import Image


def convert_image(source, destination):
    with Image.open(source) as image:
        image.thumbnail((1024, 1024), Image.Resampling.LANCZOS)
        image.save(destination, compress_level=1)


def remove_invalid_tangents(model, source):
    buffers = [(source / buffer["uri"]).read_bytes() for buffer in model["buffers"]]
    invalid = set()
    checked = set()
    for mesh in model["meshes"]:
        for primitive in mesh["primitives"]:
            attributes = primitive["attributes"]
            index = attributes.get("TANGENT")
            if index is None:
                continue
            if index not in checked:
                accessor = model["accessors"][index]
                view = model["bufferViews"][accessor["bufferView"]]
                offset = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
                data = memoryview(buffers[view["buffer"]])[offset : offset + 16 * accessor["count"]]
                if any(not math.isfinite(value) for (value,) in struct.iter_unpack("<f", data)):
                    invalid.add(index)
                checked.add(index)
            if index in invalid:
                del attributes["TANGENT"]


def convert(source, destination):
    model = json.loads((source / "bistro.gltf").read_text(encoding="utf-8"))
    remove_invalid_tangents(model, source)
    source_images = model["images"]
    model["images"] = []
    image_indices = {}
    jobs = []

    with TemporaryDirectory(dir=destination.parent, prefix="bistro-") as temp:
        staging = Path(temp)
        for texture in model["textures"]:
            dds = texture.pop("extensions", {})["MSFT_texture_dds"]["source"]
            uri = source_images[dds]["uri"]
            if uri not in image_indices:
                index = len(model["images"])
                filename = f"texture-{index:03}.png"
                image_indices[uri] = index
                model["images"].append({"uri": filename})
                jobs.append((source / uri, staging / filename))
            texture["source"] = image_indices[uri]

        for material in model["materials"]:
            extensions = material.get("extensions", {})
            specular = extensions.pop("KHR_materials_pbrSpecularGlossiness", None)
            if specular is not None:
                pbr = {
                    "baseColorFactor": specular.get("diffuseFactor", [1, 1, 1, 1]),
                    "metallicFactor": 0,
                    "roughnessFactor": 1 - specular.get("glossinessFactor", 1),
                }
                if "diffuseTexture" in specular:
                    pbr["baseColorTexture"] = specular["diffuseTexture"]
                material["pbrMetallicRoughness"] = pbr
            if "KHR_materials_transmission" in extensions:
                material.pop("normalTexture", None)
            if "emissiveTexture" in material:
                material.setdefault("emissiveFactor", [1, 1, 1])
            if not extensions:
                material.pop("extensions", None)
        model["extensionsUsed"] = ["KHR_materials_transmission"]
        model.pop("extensionsRequired", None)

        with ThreadPoolExecutor(max_workers=4) as pool:
            list(pool.map(lambda job: convert_image(*job), jobs))
        for buffer in model["buffers"]:
            shutil.copyfile(source / buffer["uri"], staging / buffer["uri"])
        gltf = staging / "Bistro.gltf"
        gltf.write_text(json.dumps(model, separators=(",", ":")), encoding="utf-8", newline="\r\n")
        destination.mkdir(exist_ok=True)
        for file in staging.iterdir():
            if file != gltf:
                shutil.move(file, destination / file.name)
        shutil.move(gltf, destination / gltf.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Bistro directory from NVIDIA RTXGI-Assets")
    args = parser.parse_args()
    destination = Path(__file__).resolve().parents[1] / "Assets" / "Models" / "Bistro" / "glTF"
    convert(args.source, destination)
    print(destination / "Bistro.gltf")


if __name__ == "__main__":
    main()
