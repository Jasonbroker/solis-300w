"""Sample SOLIS RGB565 / 01 without changing the source photo."""
import argparse
import csv
from pathlib import Path
import re
import sys

import cv2
import numpy as np
from fit565 import expand


def patches():
    source = Path(__file__).with_name('src').joinpath('photo_chart.h').read_text()
    codes = re.findall(r'0x[0-9a-f]{4}', source)
    if len(codes) != 63:
        raise ValueError('Expected 7 rows of 9 RGB565 patches')
    for i, code in enumerate(codes):
        row, col = divmod(i, 9)
        yield f'{chr(65+row)}{col+1}', int(code, 16), 24+50*col, 55+37*row


def sample(image, corners, verify):
    # Map screen coordinates to the original pixels. Do not interpolate the photo.
    screen = np.float32([[0, 0], [480, 0], [480, 320], [0, 320]])
    quad = np.float32(corners).reshape(4, 2)
    if not cv2.isContourConvex(quad) or cv2.contourArea(quad, oriented=True) <= 0:
        raise ValueError('Provide the four screen corners clockwise from top left')
    if np.any(quad < 0) or np.any(quad > image.shape[1::-1]):
        raise ValueError('Corners outside the photo')
    matrix = cv2.getPerspectiveTransform(screen, quad)
    mask = np.zeros(image.shape[:2], np.uint8)
    for name, word, x, y in patches():
        ref = expand(word)
        if verify and not np.all(image[y:y+35, x:x+48] == ref):
            raise ValueError(f'{name} differs from 0x{word:04X}')
        center = np.float32([[[x+12, y+9], [x+35, y+9], [x+35, y+25], [x+12, y+25]]])
        poly = np.rint(cv2.perspectiveTransform(center, matrix)[0]).astype(np.int32)
        mask.fill(0)
        cv2.fillConvexPoly(mask, poly, 1)
        pixels = image[mask != 0]
        if len(pixels) < 100:
            raise ValueError(f'{name} too small for sampling')
        # Average over many LCD lines. A large clipped fraction flags lost highlight detail.
        yield [name, f'{word:04X}', *ref, *pixels.mean(axis=0).round(2),
               round(100 * np.any(pixels == 255, axis=1).mean(), 2)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image')
    args = parser.add_mutually_exclusive_group(required=True)
    args.add_argument('--corners', type=float, nargs=8, metavar='XY',
                      help='screen corners in pixels, clockwise from top left')
    args.add_argument('--verify', action='store_true', help='check a 480x320 simulator capture')
    opts = parser.parse_args()
    bgr = cv2.imread(opts.image)
    if bgr is None or (opts.verify and bgr.shape[:2] != (320, 480)):
        parser.error('Cannot read image or invalid simulator size')
    corners = opts.corners or [0, 0, 480, 0, 480, 320, 0, 320]
    rows = list(sample(bgr[:, :, ::-1], corners, opts.verify))
    writer = csv.writer(sys.stdout)
    writer.writerow('patch rgb565 ref_r ref_g ref_b photo_r photo_g photo_b clipped_pct'.split())
    writer.writerows(rows)


if __name__ == '__main__':
    main()
