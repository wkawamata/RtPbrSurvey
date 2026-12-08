"""Draft: mean dE76 / SSIM against a high-spp reference, for the
ThreeRT night-Bistro comparison (see bistro-night-comparison.md).

Inputs are linear-HDR PFM files (RGB, little-endian, scale -1.0,
bottom-up rows) or RtPbrSurvey .ptbuf native-buffer captures
(PTBUF1 header + JSON metadata, top-down RGBA half/float; the alpha
channel is dropped). The .ptbuf route is how denoised output is
measured: PFM always reads the pre-denoise accumulation buffer,
while -DebugPreviewResource PathTracing.SceneColor (native/SVGF)
and PathTracing.NrdSceneColor (NRD) capture the denoised result.
Only numpy + stdlib are used, matching the
existing test scripts (no scikit-image / OpenCV dependency).

Assumptions, stated so they can be challenged before use:
- dE76 is computed in CIELAB (D65) from *linear* sRGB radiance:
  linear RGB -> XYZ (sRGB primaries, D65) -> Lab, then the Euclidean
  distance per pixel, averaged. Negative radiance is clamped to 0.
  This is a distance-to-reference in linear light, not a display
  (tone-mapped / sRGB-encoded) comparison; ThreeRT's exact colour
  pipeline is not documented in COMPARE.md, so parity with their
  dE 3.4 must be checked once real captures exist, not assumed.
- SSIM is computed on luminance Y (Rec.709 weights) with an 11x11
  Gaussian window (sigma 1.5), C1=(0.01*L)^2, C2=(0.03*L)^2, where
  L is the reference luminance range, floored at 1.0. It is a
  single-scale SSIM, not MS-SSIM.
- Regions: --regions takes a JSON object {name: [x, y, w, h]} in
  pixel coordinates (origin top-left). No default regions are
  invented: without it, only the whole-frame row is reported.
  ThreeRT's five region rectangles (left facade / shop and lamp /
  street / square / right) depend on the matched camera framing and
  must be measured from the reference image once the night preset
  exists; do not guess them from vertical fifths.

Usage:
  python measure_deltae_ssim.py candidate.ptbuf reference.pfm
      [--regions regions.json] [--output metrics.json]

Exit code 0 on success; prints a one-line JSON summary to stdout.
"""

import argparse
import json
import math
import sys
from array import array
from pathlib import Path

import numpy as np


# --- PFM input (same format as Tests/PathTracing/compare_hdr.py) ---

def read_pfm(path):
    with open(path, "rb") as stream:
        if stream.readline().strip() != b"PF":
            raise ValueError(f"{path}: expected RGB PFM")
        width, height = map(int, stream.readline().split())
        if float(stream.readline()) != -1.0:
            raise ValueError(f"{path}: expected little-endian, unit-scale PFM")
        data = array("f")
        data.frombytes(stream.read())
    if sys.byteorder != "little":
        data.byteswap()
    if len(data) != width * height * 3 or not all(map(math.isfinite, data)):
        raise ValueError(f"{path}: invalid dimensions or non-finite HDR data")
    img = np.asarray(data, dtype=np.float64).reshape(height, width, 3)
    # PFM rows are bottom-up; row 0 of the result is the top of the image.
    return img[::-1, :, :]

# --- .ptbuf input (native buffer capture, top-down RGBA) ---

_PTBUF_FORMATS = {2: ("<f4", 4), 10: ("<f2", 4)}


def read_ptbuf(path):
    with open(path, "rb") as stream:
        if stream.readline() != b"PTBUF1\n":
            raise ValueError(f"{path}: expected PTBUF1 magic")
        meta = json.loads(stream.readline())
        if meta.get("schemaVersion") != 1 or meta.get("rowOrder") != "top-down":
            raise ValueError(f"{path}: unsupported PTBUF schema or row order")
        if meta.get("format") not in _PTBUF_FORMATS:
            raise ValueError(f"{path}: unsupported PTBUF format {meta.get('format')}")
        dtype, channels = _PTBUF_FORMATS[meta["format"]]
        width, height = meta["width"], meta["height"]
        data = stream.read()
    expected = width * height * channels * np.dtype(dtype).itemsize
    if len(data) != expected:
        raise ValueError(f"{path}: truncated or trailing PTBUF data")
    values = np.frombuffer(data, dtype=dtype).reshape(height, width, channels)
    rgb = values[..., :3].astype(np.float64)
    if not np.isfinite(rgb).all():
        raise ValueError(f"{path}: non-finite HDR data")
    return rgb


def read_image(path):
    if str(path).lower().endswith(".ptbuf"):
        return read_ptbuf(path)
    return read_pfm(path)


# --- linear RGB -> CIELAB (D65), dE76 ---

