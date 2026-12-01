# Amazon Lumberyard Bistro

Bistro opens on startup when available and no scene is selected on the command line. Select **glTF Viewer > Bistro** or **glTF Grid Benchmark > Bistro** from the scene menu. To open Bistro directly, launch with `-AutoSelectGltfAsset Bistro`.

## Using the bundled model

Install Git LFS and retrieve the model dependencies from the RtPbrSurvey root before building.

```powershell
git lfs install
git lfs pull --include="Assets/Models/Bistro/glTF/**"
```

The normal build copies the assets beside the executable.

## Regenerating the model

Use the Bistro directory from [NVIDIA RTXGI-Assets at the tested revision](https://github.com/NVIDIA-RTX/RTXGI-Assets/tree/6c3caa658d419a00866fcf6b387b0140c1950e17/Bistro). If cloning the asset repository, use Git LFS to retrieve the model and textures. From the RtPbrSurvey root, run:

```powershell
python -m pip install Pillow
python Tools/prepare_bistro.py C:/work/RTXGI/Assets/Media/Bistro
```

The script writes `Assets/Models/Bistro/glTF/Bistro.gltf` and its dependencies. The default texture limit is 1024 pixels per side. Use `--max-texture-size 2048` to prepare higher-resolution textures for comparison. Build RtPbrSurvey after preparing the model so that the normal asset-copy step installs it beside the executable.

## License and attribution

Original asset **Amazon Lumberyard Bistro** by **Amazon Lumberyard**, distributed through the NVIDIA Open Research Content Archive under **Creative Commons Attribution 4.0 International (CC BY 4.0)**. [Original asset and attribution](https://developer.nvidia.com/orca/amazon-lumberyard-bistro) · [License notice](LICENSE.txt)

The tested input is NVIDIA RTXGI-Assets' FBX2glTF conversion. RtPbrSurvey's preparation script decodes DDS to PNG and retains the original specular-glossiness factors and texture references for path tracing. It also writes core metallic-roughness for the raster fallback, using glossiness texture alpha and the material glossiness factor to build a roughness map.

Glass authored with only a transmission extension is assigned the smooth, non-metallic defaults used by Donut. The script also adds emissive factors for emissive textures and omits unsupported normal maps on transmissive materials. Geometry is copied from the input. Tangent attributes with non-finite values are omitted so the viewer can use its existing fallback.
