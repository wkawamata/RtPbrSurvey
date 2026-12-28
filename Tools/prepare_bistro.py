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


def convert_image(source, destination, max_texture_size, glossiness=None):
    with Image.open(source) as image:
        if glossiness is not None:
            alpha = image.convert("RGBA").getchannel("A")
            alpha.thumbnail((max_texture_size, max_texture_size), Image.Resampling.LANCZOS)
            roughness = alpha.point([round(255 - glossiness * value) for value in range(256)])
            zero = Image.new("L", roughness.size)
            image = Image.merge("RGB", (zero, roughness, zero))
        else:
            image.thumbnail((max_texture_size, max_texture_size), Image.Resampling.LANCZOS)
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


def convert(source, destination, max_texture_size=1024):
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
                jobs.append((source / uri, staging / filename, max_texture_size))
            texture["source"] = image_indices[uri]

        roughness_textures = {}
        for material in model["materials"]:
            extensions = material.get("extensions", {})
            specular = extensions.get("KHR_materials_pbrSpecularGlossiness")
            if specular is not None:
                glossiness = specular.get("glossinessFactor", 1)
                pbr = {
                    "baseColorFactor": specular.get("diffuseFactor", [1, 1, 1, 1]),
                    "metallicFactor": 0,
                    "roughnessFactor": 1 - glossiness,
                }
                if "diffuseTexture" in specular:
                    pbr["baseColorTexture"] = specular["diffuseTexture"]
                specular_texture = specular.get("specularGlossinessTexture")
                if specular_texture is not None and glossiness > 0:
                    texture = model["textures"][specular_texture["index"]]
                    key = (texture["source"], texture.get("sampler"), glossiness)
                    if key not in roughness_textures:
                        index = len(model["images"])
                        filename = f"texture-{index:03}.png"
                        model["images"].append({"uri": filename})
                        jobs.append((jobs[texture["source"]][0], staging / filename, max_texture_size, glossiness))
                        roughness_textures[key] = len(model["textures"])
                        model["textures"].append({**texture, "source": index})
                    pbr["metallicRoughnessTexture"] = {**specular_texture, "index": roughness_textures[key]}
                    pbr["roughnessFactor"] = 1
                material["pbrMetallicRoughness"] = pbr
            if "KHR_materials_transmission" in extensions:
                material.pop("normalTexture", None)
                # Donut uses smooth, non-metal defaults when the glass has no PBR block.
                material.setdefault("pbrMetallicRoughness", {"metallicFactor": 0, "roughnessFactor": 0})
            if "emissiveTexture" in material:
                material.setdefault("emissiveFactor", [1, 1, 1])
            if not extensions:
                material.pop("extensions", None)
        model["extensionsUsed"] = ["KHR_materials_transmission", "KHR_materials_pbrSpecularGlossiness"]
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
    parser.add_argument("--max-texture-size", type=int, default=1024, help="Maximum PNG side in pixels")
    args = parser.parse_args()
    if not 1 <= args.max_texture_size <= 16384:
        parser.error("--max-texture-size must be between 1 and 16384")
    destination = Path(__file__).resolve().parents[1] / "Assets" / "Models" / "Bistro" / "glTF"
    convert(args.source, destination, args.max_texture_size)
    print(destination / "Bistro.gltf")


if __name__ == "__main__":
    main()
