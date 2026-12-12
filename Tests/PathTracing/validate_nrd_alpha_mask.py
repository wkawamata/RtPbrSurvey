"""Validate NRD RELAX on the transmission-free Alpha MASK fixture (scene 41).

The runner is intended for a Windows build with the NRD SDK diagnostics enabled.
It captures an opaque control, the MASK scene with NRD and Native PT at the same
frame count, a high-spp Native PT reference, static guide buffers, and a moving
camera NRD capture with continuous history.  Static quality uses the provisional
criterion from doc/nrd-alpha-mask-task-list_j.md: whole-image and mask-boundary
ROI mean DeltaE76 no worse than same-frame Native PT, and SSIM no worse.
"""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from measure_deltae_ssim import measure, read_exr  # noqa: E402
from validate_inputs import read_buffer  # noqa: E402
from validate_part1 import sha, write_json  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
SCENE = ROOT / "Assets/Scene/PathTracingValidation/41-nrd-alpha-mask"


def boundary_roi(width, height):
    """Fixed ROI around the center MASK pane, including holes and the back wall."""
    return {
        "mask-boundary": [
            round(width * .36),
            round(height * .18),
            round(width * .28),
            round(height * .64),
        ]
    }


def assess_log(summary, backend, frames, moving=False):
    problems = []
    if summary.get("scene") != "PT NRD Alpha MASK":
        problems.append("unexpected scene")
    accumulated = summary.get("accumulatedSamples")
    if moving:
        # Camera motion resets Native PT accumulation while continuous NRD
        # history is retained; NRD progression is checked from ptbuf metadata.
        if not isinstance(accumulated, int) or accumulated < 1:
            problems.append("accumulatedSamples mismatch")
    elif accumulated != frames:
        problems.append("accumulatedSamples mismatch")
    if summary.get("samplesPerFrame") != 1 or summary.get("pixelCenterPrimary") is not True:
        problems.append("NRD sampling contract mismatch")
    if summary.get("denoiserDistanceDiagnostics") is not True:
        problems.append("distance diagnostics are disabled")
    if summary.get("reconstructionOutput") != backend:
        problems.append(
            f"expected {backend} output, found {summary.get('reconstructionOutput')} "
            f"({summary.get('reconstructionStatus')}; {summary.get('nrdPresentation')})"
        )
    if backend == "nrd":
        if summary.get("reconstructionStatus") != "ready":
            problems.append("NRD reconstruction status is not ready")
        if summary.get("nrdFailure"):
            problems.append("NRD failure reason is not empty")
        if summary.get("nrdFailureCount") != 0:
            problems.append("NRD failure count is not zero")
    if problems:
        raise ValueError("; ".join(problems))
    return {
        "backend": backend,
        "frames": frames,
        "accumulatedSamples": accumulated,
        "nrdPresentation": summary.get("nrdPresentation"),
        "nrdPlannedDispatches": summary.get("nrdPlannedDispatches"),
        "nrdPreparedDispatches": summary.get("nrdPreparedDispatches"),
    }


def assess_ptbuf_metadata(meta, resource, backend):
    if meta.get("resource") != resource:
        raise ValueError(f"expected {resource}, found {meta.get('resource')}")
    if backend != "nrd":
        return {}
    evaluation = meta.get("nrdLastEvaluation", {})
    if meta.get("nrdFailure") or meta.get("nrdFailureCount") != 0:
        raise ValueError("NRD failure metadata is not clean")
    if evaluation.get("recorded") is not True or evaluation.get("dispatchCount", 0) <= 0:
        raise ValueError("NRD evaluation was not recorded with dispatches")
    return {
        "dispatchCount": evaluation["dispatchCount"],
        "frameIndex": evaluation.get("frameIndex"),
        "reset": evaluation.get("reset"),
        "continuousCameraHistory": evaluation.get("continuousCameraHistory"),
    }


def assess_quality(native_rows, nrd_rows):
    failures = []
    for region in ("whole", "mask-boundary"):
        native = native_rows[region]
        nrd = nrd_rows[region]
        if nrd["deltaE76_mean"] > native["deltaE76_mean"]:
            failures.append(f"{region} DeltaE76 regressed")
        if nrd["ssim_mean"] < native["ssim_mean"]:
            failures.append(f"{region} SSIM regressed")
    if failures:
        raise ValueError("; ".join(failures))
    return {"criterion": "NRD no worse than same-frame Native PT", "regions": ["whole", "mask-boundary"]}


def copy_scene(destination, opaque=False):
    shutil.copytree(SCENE, destination)
    if opaque:
        gltf_path = destination / "panes.gltf"
        gltf = json.loads(gltf_path.read_text(encoding="utf-8"))
        for material in gltf["materials"]:
            if material.get("alphaMode") == "MASK":
                material["alphaMode"] = "OPAQUE"
        write_json(gltf_path, gltf)
    return destination


