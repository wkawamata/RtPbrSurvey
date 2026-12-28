import json
from pathlib import Path
import tempfile
import unittest

from alpha_mask_fixture import write_nrd_alpha_fixture
from validate_nrd_alpha_mask import (
    assess_log,
    assess_ptbuf_metadata,
    assess_quality,
    boundary_roi,
)


class NrdAlphaMaskTests(unittest.TestCase):
    def test_fixture_has_no_transmission_or_unlit_materials(self):
        with tempfile.TemporaryDirectory() as temporary:
            folder = Path(temporary) / "fixture"
            scene = write_nrd_alpha_fixture(folder)
            gltf = json.loads((folder / "panes.gltf").read_text(encoding="utf-8"))
            preset = json.loads((folder / "render-preset.json").read_text(encoding="utf-8"))
            self.assertEqual(scene["sceneId"], "nrd-alpha-mask")
            self.assertEqual([material.get("alphaMode") for material in gltf["materials"][:3]],
                             ["OPAQUE", "MASK", "MASK"])
            self.assertNotIn("extensionsUsed", gltf)
            self.assertTrue(all("extensions" not in material for material in gltf["materials"]))
            self.assertTrue(preset["pathTracing"]["nrdPreview"])
            self.assertTrue(preset["pathTracing"]["pixelCenterPrimary"])
            self.assertTrue(preset["pathTracing"]["denoiserDistanceDiagnostics"])
            self.assertEqual(preset["pathTracing"]["samplesPerFrame"], 1)

    def test_log_and_metadata_gates(self):
        summary = {
            "scene": "PT NRD Alpha MASK",
            "accumulatedSamples": 60,
            "samplesPerFrame": 1,
            "pixelCenterPrimary": True,
            "denoiserDistanceDiagnostics": True,
            "reconstructionOutput": "nrd",
            "reconstructionStatus": "ready",
            "nrdFailure": "",
            "nrdFailureCount": 0,
            "nrdPresentation": "NRD RELAX diagnostic (per-pixel Native fallback)",
            "nrdPlannedDispatches": 12,
            "nrdPreparedDispatches": 12,
        }
        self.assertEqual(assess_log(summary, "nrd", 60)["backend"], "nrd")
        summary["reconstructionOutput"] = "native"
        with self.assertRaises(ValueError):
            assess_log(summary, "nrd", 60)
        summary["reconstructionOutput"] = "nrd"
        summary["accumulatedSamples"] = 1
        with self.assertRaises(ValueError):
            assess_log(summary, "nrd", 60)
        moving = assess_log(summary, "nrd", 60, moving=True)
        self.assertEqual(moving["accumulatedSamples"], 1)

        meta = {
            "resource": "PathTracing.NrdSceneColor",
            "nrdFailure": "",
            "nrdFailureCount": 0,
            "nrdLastEvaluation": {
                "recorded": True,
                "dispatchCount": 12,
                "frameIndex": 59,
                "reset": False,
                "continuousCameraHistory": True,
            },
        }
        self.assertEqual(
            assess_ptbuf_metadata(meta, "PathTracing.NrdSceneColor", "nrd")["dispatchCount"], 12)
        meta["nrdLastEvaluation"]["dispatchCount"] = 0
        with self.assertRaises(ValueError):
            assess_ptbuf_metadata(meta, "PathTracing.NrdSceneColor", "nrd")

    def test_quality_criterion_and_roi(self):
        native = {
            "whole": {"deltaE76_mean": 2.0, "ssim_mean": .8},
            "mask-boundary": {"deltaE76_mean": 3.0, "ssim_mean": .7},
        }
        nrd = {
            "whole": {"deltaE76_mean": 1.0, "ssim_mean": .9},
            "mask-boundary": {"deltaE76_mean": 2.0, "ssim_mean": .8},
        }
        assess_quality(native, nrd)
        nrd["mask-boundary"]["ssim_mean"] = .6
        with self.assertRaises(ValueError):
            assess_quality(native, nrd)
        self.assertEqual(boundary_roi(640, 360), {"mask-boundary": [230, 65, 179, 230]})


if __name__ == "__main__":
    unittest.main()
