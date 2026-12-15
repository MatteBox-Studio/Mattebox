"""Generate the transparent, supersampled HSV wheel used by the palette UI."""
from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from PIL import Image


ROOT = Path(__file__).resolve().parents[2]
OUTPUT = ROOT / "ui_runtime/resources/images/color_wheel.png"
LOGICAL_DIAMETER = 198
SCALE = 4
SUPERSAMPLE = 2


def generate(path: Path = OUTPUT) -> None:
    size = LOGICAL_DIAMETER * SCALE * SUPERSAMPLE
    coordinate = (np.arange(size, dtype=np.float32) + 0.5 - size / 2) / (size / 2)
    x, y = np.meshgrid(coordinate, coordinate)
    radius = np.sqrt(x * x + y * y)
    hue = (np.arctan2(y, x) / (2.0 * np.pi)) % 1.0
    saturation = np.minimum(radius, 1.0)
    sector = hue * 6.0
    index = np.floor(sector).astype(np.int8) % 6
    fraction = sector - np.floor(sector)
    value = np.ones_like(saturation)
    p = value * (1.0 - saturation)
    q = value * (1.0 - saturation * fraction)
    t = value * (1.0 - saturation * (1.0 - fraction))

    channels = np.empty((size, size, 3), dtype=np.uint8)
    choices = (
        (value, t, p), (q, value, p), (p, value, t),
        (p, q, value), (t, p, value), (value, p, q),
    )
    for sector_index, rgb in enumerate(choices):
        selected = index == sector_index
        for channel, values in enumerate(rgb):
            channels[..., channel][selected] = np.rint(
                values[selected] * 255.0).astype(np.uint8)

    # Keep RGB defined just outside the disc to avoid a dark fringe when
    # alpha is resampled by Qt. The soft one-pixel edge is fully transparent
    # outside the circle and antialiased at the source resolution.
    alpha = np.clip((1.0 - radius) * (size / 2) + 0.5, 0.0, 1.0)
    rgba = np.dstack((channels, np.rint(alpha * 255.0).astype(np.uint8)))
    image = Image.fromarray(rgba, "RGBA").resize(
        (LOGICAL_DIAMETER * SCALE, LOGICAL_DIAMETER * SCALE),
        Image.Resampling.LANCZOS)
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path, optimize=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    generate(parser.parse_args().output)