def capture(exe, output, scene_folder, name, backend, resource, frames, width, height,
            orbit_degrees=0, orbit_frames=20):
    buffer = output / f"{name}.{'ptbuf' if resource else 'exr'}"
    log = output / f"{name}.log"
    command = [
        str(exe),
        "-WindowSize", str(width), str(height),
        "-SceneFile", str(scene_folder / "scene.json"),
        "-RenderPreset", str(scene_folder / "render-preset.json"),
        "-EnablePathTracing",
        "-PathTracingReconstruction", backend,
        "-CapturePath", str(buffer),
        "-CaptureAfterFrames", str(frames),
        "-LogToFile", str(log),
        "-ExitAfterCapture",
    ]
    if resource:
        command += ["-DebugPreviewResource", resource]
    if orbit_degrees:
        command += [
            "-NrdContinuousCameraHistory",
            "-ReflectionOrbitDegrees", str(orbit_degrees),
            "-ReflectionOrbitFrames", str(orbit_frames),
        ]
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    child = subprocess.Popen(command, cwd=ROOT, startupinfo=startup,
                             creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        code = child.wait(timeout=1800)
    except subprocess.TimeoutExpired:
        child.kill()
        child.wait()
        raise ValueError(f"capture timeout: {name}")
    text = log.read_text(encoding="utf-8-sig", errors="replace")
    records = [json.loads(line[len("[PathTracing] "):]) for line in text.splitlines()
               if line.startswith("[PathTracing] ")]
    if code or "[ERROR]" in text or "[CORRUPTION]" in text or "[Capture] complete=true" not in text:
        raise ValueError(f"runtime or capture failure: {name}")
    if len(records) != 1:
        raise ValueError(f"expected one PathTracing summary: {name}")
    summary = records[-1]
    log_assessment = assess_log(summary, backend, frames, moving=bool(orbit_degrees))
    metadata_assessment = {}
    if resource:
        meta, image = read_buffer(buffer)
        metadata_assessment = assess_ptbuf_metadata(meta, resource, backend)
        if meta.get("width") != width or meta.get("height") != height:
            raise ValueError(f"capture dimensions mismatch: {name}")
    else:
        image = read_exr(buffer)
        if image.shape != (height, width, 3):
            raise ValueError(f"capture dimensions mismatch: {name}")
    if not np.isfinite(image).all():
        raise ValueError(f"non-finite capture: {name}")
    return {
        "name": name,
        "backend": backend,
        "resource": resource,
        "frames": frames,
        "command": command,
        "buffer": str(buffer),
        "bufferSha256": sha(buffer),
        "log": str(log),
        "logSha256": sha(log),
        "summary": summary,
        "assessment": {**log_assessment, **metadata_assessment},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--frames", type=int, default=60)
    parser.add_argument("--gt-frames", type=int, default=4096)
    parser.add_argument("--width", type=int, default=640)
    parser.add_argument("--height", type=int, default=360)
    args = parser.parse_args()
    if args.frames < 2 or args.gt_frames <= args.frames:
        parser.error("--frames must be at least 2 and --gt-frames must exceed it")
    exe = args.exe.resolve(strict=True)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    mask_scene = copy_scene(output / "mask-scene")
    opaque_scene = copy_scene(output / "opaque-scene", opaque=True)
    report = {
        "status": "running",
        "executableSha256": sha(exe),
        "scriptSha256": sha(Path(__file__)),
        "frames": args.frames,
        "gtFrames": args.gt_frames,
        "width": args.width,
        "height": args.height,
        "roi": boundary_roi(args.width, args.height),
        "captures": [],
        "failures": [],
    }
    write_json(output / "report.json", report)
    try:
        captures = {}
        specs = [
            ("opaque-nrd", opaque_scene, "nrd", "PathTracing.NrdSceneColor", args.frames, 0),
            ("mask-nrd", mask_scene, "nrd", "PathTracing.NrdSceneColor", args.frames, 0),
            ("mask-native", mask_scene, "native", None, args.frames, 0),
            ("mask-nrd-exr", mask_scene, "nrd", None, args.frames, 0),
            ("mask-gt", mask_scene, "native", None, args.gt_frames, 0),
            ("mask-normal-roughness", mask_scene, "nrd", "PathTracing.NormalRoughness", args.frames, 0),
            ("mask-view-z", mask_scene, "nrd", "PathTracing.ViewZ", args.frames, 0),
        ]
        motion_specs = [
            ("mask-motion-nrd", mask_scene, "nrd", "PathTracing.NrdSceneColor", args.frames, 4),
            ("mask-motion-vectors", mask_scene, "nrd", "PathTracing.MotionVectors", args.frames, 4),
        ]

        def run_specs(items):
            for name, scene_folder, backend, resource, frames, orbit in items:
                record = capture(exe, output, scene_folder, name, backend, resource, frames,
                                 args.width, args.height, orbit_degrees=orbit)
                captures[name] = record
                report["captures"].append(record)
                write_json(output / "report.json", report)

        run_specs(specs)
        reference = read_exr(Path(captures["mask-gt"]["buffer"]))
        native = read_exr(Path(captures["mask-native"]["buffer"]))
        nrd = read_exr(Path(captures["mask-nrd-exr"]["buffer"]))
        regions = boundary_roi(args.width, args.height)
        report["metrics"] = {
            "native": measure(native, reference, regions),
            "nrd": measure(nrd, reference, regions),
        }
        report["quality"] = assess_quality(report["metrics"]["native"], report["metrics"]["nrd"])
        write_json(output / "report.json", report)
        run_specs(motion_specs)
        motion = captures["mask-motion-nrd"]["assessment"]
        if (motion.get("continuousCameraHistory") is not True or motion.get("reset") is not False
                or motion.get("dispatchCount", 0) <= 0
                or not isinstance(motion.get("frameIndex"), int)
                or motion["frameIndex"] < args.frames):
            raise ValueError("moving NRD capture did not retain continuous camera history")
        report["status"] = "passed-nrd-alpha-mask"
    except Exception as error:
        report["status"] = "failed"
        report["failures"].append(str(error))
        write_json(output / "report.json", report)
        raise
    write_json(output / "report.json", report)
    print(report["status"])
    print(json.dumps(report["metrics"], indent=2))


if __name__ == "__main__":
    main()
