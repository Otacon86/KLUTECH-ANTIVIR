#!/usr/bin/env python3
"""Generate uncompressed 16-color and 256-color Windows 95/98 ICO files."""

from pathlib import Path
import struct


ROOT = Path(__file__).resolve().parents[1]
PALETTE = (
    (0, 0, 0, 0),
    (24, 35, 51, 255),
    (230, 235, 239, 255),
    (151, 166, 179, 255),
    (76, 91, 105, 255),
    (35, 91, 171, 255),
    (63, 154, 224, 255),
    (22, 57, 103, 255),
    (255, 255, 255, 255),
    (38, 163, 91, 255),
    (18, 91, 53, 255),
    (126, 211, 157, 255),
    (255, 211, 74, 255),
    (229, 152, 40, 255),
    (55, 66, 77, 255),
    (186, 199, 207, 255),
)


def _scaled(value: int, size: int) -> int:
    return int(round(value * (size - 1) / 31))


def _fill_polygon(pixels, size, points, color):
    points = [(_scaled(x, size), _scaled(y, size)) for x, y in points]
    minimum_y = max(0, min(y for _, y in points))
    maximum_y = min(size - 1, max(y for _, y in points))
    for y in range(minimum_y, maximum_y + 1):
        intersections = []
        for index, (x1, y1) in enumerate(points):
            x2, y2 = points[(index + 1) % len(points)]
            if (y1 > y) != (y2 > y):
                intersections.append(
                    x1 + (y - y1) * (x2 - x1) / float(y2 - y1)
                )
        intersections.sort()
        for index in range(0, len(intersections) - 1, 2):
            start = max(0, int(intersections[index] + 0.5))
            end = min(size - 1, int(intersections[index + 1] + 0.5))
            for x in range(start, end + 1):
                pixels[y][x] = color