# sRGB primaries, D65 (linear RGB -> XYZ).
_RGB_TO_XYZ = np.array([
    [0.4124564, 0.3575761, 0.1804375],
    [0.2126729, 0.7151522, 0.0721750],
    [0.0193339, 0.1191920, 0.9503041],
])
_WHITE_D65 = np.array([0.95047, 1.0, 1.08883])


def _f_lab(t):
    delta = 6.0 / 29.0
    return np.where(t > delta ** 3, np.cbrt(t), t / (3 * delta ** 2) + 4.0 / 29.0)


def rgb_to_lab(rgb):
    rgb = np.clip(rgb, 0.0, None)
    xyz = rgb @ _RGB_TO_XYZ.T
    xyz = xyz / _WHITE_D65
    fx, fy, fz = _f_lab(xyz[..., 0]), _f_lab(xyz[..., 1]), _f_lab(xyz[..., 2])
    return np.stack([
        116.0 * fy - 16.0,
        500.0 * (fx - fy),
        200.0 * (fy - fz),
    ], axis=-1)


def delta_e76(a_lab, b_lab):
    return np.sqrt(np.sum((a_lab - b_lab) ** 2, axis=-1))


# --- SSIM on luminance (numpy-only, separable Gaussian) ---

def _gaussian_kernel_1d(size=11, sigma=1.5):
    x = np.arange(size) - size // 2
    k = np.exp(-(x ** 2) / (2 * sigma ** 2))
    return k / k.sum()


def _blur(img, kernel):
    # Separable convolution, edge-replicated padding, same-size output.
    pad = len(kernel) // 2
    padded = np.pad(img, ((0, 0), (pad, pad)), mode="edge")
    tmp = np.zeros_like(img)
    for i, w in enumerate(kernel):
        tmp += w * padded[:, i:i + img.shape[1]]
    padded = np.pad(tmp, ((pad, pad), (0, 0)), mode="edge")
    out = np.zeros_like(img)
    for i, w in enumerate(kernel):
        out += w * padded[i:i + img.shape[0], :]
    return out


def ssim_map(a_y, b_y, dynamic_range):
    kernel = _gaussian_kernel_1d()
    c1 = (0.01 * dynamic_range) ** 2
    c2 = (0.03 * dynamic_range) ** 2
    mu_a, mu_b = _blur(a_y, kernel), _blur(b_y, kernel)
    mu_a2, mu_b2, mu_ab = mu_a * mu_a, mu_b * mu_b, mu_a * mu_b
    var_a = _blur(a_y * a_y, kernel) - mu_a2
    var_b = _blur(b_y * b_y, kernel) - mu_b2
    cov_ab = _blur(a_y * b_y, kernel) - mu_ab
    num = (2 * mu_ab + c1) * (2 * cov_ab + c2)
    den = (mu_a2 + mu_b2 + c1) * (var_a + var_b + c2)
    return num / den


def luminance(rgb):
    return rgb @ np.array([0.2126, 0.7152, 0.0722])


# --- metrics for one (candidate, reference) pair ---

def measure(candidate, reference, regions=None):
    if candidate.shape != reference.shape:
        raise ValueError(
            f"shape mismatch: candidate {candidate.shape} vs "
            f"reference {reference.shape}")
    cand_lab, ref_lab = rgb_to_lab(candidate), rgb_to_lab(reference)
    de = delta_e76(cand_lab, ref_lab)
    cand_y, ref_y = luminance(candidate), luminance(reference)
    dyn = max(1.0, float(np.max(ref_y)))
    ssim = ssim_map(cand_y, ref_y, dyn)
    rows = {}

    def add_row(name, sl):
        de_r, ssim_r = de[sl], ssim[sl]
        rows[name] = {
            "deltaE76_mean": float(np.mean(de_r)),
            "deltaE76_median": float(np.median(de_r)),
            "deltaE76_p95": float(np.percentile(de_r, 95)),
            "ssim_mean": float(np.mean(ssim_r)),
            "luminance_vs_reference": float(
                np.mean(luminance(candidate[sl])) / np.mean(luminance(reference[sl]))
                ) if np.mean(luminance(reference[sl])) > 0 else None,
        }

    add_row("whole", np.s_[:, :])
    for name, (x, y, w, h) in (regions or {}).items():
        if not (0 <= x and 0 <= y and x + w <= candidate.shape[1]
                and y + h <= candidate.shape[0]):
            raise ValueError(f"region {name!r} is outside the image")
        add_row(name, np.s_[y:y + h, x:x + w])
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--regions", type=Path,
                        help="JSON {name: [x, y, w, h]} in pixels, origin top-left")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    regions = None
    if args.regions:
        regions = json.loads(args.regions.read_text(encoding="utf-8"))
    result = measure(read_image(args.candidate), read_image(args.reference), regions)
    payload = {"candidate": str(args.candidate), "reference": str(args.reference),
               "rows": result}
    if args.output:
        args.output.write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(payload))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
