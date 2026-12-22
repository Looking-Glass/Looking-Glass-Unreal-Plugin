"""Compare the two Saved/Quilts directories produced by CreateQuiltSequence.py.

Run outside Unreal with Python 3 and Pillow. See docs/live-quilt.md.
"""
import argparse
from pathlib import Path

from PIL import Image, ImageChops, ImageStat


def read_views(path):
    with Image.open(path) as image:
        if image.size != (1048, 628):
            raise ValueError(f'{path} has unexpected size {image.size}')
        if image.convert('RGBA').getchannel('A').getextrema() != (255, 255):
            raise ValueError(f'{path} has non-opaque pixels')
        rgb = image.convert('RGB')
    if rgb.crop((0, 0, 1048, 1)).getbbox() or rgb.crop((1045, 0, 1048, 628)).getbbox():
        raise ValueError(f'{path} has non-black padding')

    # The bottom-left tile is view zero. The odd dimensions leave padding at top and right.
    views = []
    for index in range(15):
        left = (index % 5) * 209
        bottom = 628 - (index // 5) * 209
        view = rgb.crop((left, bottom - 209, left + 209, bottom))
        if max(high - low for low, high in view.getextrema()) < 10:
            raise ValueError(f'{path} view {index} has too little contrast')
        if views and not ImageChops.difference(view, views[-1]).getbbox():
            raise ValueError(f'{path} view {index} repeats the preceding view')
        views.append(view)
    return views


def read_sequence(root, preset):
    paths = [root / preset / f'LookingGlassQuilt.{index:04d}.png' for index in range(3)]
    if sorted((root / preset).glob('*.png')) != paths:
        raise ValueError(f'Expected exactly three numbered PNGs in {root / preset}')
    frames = [read_views(path) for path in paths]
    for previous, current, path in zip(frames, frames[1:], paths[1:]):
        if not ImageChops.difference(previous[7], current[7]).getbbox():
            raise ValueError(f'{path} has no camera motion')
    return frames


def compare(reference, candidate):
    passed = True
    for preset in ('Raster', 'Path'):
        pairs = zip(read_sequence(reference, preset), read_sequence(candidate, preset))
        for frame, (original, live) in enumerate(pairs):
            scores = []
            for a, b in zip(original, live):
                rgb_error = ImageStat.Stat(ImageChops.difference(a, b)).mean
                scores.append(100 * (1 - sum(rgb_error) / (3 * 255)))
            worst = min(scores)
            print(f'{preset} frame {frame}, lowest similarity {worst:.5f}% in view {scores.index(worst)}')
            if worst < 99.9:
                passed = False
    return passed


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('reference', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    if args.reference.resolve() == args.candidate.resolve():
        parser.error('Choose different directories for the reference and candidate runs.')
    try:
        if not compare(args.reference, args.candidate):
            raise SystemExit('At least one view is below 99.9% RGB similarity.')
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))
