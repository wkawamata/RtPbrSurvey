"""Compare the two Bistro window RR captures with NVIDIA flip-evaluator 1.7."""
import argparse
import json
from importlib.metadata import version
from pathlib import Path

import flip_evaluator as flip
import numpy as np
from PIL import Image, ImageDraw
from measure_deltae_ssim import read_exr


WINDOW = (394, 20, 1391, 928)
WALL_PATCHES = [(183, 374, 247, 445), (560, 387, 604, 452), (767, 108, 818, 154)]
ACES_IN = np.array([[.59719,.35458,.04823],[.076,.90834,.01566],[.0284,.13383,.83777]])
ACES_OUT = np.array([[1.60475,-.53108,-.07367],[-.10208,1.10813,-.00605],[-.00327,-.07276,1.07602]])


def display_rgb(image):
    x = np.maximum(image[..., :3], 0) @ ACES_IN.T
    y = np.clip(((x*x+.0245786*x-.000090537)/(.983729*x*x+.432951*x+.238081)) @ ACES_OUT.T, 0, 1)
    srgb = np.where(y <= .0031308, 12.92*y, 1.055*y**(1/2.4)-.055)
    return np.uint8(srgb*255+.5)


def stone_mask(gt):
    x, y, X, Y = WINDOW
    luminance = gt[y:Y, x:X, :3] @ np.array([.2126, .7152, .0722])
    mask = np.zeros(gt.shape[:2], dtype=bool)
    kernel_x = np.arange(-5, 6)
    kernel = np.exp(-.5*(kernel_x/1.5)**2)
    kernel /= kernel.sum()
    for left, top, right, bottom in WALL_PATCHES:
        smooth = luminance[top:bottom, left:right]
        for axis in (0, 1):
            smooth = np.apply_along_axis(
                lambda a: np.convolve(np.pad(a, 5, mode='reflect'), kernel, 'valid'), axis, smooth)
        gradient = np.hypot(*np.gradient(smooth))
        high = gradient > np.quantile(gradient[4:-4, 4:-4], .58)
        excluded = np.logical_or.reduce([
            np.roll(high, (dy, dx), (0, 1)) for dx in range(-2, 3) for dy in range(-2, 3)])
        mask[y+top+4:y+bottom-4, x+left+4:x+right-4] = ~excluded[4:-4, 4:-4]
    return mask


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('case', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    gt = read_exr(args.case/'bistro-day-gt.exr')
    ref = display_rgb(gt).astype(np.float32)/255
    stone = stone_mask(gt)
    assert stone.sum() == 1679, 'Stone mask differs from the previous comparison'
    Image.fromarray(stone.astype(np.uint8)*255).save(args.output/'stone-mask.png')
    x, y, X, Y = WINDOW
    crops = {'full': np.s_[:, :], 'window': np.s_[y:Y, x:X], 'stone': stone}
    report = {'version': version('flip-evaluator'), 'ppd': 67, 'stone_pixels': int(stone.sum()), 'cases': {}}
    images = []
    for name, file in [('halton', 'rr-transport-split/transmission-128-output.exr'),
                       ('center', 'rr-texture-spp/rr-1spp.exr')]:
        test = display_rgb(read_exr(args.case/file)).astype(np.float32)/255
        assert ref.shape == test.shape == (1080, 1920, 3)
        raw, mean, params = flip.evaluate(ref, test, 'LDR', inputsRGB=True, applyMagma=False, parameters={'ppd': 67.0})
        error = np.asarray(raw).reshape(ref.shape[:2])
        assert np.isfinite(error).all() and error.min() >= 0 and error.max() <= 1.00001
        print(name, 'map mean', error.mean(), 'API mean', mean, 'parameters', params, flush=True)
        heat, _, _ = flip.evaluate(ref, test, 'LDR', inputsRGB=True, applyMagma=True, parameters={'ppd': 67.0})
        image = Image.fromarray(np.uint8(np.clip(heat, 0, 1)*255+.5))
        image.save(args.output/f'{name}-flip.png')
        images.append(image.crop(WINDOW).resize((498, 454), Image.Resampling.LANCZOS))
        np.save(args.output/f'{name}-flip.npy', error)
        report['cases'][name] = {
            region: {
                'flip': float(error[sel].mean()),
                'psnr_db': float(-10*np.log10(np.mean((ref[sel]-test[sel])**2,dtype=np.float64))),
            } for region, sel in crops.items()
        }
    panel = Image.new('RGB', (996, 480), (24, 26, 29))
    for i, (image, name) in enumerate(zip(images, ('Halton (3,2)', 'Pixel center'))):
        panel.paste(image, (498*i, 26))
        ImageDraw.Draw(panel).text((498*i+8, 6), name+'  |  LDR-FLIP / 67 PPD', fill='white')
    panel.save(args.output/'window-flip.png')
    (args.output/'metrics.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