def _line(pixels, size, start, end, color, thickness=1):
    x1, y1 = (_scaled(value, size) for value in start)
    x2, y2 = (_scaled(value, size) for value in end)
    dx = abs(x2 - x1)
    sx = 1 if x1 < x2 else -1
    dy = -abs(y2 - y1)
    sy = 1 if y1 < y2 else -1
    error = dx + dy
    radius = max(0, _scaled(thickness, size) // 2)
    while True:
        for offset_y in range(-radius, radius + 1):
            for offset_x in range(-radius, radius + 1):
                x = x1 + offset_x
                y = y1 + offset_y
                if 0 <= x < size and 0 <= y < size:
                    pixels[y][x] = color
        if x1 == x2 and y1 == y2:
            break
        doubled_error = 2 * error
        if doubled_error >= dy:
            error += dy
            x1 += sx
        if doubled_error <= dx:
            error += dx
            y1 += sy


def _fill_ellipse(pixels, size, center, radii, color):
    cx = _scaled(center[0], size)
    cy = _scaled(center[1], size)
    rx = max(1, _scaled(radii[0], size))
    ry = max(1, _scaled(radii[1], size))
    for y in range(max(0, cy - ry), min(size, cy + ry + 1)):
        for x in range(max(0, cx - rx), min(size, cx + rx + 1)):
            if ((x - cx) ** 2) / float(rx * rx) + \
                    ((y - cy) ** 2) / float(ry * ry) <= 1:
                pixels[y][x] = color


def _draw_shield(size, automatic):
    pixels = [[0 for _ in range(size)] for _ in range(size)]
    outer = ((16, 1), (28, 5), (27, 17), (23, 24),
             (16, 31), (9, 24), (5, 17), (4, 5))
    middle = ((16, 3), (26, 7), (25, 17), (21, 23),
              (16, 28), (11, 23), (7, 17), (6, 7))
    inner = ((16, 5), (24, 8), (23, 17), (20, 21),
             (16, 26), (12, 21), (9, 17), (8, 8))
    fill_color = 9 if automatic else 5
    highlight_color = 11 if automatic else 6
    _fill_polygon(pixels, size, outer, 1)
    _fill_polygon(pixels, size, middle, 2)
    _fill_polygon(pixels, size, inner, fill_color)
    _line(pixels, size, (8, 8), (13, 6), highlight_color)

    if automatic:
        _fill_ellipse(pixels, size, (15, 14), (7, 4), 8)
        _fill_ellipse(pixels, size, (16, 14), (2, 3), 10)
        _fill_polygon(pixels, size,
                      ((18, 8), (14, 16), (17, 16), (13, 22),
                       (22, 13), (18, 13)), 12)
        _line(pixels, size, (10, 23), (16, 27), 10, 2)
    else:
        _fill_ellipse(pixels, size, (16, 13), (6, 6), 7)
        _fill_ellipse(pixels, size, (16, 13), (4, 4), 6)
        _line(pixels, size, (10, 13), (22, 13), 8)
        _line(pixels, size, (16, 7), (16, 19), 8)
        _line(pixels, size, (11, 17), (16, 23), 8, 2)
        _line(pixels, size, (16, 23), (22, 15), 8, 2)
    return pixels


def _xor_bitmap(pixels, bits_per_pixel):
    height = len(pixels)
    width = len(pixels[0])
    stride = ((width * bits_per_pixel + 31) // 32) * 4
    output = bytearray()
    for row in reversed(pixels):
        packed = bytearray(stride)
        if bits_per_pixel == 8:
            packed[:width] = bytes(row)
        else:
            for x, color in enumerate(row):
                if x & 1:
                    packed[x // 2] |= color
                else:
                    packed[x // 2] = color << 4
        output.extend(packed)
    return bytes(output), stride


def _and_bitmap(pixels):
    height = len(pixels)
    width = len(pixels[0])
    stride = ((width + 31) // 32) * 4
    output = bytearray()
    for row in reversed(pixels):
        packed = bytearray(stride)
        for x, color in enumerate(row):
            if color == 0:
                packed[x // 8] |= 1 << (7 - (x % 8))
        output.extend(packed)
    return bytes(output), stride


def _dib_image(pixels, bits_per_pixel):
    height = len(pixels)
    width = len(pixels[0])
    color_count = 1 << bits_per_pixel
    palette = bytearray()
    for red, green, blue, reserved in PALETTE[:color_count]:
        palette.extend((blue, green, red, 0))
    palette.extend(b"\0\0\0\0" * (color_count - len(PALETTE[:color_count])))
    xor_data, _ = _xor_bitmap(pixels, bits_per_pixel)
    mask_data, _ = _and_bitmap(pixels)
    header = struct.pack(
        "<IiiHHIIiiII",
        40,
        width,
        height * 2,
        1,
        bits_per_pixel,
        0,
        0,
        0,
        0,
        color_count,
        0,
    )
    return header + bytes(palette) + xor_data + mask_data


def build_icon(automatic=False):
    frames = []
    for size, bits_per_pixel in ((16, 4), (32, 8)):
        dib = _dib_image(_draw_shield(size, automatic), bits_per_pixel)
        frames.append((size, bits_per_pixel, dib))

    directory_size = 6 + 16 * len(frames)
    offset = directory_size
    entries = []
    image_data = []
    for size, bits_per_pixel, dib in frames:
        color_count = 16 if bits_per_pixel == 4 else 0
        entries.append(
            struct.pack(
                "<BBBBHHII",
                size,
                size,
                color_count,
                0,
                1,
                bits_per_pixel,
                len(dib),
                offset,
            )
        )
        image_data.append(dib)
        offset += len(dib)
    return struct.pack("<HHH", 0, 1, len(frames)) + \
        b"".join(entries) + b"".join(image_data)


def generate_icons(output_dir=ROOT / "RES"):
    output_dir = Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    (output_dir / "KAVWIN.ICO").write_bytes(build_icon(automatic=False))
    (output_dir / "KAVAUTO.ICO").write_bytes(build_icon(automatic=True))


if __name__ == "__main__":
    generate_icons()
