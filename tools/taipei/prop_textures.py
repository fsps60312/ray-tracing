"""Zero-dependency procedural texture atlas generator for Taipei street props & MOTC signs.

Generates a single compact 1024x1280 RGB PNG (assets/props/prop_atlas.png) containing
anti-aliased MOTC road signs (incl. Traditional Chinese 停/讓/注意行人), hazard chevrons,
cabinet louvers/doors, AC fan grilles, trash/recycling icons, postbox plates, smart bus-stop
E-paper display, medical cross, fire-bay shutter, drain/tactile patterns, wide overhead
gantry boards, 14 chain-archetype storefront & fuel-canopy fascias, 5 commercial mall
crown/vertical/directory tiles, and 3 tall pylon pole sign tiles (retail, corporate, fuel).

Pure Python stdlib + tools/png_util.py.
"""

from __future__ import annotations

import math
import pathlib
import sys

_ROOT = pathlib.Path(__file__).resolve().parents[2]
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.png_util import write_png_rgb
from tools.build_cjk_font import rasterize_ttf_text_rgb

ATLAS_W = 1024
ATLAS_H = 1280
CELL = 128
TILE_PAD = 4

# (col, row, col_span, row_span) in 128x128 cell grid (8 cols x 4 rows, y=0..512)
PROP_TILES: dict[str, tuple[int, int, int, int]] = {
    # Row 0: MOTC regulatory / warning signs
    "sign_stop_tw": (0, 0, 1, 1),
    "sign_yield_tw": (1, 0, 1, 1),
    "sign_speed_50_tw": (2, 0, 1, 1),
    "sign_no_entry_tw": (3, 0, 1, 1),
    "sign_oneway_tw": (4, 0, 1, 1),
    "sign_no_parking_tw": (5, 0, 1, 1),
    "sign_hook_turn_tw": (6, 0, 1, 1),
    "sign_warn_ped_tw": (7, 0, 1, 1),
    # Row 1: more signs + street cabinets / AC / camera
    "sign_warn_signal_tw": (0, 1, 1, 1),
    "sign_guide_crossing_tw": (1, 1, 1, 1),
    "sign_chevron_hazard_tw": (2, 1, 1, 1),
    "sign_warn_ped_aux": (3, 1, 1, 1),
    "utility_box_door": (4, 1, 1, 1),
    "signal_controller_door": (5, 1, 1, 1),
    "ac_unit_front": (6, 1, 1, 1),
    "speed_camera_front": (7, 1, 1, 1),
    # Row 2: street furniture + civic + ground patterns
    "trash_bin_front": (0, 2, 1, 1),
    "postbox_red": (1, 2, 1, 1),
    "postbox_green": (2, 2, 1, 1),
    "bus_stop_panel": (3, 2, 1, 1),
    "civic_hospital_cross": (4, 2, 1, 1),
    "civic_fire_shutter": (5, 2, 1, 1),
    "drain_grate_top": (6, 2, 1, 1),
    "tactile_tile_top": (7, 2, 1, 1),
    # Row 3: wide 256x128 boards
    "overhead_gantry_board": (0, 3, 2, 1),
    "storefront_convenience_fascia": (2, 3, 2, 1),
    "storefront_pharmacy_fascia": (4, 3, 2, 1),
    "storefront_horiz_fascia": (6, 3, 2, 1),
}


# Explicit pixel rects (x0, y0, w, h) for native 4:1 chain-archetype fascia tiles (y=512..768)
PROP_RECT_TILES: dict[str, tuple[int, int, int, int]] = {
    "storefront_cvs_bluegreen": (0, 512, 256, 64),
    "storefront_cvs_redwhite": (256, 512, 256, 64),
    "storefront_supermarket": (512, 512, 256, 64),
    "storefront_drugstore_coral": (768, 512, 256, 64),
    "storefront_cafe_green": (0, 576, 256, 64),
    "storefront_cafe_amber": (256, 576, 256, 64),
    "storefront_tea_shop": (512, 576, 256, 64),
    "storefront_fastfood": (768, 576, 256, 64),
    "storefront_eatery_chain": (0, 640, 256, 64),
    "storefront_telecom_3c": (256, 640, 256, 64),
    "fuel_canopy_fascia": (512, 640, 256, 64),
    "parking_underground_fascia": (768, 640, 256, 64),
    "civic_church_fascia": (0, 704, 256, 64),
    "taipei_doorplate_green": (256, 704, 128, 64),
    # Row y=768..1024: gigantic commercial mall signs & backlit directory boards (real TTF CJK+EN)
    "mall_sign_crown_gold": (0, 768, 512, 128),
    "mall_sign_crown_red": (0, 896, 512, 128),
    "mall_sign_vertical_led": (512, 768, 128, 256),
    "mall_directory_totem": (640, 768, 192, 256),
    "commercial_directory_board": (832, 768, 192, 256),
    # Row y=1024..1280: high-rise standalone pylon pole signs (retail/hypermarket, corporate HQ, fuel)
    "pylon_sign_retail": (0, 1024, 384, 256),
    "pylon_sign_corporate": (384, 1024, 256, 256),
    "pylon_sign_fuel": (640, 1024, 192, 256),
}


def prop_tile_uv(name: str, pad: int = TILE_PAD) -> tuple[float, float, float, float]:
    """Return inset (u0, v0, u1, v1) UV rect for tile `name` (PNG top-down -> shader v=1-y/H)."""
    if name in PROP_RECT_TILES:
        x0, y0, tw, th = PROP_RECT_TILES[name]
        x1, y1 = x0 + tw, y0 + th
    else:
        col, row, cw, ch = PROP_TILES[name]
        x0 = col * CELL
        y0 = row * CELL
        x1 = x0 + cw * CELL
        y1 = y0 + ch * CELL
    u0 = (x0 + pad) / ATLAS_W
    u1 = (x1 - pad) / ATLAS_W
    v0 = 1.0 - (y1 - pad) / ATLAS_H
    v1 = 1.0 - (y0 + pad) / ATLAS_H
    return (u0, v0, u1, v1)


def _clamp01(v: float) -> float:
    return 0.0 if v < 0.0 else (1.0 if v > 1.0 else v)


def _dist_seg(px: float, py: float, x0: float, y0: float, x1: float, y1: float) -> float:
    dx, dy = x1 - x0, y1 - y0
    l2 = dx * dx + dy * dy
    if l2 < 1e-8:
        return math.hypot(px - x0, py - y0)
    t = _clamp01(((px - x0) * dx + (py - y0) * dy) / l2)
    return math.hypot(px - (x0 + t * dx), py - (y0 + t * dy))


def _sd_box(px: float, py: float, cx: float, cy: float, hx: float, hy: float) -> float:
    dx = abs(px - cx) - hx
    dy = abs(py - cy) - hy
    return math.hypot(max(dx, 0.0), max(dy, 0.0)) + min(max(dx, dy), 0.0)


def _sd_tri(
    px: float, py: float,
    ax: float, ay: float,
    bx: float, by: float,
    cx: float, cy: float,
) -> float:
    """Signed distance to triangle (negative inside, positive outside)."""
    e0x, e0y = bx - ax, by - ay
    e1x, e1y = cx - bx, cy - by
    e2x, e2y = ax - cx, ay - cy
    v0x, v0y = px - ax, py - ay
    v1x, v1y = px - bx, py - by
    v2x, v2y = px - cx, py - cy
    d0 = _dist_seg(px, py, ax, ay, bx, by)
    d1 = _dist_seg(px, py, bx, by, cx, cy)
    d2 = _dist_seg(px, py, cx, cy, ax, ay)
    d = min(d0, d1, d2)
    s = 1.0 if (e0x * e1y - e0y * e1x) >= 0.0 else -1.0
    c0 = s * (e0x * v0y - e0y * v0x)
    c1 = s * (e1x * v1y - e1y * v1x)
    c2 = s * (e2x * v2y - e2y * v2x)
    if c0 >= 0.0 and c1 >= 0.0 and c2 >= 0.0:
        return -d
    return d


def _sd_regular_poly(px: float, py: float, cx: float, cy: float, r_in: float, n: int, rot_rad: float = 0.0) -> float:
    """Signed distance to regular convex n-gon centered at (cx, cy) with vertex radius r_in."""
    pts = [
        (cx + r_in * math.cos(rot_rad + (i / n) * 2.0 * math.pi),
         cy + r_in * math.sin(rot_rad + (i / n) * 2.0 * math.pi))
        for i in range(n)
    ]
    min_d = 1e9
    inside = True
    for i in range(n):
        ax, ay = pts[i]
        bx, by = pts[(i + 1) % n]
        min_d = min(min_d, _dist_seg(px, py, ax, ay, bx, by))
        if (bx - ax) * (py - ay) - (by - ay) * (px - ax) < 0.0:
            inside = False
    return -min_d if inside else min_d


class _TileCanvas:
    """Lightweight RGB tile rasterizer with anti-aliased SDF primitives."""

    def __init__(self, w: int, h: int, bg: tuple[int, int, int]) -> None:
        self.w = w
        self.h = h
        self.buf = bytearray(bg) * (w * h)

    def _blend_px(self, x: int, y: int, col: tuple[int, int, int], a: float) -> None:
        if x < 0 or x >= self.w or y < 0 or y >= self.h or a <= 0.0:
            return
        if a >= 1.0:
            i = (y * self.w + x) * 3
            self.buf[i] = col[0]
            self.buf[i + 1] = col[1]
            self.buf[i + 2] = col[2]
            return
        i = (y * self.w + x) * 3
        ia = 1.0 - a
        self.buf[i] = int(self.buf[i] * ia + col[0] * a + 0.5)
        self.buf[i + 1] = int(self.buf[i + 1] * ia + col[1] * a + 0.5)
        self.buf[i + 2] = int(self.buf[i + 2] * ia + col[2] * a + 0.5)

    def fill_rect(self, x0: float, y0: float, x1: float, y1: float, col: tuple[int, int, int]) -> None:
        ix0 = max(0, int(math.floor(x0 - 1.0)))
        ix1 = min(self.w, int(math.ceil(x1 + 1.0)))
        iy0 = max(0, int(math.floor(y0 - 1.0)))
        iy1 = min(self.h, int(math.ceil(y1 + 1.0)))
        cx, cy = 0.5 * (x0 + x1), 0.5 * (y0 + y1)
        hx, hy = 0.5 * (x1 - x0), 0.5 * (y1 - y0)
        for y in range(iy0, iy1):
            py = y + 0.5
            for x in range(ix0, ix1):
                d = _sd_box(x + 0.5, py, cx, cy, hx, hy)
                if d < 0.7:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def stroke_rect(self, x0: float, y0: float, x1: float, y1: float, t: float, col: tuple[int, int, int]) -> None:
        self.line(x0, y0, x1, y0, t, col)
        self.line(x1, y0, x1, y1, t, col)
        self.line(x1, y1, x0, y1, t, col)
        self.line(x0, y1, x0, y0, t, col)

    def fill_circle(self, cx: float, cy: float, r: float, col: tuple[int, int, int]) -> None:
        ix0 = max(0, int(math.floor(cx - r - 1.5)))
        ix1 = min(self.w, int(math.ceil(cx + r + 1.5)))
        iy0 = max(0, int(math.floor(cy - r - 1.5)))
        iy1 = min(self.h, int(math.ceil(cy + r + 1.5)))
        for y in range(iy0, iy1):
            dy = y + 0.5 - cy
            for x in range(ix0, ix1):
                d = math.hypot(x + 0.5 - cx, dy) - r
                if d < 0.75:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def stroke_circle(self, cx: float, cy: float, r: float, t: float, col: tuple[int, int, int]) -> None:
        ht = 0.5 * t
        ix0 = max(0, int(math.floor(cx - r - ht - 1.5)))
        ix1 = min(self.w, int(math.ceil(cx + r + ht + 1.5)))
        iy0 = max(0, int(math.floor(cy - r - ht - 1.5)))
        iy1 = min(self.h, int(math.ceil(cy + r + ht + 1.5)))
        for y in range(iy0, iy1):
            dy = y + 0.5 - cy
            for x in range(ix0, ix1):
                d = abs(math.hypot(x + 0.5 - cx, dy) - r) - ht
                if d < 0.75:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def fill_tri(
        self,
        ax: float, ay: float, bx: float, by: float, cx: float, cy: float,
        col: tuple[int, int, int],
    ) -> None:
        ix0 = max(0, int(math.floor(min(ax, bx, cx) - 1.5)))
        ix1 = min(self.w, int(math.ceil(max(ax, bx, cx) + 1.5)))
        iy0 = max(0, int(math.floor(min(ay, by, cy) - 1.5)))
        iy1 = min(self.h, int(math.ceil(max(ay, by, cy) + 1.5)))
        for y in range(iy0, iy1):
            py = y + 0.5
            for x in range(ix0, ix1):
                d = _sd_tri(x + 0.5, py, ax, ay, bx, by, cx, cy)
                if d < 0.75:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def fill_poly(self, cx: float, cy: float, r: float, n: int, rot_rad: float, col: tuple[int, int, int]) -> None:
        ix0 = max(0, int(math.floor(cx - r - 1.5)))
        ix1 = min(self.w, int(math.ceil(cx + r + 1.5)))
        iy0 = max(0, int(math.floor(cy - r - 1.5)))
        iy1 = min(self.h, int(math.ceil(cy + r + 1.5)))
        for y in range(iy0, iy1):
            py = y + 0.5
            for x in range(ix0, ix1):
                d = _sd_regular_poly(x + 0.5, py, cx, cy, r, n, rot_rad)
                if d < 0.75:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def line(self, x0: float, y0: float, x1: float, y1: float, width: float, col: tuple[int, int, int]) -> None:
        hr = 0.5 * width
        ix0 = max(0, int(math.floor(min(x0, x1) - hr - 1.5)))
        ix1 = min(self.w, int(math.ceil(max(x0, x1) + hr + 1.5)))
        iy0 = max(0, int(math.floor(min(y0, y1) - hr - 1.5)))
        iy1 = min(self.h, int(math.ceil(max(y0, y1) + hr + 1.5)))
        for y in range(iy0, iy1):
            py = y + 0.5
            for x in range(ix0, ix1):
                d = _dist_seg(x + 0.5, py, x0, y0, x1, y1) - hr
                if d < 0.75:
                    self._blend_px(x, y, col, _clamp01(0.5 - d))

    def draw_glyph(
        self,
        strokes: tuple[tuple[float, float, float, float], ...],
        gx: float, gy: float, gw: float, gh: float,
        sw: float, col: tuple[int, int, int],
    ) -> None:
        for sx0, sy0, sx1, sy1 in strokes:
            self.line(gx + sx0 * gw, gy + sy0 * gh, gx + sx1 * gw, gy + sy1 * gh, sw, col)


# Geometric sans-serif (黑體) vector stroke tables in normalized [0..1]x[0..1] space
# (x=0 left, x=1 right, y=0 top, y=1 bottom). `停` matches src/io/cjk_stencils.h.
_GLYPH_TING = (
    # Left 亻
    (0.28, 0.09, 0.09, 0.46),
    (0.22, 0.29, 0.22, 0.94),
    # Right 亭: dot + horizontal
    (0.61, 0.06, 0.64, 0.16),
    (0.35, 0.17, 0.90, 0.17),
    # 口
    (0.44, 0.27, 0.81, 0.27),
    (0.44, 0.27, 0.44, 0.43),
    (0.81, 0.27, 0.81, 0.43),
    (0.44, 0.43, 0.81, 0.43),
    # 冖
    (0.35, 0.53, 0.90, 0.53),
    (0.35, 0.53, 0.35, 0.66),
    (0.90, 0.53, 0.90, 0.66),
    # 丁
    (0.41, 0.65, 0.85, 0.65),
    (0.63, 0.65, 0.63, 0.94),
    (0.63, 0.94, 0.49, 0.89),
)

_GLYPH_RANG = (
    # Left 言 radical
    (0.19, 0.08, 0.24, 0.18),
    (0.06, 0.24, 0.36, 0.24),
    (0.10, 0.38, 0.32, 0.38),
    (0.10, 0.52, 0.32, 0.52),
    (0.10, 0.66, 0.32, 0.66),
    (0.10, 0.66, 0.10, 0.90),
    (0.32, 0.66, 0.32, 0.90),
    (0.10, 0.90, 0.32, 0.90),
    # Right 襄 component: top 亠 + twin 口 + 井 + 𧘇
    (0.66, 0.05, 0.69, 0.14),
    (0.42, 0.16, 0.92, 0.16),
    (0.45, 0.25, 0.63, 0.25),
    (0.45, 0.25, 0.45, 0.38),
    (0.63, 0.25, 0.63, 0.38),
    (0.45, 0.38, 0.63, 0.38),
    (0.71, 0.25, 0.89, 0.25),
    (0.71, 0.25, 0.71, 0.38),
    (0.89, 0.25, 0.89, 0.38),
    (0.71, 0.38, 0.89, 0.38),
    # 井 grid
    (0.44, 0.48, 0.90, 0.48),
    (0.44, 0.59, 0.90, 0.59),
    (0.40, 0.70, 0.94, 0.70),
    (0.56, 0.42, 0.56, 0.70),
    (0.78, 0.42, 0.78, 0.70),
    # Bottom legs
    (0.58, 0.70, 0.39, 0.93),
    (0.51, 0.80, 0.51, 0.95),
    (0.51, 0.95, 0.65, 0.89),
    (0.86, 0.74, 0.72, 0.84),
    (0.66, 0.74, 0.92, 0.94),
)

_GLYPH_ZHU = (
    # 氵
    (0.14, 0.14, 0.24, 0.24),
    (0.09, 0.39, 0.20, 0.49),
    (0.12, 0.88, 0.22, 0.63),
    # 主
    (0.59, 0.08, 0.63, 0.20),
    (0.35, 0.26, 0.90, 0.26),
    (0.62, 0.26, 0.62, 0.88),
    (0.39, 0.55, 0.86, 0.55),
    (0.30, 0.88, 0.94, 0.88),
)

_GLYPH_YI = (
    # 立
    (0.48, 0.06, 0.51, 0.14),
    (0.20, 0.16, 0.80, 0.16),
    (0.32, 0.17, 0.38, 0.28),
    (0.68, 0.17, 0.62, 0.28),
    (0.12, 0.31, 0.88, 0.31),
    # 日
    (0.24, 0.40, 0.76, 0.40),
    (0.24, 0.40, 0.24, 0.64),
    (0.76, 0.40, 0.76, 0.64),
    (0.24, 0.52, 0.76, 0.52),
    (0.24, 0.64, 0.76, 0.64),
    # 心
    (0.19, 0.75, 0.12, 0.90),
    (0.33, 0.74, 0.38, 0.92),
    (0.38, 0.92, 0.72, 0.92),
    (0.72, 0.92, 0.76, 0.83),
    (0.50, 0.72, 0.58, 0.82),
    (0.82, 0.73, 0.92, 0.86),
)

_GLYPH_XING = (
    (0.34, 0.09, 0.10, 0.31),
    (0.36, 0.32, 0.09, 0.59),
    (0.25, 0.45, 0.25, 0.94),
    (0.46, 0.16, 0.87, 0.16),
    (0.41, 0.41, 0.92, 0.41),
    (0.71, 0.41, 0.71, 0.94),
    (0.71, 0.94, 0.56, 0.89),
)

_GLYPH_REN = (
    (0.50, 0.10, 0.45, 0.44),
    (0.45, 0.44, 0.14, 0.92),
    (0.45, 0.44, 0.86, 0.92),
)

# Color palette (sRGB 0..255)
C_RED = (206, 26, 26)
C_BLUE = (14, 86, 174)
C_GREEN = (16, 108, 64)
C_GREEN_BRIGHT = (16, 146, 72)
C_ORANGE = (232, 104, 18)
C_YELLOW = (244, 198, 18)
C_WHITE = (246, 246, 242)
C_OFFWHITE = (224, 224, 218)
C_BLACK = (20, 22, 26)
C_DARK_GREY = (46, 50, 56)
C_MID_GREY = (128, 134, 140)
C_STEEL = (188, 194, 200)
C_STEEL_DARK = (140, 146, 154)
C_SAGE = (110, 132, 114)
C_SAGE_DARK = (62, 76, 66)
C_POST_RED = (194, 34, 28)
C_POST_GREEN = (24, 108, 56)
C_NAVY = (22, 52, 108)
C_AMBER = (240, 160, 24)


def _draw_walker(tc: _TileCanvas, cx: float, cy: float, s: float, col: tuple[int, int, int]) -> None:
    """Crisp MOTC walking-pedestrian pictogram centered around (cx, cy) with height ~s."""
    # Head
    tc.fill_circle(cx - s * 0.03, cy - s * 0.36, s * 0.11, col)
    # Torso (slightly leaning forward)
    tc.line(cx - s * 0.02, cy - s * 0.21, cx + s * 0.02, cy + s * 0.08, s * 0.16, col)
    # Arms swinging
    tc.line(cx - s * 0.02, cy - s * 0.18, cx - s * 0.22, cy - s * 0.02, s * 0.09, col)
    tc.line(cx - s * 0.02, cy - s * 0.18, cx + s * 0.20, cy + s * 0.02, s * 0.09, col)
    # Stride legs
    tc.line(cx + s * 0.01, cy + s * 0.05, cx - s * 0.20, cy + s * 0.38, s * 0.11, col)
    tc.line(cx + s * 0.03, cy + s * 0.05, cx + s * 0.21, cy + s * 0.38, s * 0.11, col)


def _draw_sign_stop() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    r = CELL * 0.5 - TILE_PAD
    rot = math.radians(22.5)
    tc.fill_poly(64.0, 64.0, r, 8, rot, C_WHITE)
    tc.fill_poly(64.0, 64.0, r - 6.0, 8, rot, C_RED)
    tc.draw_glyph(_GLYPH_TING, 30.0, 30.0, 68.0, 68.0, 6.2, C_WHITE)
    return tc


def _draw_sign_yield() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    p = float(TILE_PAD)
    s = float(CELL)
    # Inverted triangle aligned to UV corners: top-left (p,p), top-right (s-p,p), bottom-center (s/2, s-p)
    tc.fill_tri(p, p, s - p, p, s * 0.5, s - p, C_RED)
    tc.fill_tri(p + 15.0, p + 10.0, s - p - 15.0, p + 10.0, s * 0.5, s - p - 18.0, C_WHITE)
    tc.draw_glyph(_GLYPH_RANG, 45.0, 21.0, 38.0, 39.0, 2.9, C_BLACK)
    return tc


def _draw_sign_speed_50() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    r = CELL * 0.5 - TILE_PAD
    tc.fill_circle(64.0, 64.0, r, C_RED)
    tc.fill_circle(64.0, 64.0, r - 12.5, C_WHITE)
    # Bold highway gothic '5' (left)
    tc.line(35.0, 43.0, 56.0, 43.0, 8.2, C_BLACK)
    tc.line(35.0, 43.0, 34.0, 62.0, 8.2, C_BLACK)
    tc.line(34.0, 61.0, 48.0, 60.0, 8.0, C_BLACK)
    tc.line(48.0, 60.0, 57.0, 67.0, 8.0, C_BLACK)
    tc.line(57.0, 67.0, 57.0, 77.0, 8.2, C_BLACK)
    tc.line(57.0, 77.0, 48.0, 85.0, 8.0, C_BLACK)
    tc.line(48.0, 85.0, 36.0, 84.0, 8.0, C_BLACK)
    # Bold highway gothic '0' (right)
    tc.line(74.0, 44.0, 89.0, 44.0, 8.0, C_BLACK)
    tc.line(74.0, 84.0, 89.0, 84.0, 8.0, C_BLACK)
    tc.line(72.0, 48.0, 72.0, 80.0, 8.2, C_BLACK)
    tc.line(91.0, 48.0, 91.0, 80.0, 8.2, C_BLACK)
    return tc


def _draw_sign_no_entry() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    r = CELL * 0.5 - TILE_PAD
    tc.fill_circle(64.0, 64.0, r, C_WHITE)
    tc.fill_circle(64.0, 64.0, r - 4.0, C_RED)
    tc.fill_rect(22.0, 53.0, 106.0, 75.0, C_WHITE)
    return tc


def _draw_sign_oneway() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_BLUE)
    tc.fill_rect(6.0, 6.0, 122.0, 122.0, C_WHITE)
    tc.fill_rect(12.0, 12.0, 116.0, 116.0, C_BLUE)
    # Bold symmetric upward arrow
    tc.fill_rect(51.0, 54.0, 77.0, 108.0, C_WHITE)
    tc.fill_tri(28.0, 58.0, 100.0, 58.0, 64.0, 20.0, C_WHITE)
    return tc


def _draw_sign_no_parking() -> _TileCanvas:
    """MOTC circular NO STOPPING (禁止臨時停車): blue center, thick red border & diagonal red X."""
    tc = _TileCanvas(CELL, CELL, C_RED)
    r = CELL * 0.5 - TILE_PAD
    tc.fill_circle(64.0, 64.0, r, C_RED)
    tc.fill_circle(64.0, 64.0, r - 12.5, C_BLUE)
    # Flat crisp diagonal red X bars inside the blue field (zero 3D tube shadow!)
    d = r - 14.0
    off = d * 0.7071
    tc.line(64.0 - off, 64.0 - off, 64.0 + off, 64.0 + off, 12.0, C_RED)
    tc.line(64.0 - off, 64.0 + off, 64.0 + off, 64.0 - off, 12.0, C_RED)
    # Re-stroke outer red ring cleanly so ends of X blend seamlessly
    tc.stroke_circle(64.0, 64.0, r - 6.25, 12.5, C_RED)
    return tc


def _draw_sign_hook_turn() -> _TileCanvas:
    """MOTC blue circular two-stage left turn (機慢車兩段左轉): hook arrow + scooter icon."""
    tc = _TileCanvas(CELL, CELL, C_BLUE)
    r = CELL * 0.5 - TILE_PAD
    tc.fill_circle(64.0, 64.0, r, C_WHITE)
    tc.fill_circle(64.0, 64.0, r - 4.0, C_BLUE)
    # Vertical stem rising on right, turning left with arrowhead
    tc.line(86.0, 96.0, 86.0, 42.0, 10.0, C_WHITE)
    tc.line(86.0, 42.0, 44.0, 42.0, 10.0, C_WHITE)
    tc.fill_tri(48.0, 26.0, 48.0, 58.0, 24.0, 42.0, C_WHITE)
    # Clean scooter pictogram at lower-left
    tc.fill_circle(34.0, 89.0, 7.0, C_WHITE)
    tc.fill_circle(62.0, 89.0, 7.0, C_WHITE)
    tc.fill_circle(34.0, 89.0, 3.0, C_BLUE)
    tc.fill_circle(62.0, 89.0, 3.0, C_BLUE)
    tc.line(34.0, 86.0, 40.0, 70.0, 6.0, C_WHITE)
    tc.line(40.0, 70.0, 46.0, 70.0, 5.0, C_WHITE)
    tc.fill_rect(42.0, 77.0, 65.0, 85.0, C_WHITE)
    tc.line(48.0, 76.0, 66.0, 76.0, 6.0, C_WHITE)
    return tc


def _draw_sign_warn_ped() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    p = float(TILE_PAD)
    s = float(CELL)
    tc.fill_tri(s * 0.5, p, p, s - p, s - p, s - p, C_RED)
    tc.fill_tri(s * 0.5, p + 20.0, p + 18.0, s - p - 12.0, s - p - 18.0, s - p - 12.0, C_WHITE)
    _draw_walker(tc, 64.0, 76.0, 46.0, C_BLACK)
    # Crosswalk dashes along base
    for bx in (40.0, 54.0, 68.0, 82.0):
        tc.fill_rect(bx, 98.0, bx + 8.0, 104.0, C_BLACK)
    return tc


def _draw_sign_warn_signal() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_RED)
    p = float(TILE_PAD)
    s = float(CELL)
    tc.fill_tri(s * 0.5, p, p, s - p, s - p, s - p, C_RED)
    tc.fill_tri(s * 0.5, p + 20.0, p + 18.0, s - p - 12.0, s - p - 18.0, s - p - 12.0, C_WHITE)
    tc.fill_rect(52.0, 50.0, 76.0, 102.0, C_BLACK)
    tc.fill_circle(64.0, 60.5, 6.8, C_RED)
    tc.fill_circle(64.0, 76.0, 6.8, C_YELLOW)
    tc.fill_circle(64.0, 91.5, 6.8, C_GREEN_BRIGHT)
    return tc


def _draw_sign_guide_crossing() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_BLUE)
    tc.fill_rect(6.0, 6.0, 122.0, 122.0, C_WHITE)
    tc.fill_rect(11.0, 11.0, 117.0, 117.0, C_BLUE)
    tc.fill_tri(64.0, 22.0, 19.0, 106.0, 109.0, 106.0, C_WHITE)
    _draw_walker(tc, 64.0, 68.0, 48.0, C_BLACK)
    for bx in (35.0, 49.0, 63.0, 77.0, 91.0):
        tc.fill_rect(bx - 3.5, 92.0, bx + 3.5, 99.0, C_BLACK)
    return tc


def _draw_sign_chevron_hazard() -> _TileCanvas:
    """Authentic MOTC alternating 45° diagonal yellow/black hazard marker."""
    tc = _TileCanvas(CELL, CELL, C_YELLOW)
    period = 36.0
    for y in range(CELL):
        for x in range(CELL):
            phase = ((x + y) % period) / period
            col = C_BLACK if phase < 0.48 else C_YELLOW
            i = (y * CELL + x) * 3
            tc.buf[i] = col[0]
            tc.buf[i + 1] = col[1]
            tc.buf[i + 2] = col[2]
    return tc


def _draw_sign_warn_ped_aux() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_YELLOW)
    tc.stroke_rect(7.0, 12.0, 121.0, 116.0, 6.0, C_BLACK)
    # 4 crisp Traditional Chinese chars '注意行人' (aspect-compensated for 3.3:1 yellow aux plate)
    chars = (_GLYPH_ZHU, _GLYPH_YI, _GLYPH_XING, _GLYPH_REN)
    for idx, ch in enumerate(chars):
        tc.draw_glyph(ch, 14.0 + idx * 25.5, 26.0, 22.0, 76.0, 3.0, C_BLACK)
    return tc


def _draw_utility_box_door() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_SAGE)
    # Subtle perimeter border & recessed center double-door seam
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 3.0, C_SAGE_DARK)
    tc.fill_rect(62.0, 8.0, 66.0, 120.0, C_SAGE_DARK)
    # Top & bottom vent louver slats on both doors
    for dx in (16.0, 74.0):
        for ly in (20.0, 28.0, 36.0, 88.0, 96.0, 104.0):
            tc.fill_rect(dx, ly, dx + 38.0, ly + 4.5, C_SAGE_DARK)
    # Brushed latch handles
    tc.fill_rect(51.0, 58.0, 57.0, 74.0, C_STEEL)
    tc.fill_rect(71.0, 58.0, 77.0, 74.0, C_STEEL)
    # Small yellow high-voltage triangle emblem
    tc.fill_tri(93.0, 52.0, 81.0, 72.0, 105.0, 72.0, C_YELLOW)
    tc.line(93.0, 57.0, 91.0, 65.0, 2.2, C_BLACK)
    tc.line(91.0, 65.0, 95.0, 64.0, 2.0, C_BLACK)
    tc.line(95.0, 64.0, 92.5, 70.0, 2.2, C_BLACK)
    return tc


def _draw_signal_controller_door() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_STEEL)
    tc.stroke_rect(8.0, 8.0, 120.0, 120.0, 4.0, C_DARK_GREY)
    tc.fill_rect(12.0, 12.0, 116.0, 116.0, (198, 204, 210))
    # Subtle door seam & lower cooling louver slats
    tc.fill_rect(18.0, 18.0, 110.0, 110.0, (190, 196, 202))
    tc.stroke_rect(18.0, 18.0, 110.0, 110.0, 2.5, C_STEEL_DARK)
    for ly in (78.0, 85.0, 92.0, 99.0):
        tc.fill_rect(28.0, ly, 100.0, ly + 4.0, C_DARK_GREY)
    # Latch handle + small Taipei municipal blue/white ID plate
    tc.fill_rect(96.0, 48.0, 104.0, 68.0, C_DARK_GREY)
    tc.fill_rect(30.0, 28.0, 66.0, 44.0, C_BLUE)
    tc.fill_rect(34.0, 33.0, 62.0, 39.0, C_WHITE)
    return tc


def _draw_ac_unit_front() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, (214, 212, 204))
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 3.0, C_MID_GREY)
    # Dark circular fan grille on viewer-left
    tc.fill_circle(48.0, 64.0, 38.0, C_BLACK)
    # Stylized 3 fan blades inside dark cavity
    for ang_deg in (30.0, 150.0, 270.0):
        a = math.radians(ang_deg)
        tc.line(48.0, 64.0, 48.0 + 30.0 * math.cos(a), 64.0 + 30.0 * math.sin(a), 14.0, (44, 48, 54))
    tc.fill_circle(48.0, 64.0, 9.0, (60, 64, 70))
    for rr in (16.0, 24.0, 32.0):
        tc.stroke_circle(48.0, 64.0, rr, 2.0, (92, 96, 102))
    # Right-side intake louver vents & small badge
    tc.fill_rect(92.0, 14.0, 95.0, 114.0, C_MID_GREY)
    for ly in range(26, 98, 9):
        tc.fill_rect(100.0, float(ly), 116.0, float(ly + 4), (110, 114, 118))
    tc.fill_rect(100.0, 102.0, 116.0, 110.0, C_BLUE)
    return tc


def _draw_speed_camera_front() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, (148, 150, 146))
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 4.0, C_DARK_GREY)
    # Upper telephoto circular lens housing
    tc.fill_rect(22.0, 16.0, 106.0, 66.0, C_BLACK)
    tc.stroke_circle(64.0, 41.0, 20.0, 4.0, C_STEEL_DARK)
    tc.fill_circle(64.0, 41.0, 14.0, (16, 26, 38))
    tc.fill_circle(59.0, 36.0, 4.5, (110, 155, 196))
    # Lower flash diffuser window
    tc.fill_rect(24.0, 76.0, 104.0, 110.0, C_DARK_GREY)
    tc.fill_rect(29.0, 81.0, 99.0, 105.0, (216, 224, 232))
    for lx in range(36, 96, 8):
        tc.line(float(lx), 82.0, float(lx), 104.0, 1.5, (170, 182, 196))
    return tc


def _draw_trash_bin_front() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_STEEL)
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 3.0, C_DARK_GREY)
    tc.fill_rect(62.5, 8.0, 65.5, 120.0, C_DARK_GREY)
    # Left blue (general waste) badge + icon
    tc.fill_rect(14.0, 28.0, 56.0, 92.0, C_BLUE)
    tc.fill_rect(20.0, 34.0, 50.0, 42.0, C_WHITE)
    tc.fill_rect(26.0, 52.0, 44.0, 80.0, C_WHITE)
    tc.fill_rect(29.0, 57.0, 41.0, 76.0, C_BLUE)
    # Right green (recycling) badge + triangle arrow icon
    tc.fill_rect(72.0, 28.0, 114.0, 92.0, C_GREEN)
    tc.fill_rect(78.0, 34.0, 108.0, 42.0, C_WHITE)
    tc.line(93.0, 50.0, 80.0, 76.0, 4.5, C_WHITE)
    tc.line(80.0, 76.0, 106.0, 76.0, 4.5, C_WHITE)
    tc.line(106.0, 76.0, 93.0, 50.0, 4.5, C_WHITE)
    return tc


def _draw_postbox(bg: tuple[int, int, int]) -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, bg)
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 4.0, C_DARK_GREY)
    # Mail drop slot with metallic hood lip
    tc.fill_rect(20.0, 22.0, 108.0, 38.0, C_BLACK)
    tc.fill_rect(18.0, 18.0, 110.0, 23.0, C_STEEL)
    # White collection schedule plate
    tc.fill_rect(24.0, 54.0, 104.0, 98.0, C_WHITE)
    tc.fill_rect(28.0, 58.0, 100.0, 67.0, bg)
    for ly in (74.0, 82.0, 90.0):
        tc.fill_rect(32.0, ly, 92.0, ly + 4.0, C_DARK_GREY)
    # Small brass keyhole dot
    tc.fill_circle(98.0, 108.0, 4.0, C_STEEL)
    return tc


def _draw_bus_stop_panel() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_OFFWHITE)
    tc.stroke_rect(5.0, 5.0, 123.0, 123.0, 4.0, C_DARK_GREY)
    # Blue MOTC top header with bus icon
    tc.fill_rect(8.0, 8.0, 120.0, 36.0, C_BLUE)
    tc.fill_rect(20.0, 14.0, 46.0, 30.0, C_WHITE)
    tc.fill_rect(23.0, 17.0, 43.0, 24.0, C_BLUE)
    tc.fill_rect(54.0, 18.0, 108.0, 26.0, C_WHITE)
    # Clean timetable rows
    for r in range(5):
        ry = 44.0 + r * 15.0
        tc.fill_rect(14.0, ry, 42.0, ry + 10.0, C_BLUE if r % 2 == 0 else C_GREEN)
        tc.fill_rect(48.0, ry + 2.0, 92.0, ry + 8.0, C_DARK_GREY)
        tc.fill_rect(98.0, ry + 1.0, 114.0, ry + 9.0, C_AMBER if r == 0 else C_MID_GREY)
    return tc


def _draw_civic_hospital_cross() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, C_WHITE)
    tc.stroke_rect(8.0, 8.0, 120.0, 120.0, 4.0, C_GREEN)
    tc.fill_rect(50.0, 22.0, 78.0, 106.0, C_RED)
    tc.fill_rect(22.0, 50.0, 106.0, 78.0, C_RED)
    return tc


def _draw_civic_fire_shutter() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, (142, 148, 154))
    for y in range(CELL):
        phase = y % 12
        shade = 166 if phase < 4 else (138 if phase < 8 else 108)
        if y >= CELL - 10:
            shade = 42
        for x in range(CELL):
            i = (y * CELL + x) * 3
            s = shade
            if x < 6 or x >= CELL - 6:
                s = max(32, s - 28)
            tc.buf[i] = s
            tc.buf[i + 1] = min(255, s + 2)
            tc.buf[i + 2] = min(255, s + 6)
    return tc


def _draw_drain_grate_top() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, (68, 70, 74))
    tc.stroke_rect(6.0, 6.0, 122.0, 122.0, 8.0, (92, 95, 100))
    for sx in range(18, 112, 14):
        tc.fill_rect(float(sx), 16.0, float(sx + 8), 112.0, (18, 20, 22))
    tc.fill_rect(10.0, 60.0, 118.0, 68.0, (82, 85, 90))
    return tc


def _draw_tactile_tile_top() -> _TileCanvas:
    tc = _TileCanvas(CELL, CELL, (226, 174, 24))
    for sx in (16.0, 38.0, 60.0, 82.0, 104.0):
        tc.fill_rect(sx - 5.0, 8.0, sx + 5.0, 120.0, (248, 204, 48))
        tc.fill_rect(sx + 5.0, 8.0, sx + 8.0, 120.0, (180, 132, 12))
    return tc


def _draw_overhead_gantry_board() -> _TileCanvas:
    tc = _TileCanvas(CELL * 2, CELL, C_GREEN)
    tc.stroke_rect(9.0, 9.0, 247.0, 119.0, 6.0, C_WHITE)
    # White highway shield badge on left + destination bars
    tc.fill_rect(22.0, 22.0, 56.0, 56.0, C_WHITE)
    tc.fill_rect(28.0, 30.0, 50.0, 48.0, C_GREEN)
    tc.fill_rect(68.0, 24.0, 226.0, 44.0, C_WHITE)
    tc.fill_rect(68.0, 54.0, 184.0, 68.0, C_WHITE)
    # Twin upward lane arrows
    for ax in (96.0, 180.0):
        tc.fill_rect(ax - 7.0, 86.0, ax + 7.0, 112.0, C_WHITE)
        tc.fill_tri(ax - 18.0, 92.0, ax + 18.0, 92.0, ax, 73.0, C_WHITE)
    return tc


def _draw_storefront_convenience_fascia() -> _TileCanvas:
    tc = _TileCanvas(CELL * 2, CELL, C_WHITE)
    tc.fill_rect(4.0, 8.0, 252.0, 32.0, C_ORANGE)
    tc.fill_rect(4.0, 36.0, 252.0, 56.0, C_GREEN_BRIGHT)
    tc.fill_rect(64.0, 66.0, 192.0, 88.0, C_GREEN)
    tc.fill_rect(4.0, 98.0, 252.0, 120.0, C_POST_RED)
    return tc


def _draw_storefront_pharmacy_fascia() -> _TileCanvas:
    tc = _TileCanvas(CELL * 2, CELL, C_WHITE)
    tc.fill_rect(4.0, 6.0, 252.0, 22.0, C_GREEN_BRIGHT)
    tc.fill_rect(4.0, 106.0, 252.0, 122.0, C_GREEN_BRIGHT)
    # Bold emerald medical cross (aspect-compensated so it renders square on 4.6x0.97m fascia)
    tc.fill_rect(35.0, 30.0, 45.0, 98.0, C_GREEN_BRIGHT)
    tc.fill_rect(25.0, 52.0, 55.0, 76.0, C_GREEN_BRIGHT)
    # Stylized generic lettering blocks
    for bx in (76.0, 116.0, 156.0, 196.0):
        tc.fill_rect(bx, 42.0, bx + 22.0, 86.0, C_GREEN)
    return tc


def _draw_storefront_horiz_fascia() -> _TileCanvas:
    tc = _TileCanvas(CELL * 2, CELL, C_WHITE)
    tc.stroke_rect(6.0, 6.0, 250.0, 122.0, 5.0, C_DARK_GREY)
    tc.fill_rect(12.0, 12.0, 244.0, 34.0, C_BLUE)
    for bx in (28.0, 72.0, 116.0, 160.0, 204.0):
        tc.fill_rect(bx, 50.0, bx + 22.0, 96.0, C_DARK_GREY)
    return tc


# --- Native 256x64 zero-trademark chain-archetype fascia tiles (Rows 4-5) ---

def _draw_cvs_bluegreen() -> _TileCanvas:
    tc = _TileCanvas(256, 64, C_WHITE)
    tc.fill_rect(0.0, 0.0, 256.0, 18.0, (0, 152, 214))
    tc.fill_rect(0.0, 46.0, 256.0, 64.0, (0, 158, 92))
    # Stylized geometric square emblem on left + clean typographic bars
    tc.fill_rect(22.0, 22.0, 44.0, 42.0, (0, 152, 214))
    tc.fill_rect(27.0, 27.0, 39.0, 37.0, C_WHITE)
    tc.fill_rect(31.0, 31.0, 35.0, 33.0, (0, 158, 92))
    for bx in (62.0, 92.0, 122.0, 152.0, 182.0, 212.0):
        tc.fill_rect(bx, 25.0, bx + 18.0, 39.0, (0, 110, 158))
    return tc


def _draw_cvs_redwhite() -> _TileCanvas:
    tc = _TileCanvas(256, 64, C_WHITE)
    tc.fill_rect(0.0, 0.0, 256.0, 22.0, (206, 28, 38))
    tc.fill_rect(0.0, 48.0, 256.0, 64.0, (206, 28, 38))
    tc.fill_circle(34.0, 35.0, 10.0, (206, 28, 38))
    tc.fill_circle(34.0, 35.0, 4.5, C_WHITE)
    for bx in (60.0, 94.0, 128.0, 162.0, 196.0):
        tc.fill_rect(bx, 28.0, bx + 20.0, 42.0, (176, 24, 34))
    return tc


def _draw_supermarket() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (16, 72, 164))
    tc.fill_rect(0.0, 50.0, 256.0, 64.0, (214, 36, 40))
    tc.fill_rect(0.0, 46.0, 256.0, 50.0, C_YELLOW)
    # Minimalist shopping-basket icon
    tc.fill_rect(22.0, 22.0, 50.0, 38.0, C_WHITE)
    tc.line(26.0, 22.0, 31.0, 13.0, 3.0, C_WHITE)
    tc.line(46.0, 22.0, 41.0, 13.0, 3.0, C_WHITE)
    tc.fill_rect(27.0, 26.0, 45.0, 34.0, (16, 72, 164))
    for bx in (68.0, 102.0, 136.0, 170.0, 204.0):
        tc.fill_rect(bx, 18.0, bx + 22.0, 36.0, C_WHITE)
    return tc


def _draw_drugstore_coral() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (240, 92, 54))
    tc.fill_rect(0.0, 0.0, 256.0, 10.0, C_WHITE)
    tc.fill_rect(0.0, 54.0, 256.0, 64.0, C_WHITE)
    # Clean diamond sparkle motif
    tc.fill_tri(34.0, 14.0, 20.0, 32.0, 48.0, 32.0, C_WHITE)
    tc.fill_tri(34.0, 50.0, 20.0, 32.0, 48.0, 32.0, C_WHITE)
    tc.fill_circle(34.0, 32.0, 5.0, (240, 92, 54))
    for bx in (68.0, 100.0, 132.0, 164.0, 196.0):
        tc.fill_rect(bx, 22.0, bx + 20.0, 42.0, C_WHITE)
    return tc


def _draw_cafe_green() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (14, 86, 48))
    tc.fill_rect(0.0, 6.0, 256.0, 9.0, (214, 182, 112))
    tc.fill_rect(0.0, 55.0, 256.0, 58.0, (214, 182, 112))
    # Centered cream circular coffee-cup medallion
    tc.fill_circle(42.0, 32.0, 18.0, C_WHITE)
    tc.fill_rect(33.0, 26.0, 51.0, 40.0, (14, 86, 48))
    tc.fill_rect(31.0, 41.0, 53.0, 44.0, (14, 86, 48))
    tc.stroke_circle(51.5, 33.0, 3.8, 2.2, (14, 86, 48))
    for bx in (78.0, 106.0, 134.0, 162.0, 190.0, 218.0):
        tc.fill_rect(bx, 24.0, bx + 16.0, 40.0, C_WHITE)
    return tc


def _draw_cafe_amber() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (54, 34, 24))
    tc.fill_rect(0.0, 0.0, 256.0, 14.0, (226, 114, 28))
    tc.fill_rect(0.0, 54.0, 256.0, 64.0, (226, 114, 28))
    # Minimalist warm cream bean/cup icon
    tc.fill_circle(36.0, 34.0, 13.0, (242, 186, 98))
    tc.line(31.0, 24.0, 41.0, 44.0, 2.6, (54, 34, 24))
    for bx in (64.0, 94.0, 124.0, 154.0, 184.0, 214.0):
        tc.fill_rect(bx, 26.0, bx + 18.0, 42.0, C_WHITE)
    return tc


def _draw_tea_shop() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (244, 200, 24))
    tc.fill_rect(0.0, 0.0, 256.0, 10.0, C_NAVY)
    tc.fill_rect(0.0, 54.0, 256.0, 64.0, C_NAVY)
    # Stylized boba cup & straw silhouette
    tc.line(38.0, 12.0, 35.0, 26.0, 3.2, C_NAVY)
    tc.fill_rect(25.0, 24.0, 47.0, 46.0, C_NAVY)
    tc.fill_rect(22.0, 21.0, 50.0, 25.0, C_NAVY)
    for px in (30.0, 36.0, 42.0):
        tc.fill_circle(px, 41.0, 2.2, (244, 200, 24))
    for bx in (68.0, 100.0, 132.0, 164.0, 196.0):
        tc.fill_rect(bx, 22.0, bx + 20.0, 42.0, C_NAVY)
    return tc


def _draw_fastfood() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (206, 28, 26))
    tc.fill_rect(0.0, 48.0, 256.0, 64.0, (248, 198, 20))
    # Stylized bun/burger geometric icon
    tc.fill_circle(36.0, 27.0, 12.0, (248, 198, 20))
    tc.fill_rect(22.0, 28.0, 50.0, 34.0, (206, 28, 26))
    tc.fill_rect(22.0, 30.0, 50.0, 35.0, C_WHITE)
    tc.fill_rect(22.0, 37.0, 50.0, 42.0, (248, 198, 20))
    for bx in (68.0, 100.0, 132.0, 164.0, 196.0):
        tc.fill_rect(bx, 18.0, bx + 20.0, 38.0, (248, 198, 20))
    return tc


def _draw_eatery_chain() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (196, 54, 34))
    tc.fill_rect(6.0, 8.0, 250.0, 56.0, (246, 236, 214))
    tc.fill_rect(6.0, 8.0, 250.0, 14.0, (196, 54, 34))
    # Stylized bowl motif
    tc.fill_circle(38.0, 33.0, 13.0, (196, 54, 34))
    tc.fill_rect(22.0, 18.0, 54.0, 32.0, (246, 236, 214))
    tc.fill_rect(24.0, 31.0, 52.0, 35.0, (196, 54, 34))
    for bx in (70.0, 104.0, 138.0, 172.0, 206.0):
        tc.fill_rect(bx, 23.0, bx + 20.0, 44.0, (46, 36, 32))
    return tc


def _draw_telecom_3c() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (24, 102, 206))
    # Signal arc motif clipped cleanly above the bottom orange bar
    tc.fill_circle(34.0, 38.0, 4.0, C_WHITE)
    tc.stroke_circle(34.0, 38.0, 10.5, 2.8, C_WHITE)
    tc.stroke_circle(34.0, 38.0, 17.5, 2.8, C_WHITE)
    tc.fill_rect(12.0, 40.0, 56.0, 64.0, (24, 102, 206))
    tc.fill_rect(0.0, 48.0, 256.0, 64.0, (244, 142, 18))
    for bx in (70.0, 102.0, 134.0, 166.0, 198.0):
        tc.fill_rect(bx, 18.0, bx + 20.0, 38.0, C_WHITE)
    return tc


def _draw_fuel_canopy_fascia() -> _TileCanvas:
    tc = _TileCanvas(256, 64, C_WHITE)
    tc.fill_rect(0.0, 0.0, 256.0, 22.0, (14, 72, 172))
    tc.fill_rect(0.0, 22.0, 256.0, 30.0, (206, 26, 28))
    tc.fill_rect(0.0, 50.0, 256.0, 64.0, (14, 72, 172))
    # Subtle white geometric droplet emblem on center-left
    tc.fill_circle(40.0, 38.0, 8.0, (14, 72, 172))
    tc.fill_tri(40.0, 24.0, 32.5, 36.0, 47.5, 36.0, (14, 72, 172))
    return tc


def _draw_parking_underground_fascia() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (20, 62, 138))
    tc.fill_rect(4.0, 4.0, 252.0, 46.0, (24, 78, 168))
    # Left blue P square emblem
    tc.fill_rect(14.0, 9.0, 50.0, 42.0, C_WHITE)
    tc.fill_rect(18.0, 12.0, 46.0, 39.0, (16, 66, 152))
    tc.fill_rect(25.0, 15.0, 30.0, 36.0, C_WHITE)
    tc.fill_rect(25.0, 15.0, 40.0, 20.0, C_WHITE)
    tc.fill_rect(25.0, 24.0, 40.0, 28.0, C_WHITE)
    tc.fill_rect(36.0, 15.0, 41.0, 28.0, C_WHITE)
    # Stylized label bars + green/red status dots
    for bx in (68.0, 96.0, 124.0, 152.0, 180.0):
        tc.fill_rect(bx, 18.0, bx + 18.0, 34.0, C_WHITE)
    tc.fill_circle(218.0, 26.0, 6.0, (44, 212, 108))
    tc.fill_circle(236.0, 26.0, 6.0, (238, 68, 68))
    # Yellow/black diagonal hazard height-clearance bar along bottom
    tc.fill_rect(0.0, 48.0, 256.0, 64.0, (242, 198, 22))
    for i in range(-1, 18):
        sx = i * 18.0
        tc.fill_tri(sx, 64.0, sx + 9.0, 64.0, sx + 17.0, 48.0, (26, 28, 32))
        tc.fill_tri(sx, 64.0, sx + 17.0, 48.0, sx + 8.0, 48.0, (26, 28, 32))
    return tc


def _draw_civic_church_fascia() -> _TileCanvas:
    tc = _TileCanvas(256, 64, (226, 214, 192))
    tc.fill_rect(6.0, 6.0, 250.0, 58.0, (142, 54, 42))
    tc.fill_rect(12.0, 11.0, 244.0, 53.0, (242, 232, 212))
    # Subtle stained-glass diamond medallions flanking centered golden cross
    for cx in (44.0, 212.0):
        tc.fill_circle(cx, 32.0, 14.0, (66, 98, 152))
        tc.fill_circle(cx, 32.0, 9.0, (218, 168, 56))
        tc.fill_circle(cx, 32.0, 4.5, (186, 56, 56))
    # Centered golden Latin cross
    tc.fill_rect(125.0, 14.0, 131.0, 50.0, (206, 158, 38))
    tc.fill_rect(114.0, 23.0, 142.0, 29.0, (206, 158, 38))
    # Clean architectural bands left/right of cross
    tc.fill_rect(72.0, 26.0, 102.0, 38.0, (108, 42, 34))
    tc.fill_rect(154.0, 26.0, 184.0, 38.0, (108, 42, 34))
    return tc


def _draw_taipei_doorplate_green() -> _TileCanvas:
    tc = _TileCanvas(128, 64, (0, 107, 70))
    tc.fill_rect(4.0, 4.0, 124.0, 60.0, C_WHITE)
    tc.fill_rect(8.0, 8.0, 120.0, 56.0, (0, 107, 70))
    # Top district/road white bar + bottom bold house-number bars
    tc.fill_rect(18.0, 14.0, 110.0, 22.0, C_WHITE)
    for bx in (26.0, 50.0, 74.0):
        tc.fill_rect(bx, 30.0, bx + 16.0, 50.0, C_WHITE)
    tc.fill_rect(96.0, 38.0, 104.0, 50.0, (214, 240, 226))
    return tc


def _draw_mall_sign_crown_gold() -> _TileCanvas:
    tc = _TileCanvas(512, 128, (14, 22, 38))
    # Champagne gold architectural border trim
    tc.fill_rect(4.0, 4.0, 508.0, 124.0, (218, 180, 96))
    tc.fill_rect(10.0, 10.0, 502.0, 118.0, (16, 26, 44))
    tc.fill_rect(20.0, 82.0, 492.0, 85.0, (218, 180, 96))
    # Left geometric diamond emblem
    tc.fill_tri(56.0, 24.0, 84.0, 52.0, 56.0, 80.0, (226, 190, 108))
    tc.fill_tri(56.0, 24.0, 28.0, 52.0, 56.0, 80.0, (186, 148, 72))
    tc.fill_tri(56.0, 36.0, 72.0, 52.0, 56.0, 68.0, (16, 26, 44))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "百貨商場 · 旗艦館", 282.0, 68.0, 44.0, (250, 228, 168), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "SHOPPING MALL & PLAZA", 256.0, 110.0, 19.0, (232, 236, 244), align="center")
    return tc


def _draw_mall_sign_crown_red() -> _TileCanvas:
    tc = _TileCanvas(512, 128, (152, 20, 28))
    tc.fill_rect(4.0, 4.0, 508.0, 124.0, (246, 230, 198))
    tc.fill_rect(9.0, 9.0, 503.0, 119.0, (164, 24, 34))
    tc.fill_rect(18.0, 84.0, 494.0, 87.0, (248, 214, 134))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "時尚百貨廣場", 256.0, 69.0, 50.0, (255, 250, 238), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "DEPARTMENT STORE · 美食 · 影城", 256.0, 111.0, 18.0, (252, 224, 152), align="center")
    return tc


def _draw_mall_sign_vertical_led() -> _TileCanvas:
    tc = _TileCanvas(128, 256, (18, 26, 46))
    tc.fill_rect(4.0, 4.0, 124.0, 252.0, (242, 186, 62))
    tc.fill_rect(9.0, 9.0, 119.0, 247.0, (20, 32, 56))
    chars = ("百", "貨", "廣", "場", "影", "城", "美", "食")
    tc.fill_rect(22.0, 126.5, 106.0, 129.5, (242, 186, 62))
    for idx, ch in enumerate(chars):
        cy = (32.0 + idx * 27.0) if idx < 4 else (154.0 + (idx - 4) * 27.0)
        col = (255, 244, 206) if idx < 4 else (255, 198, 72)
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, ch, 64.0, cy, 22.0, col, align="center")
    return tc


def _draw_mall_directory_totem() -> _TileCanvas:
    tc = _TileCanvas(192, 256, (20, 28, 42))
    tc.fill_rect(4.0, 4.0, 188.0, 252.0, (198, 168, 98))
    tc.fill_rect(8.0, 8.0, 184.0, 248.0, (24, 34, 52))
    # Header banner
    tc.fill_rect(8.0, 8.0, 184.0, 48.0, (168, 28, 36))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "商場導覽", 96.0, 30.0, 20.0, (255, 252, 242), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "FLOOR DIRECTORY", 96.0, 43.5, 10.5, (252, 224, 158), align="center")
    rows = (
        ("RF", "景觀餐廳"),
        ("8F", "電影院"),
        ("5F", "生活書店"),
        ("3F", "時尚服飾"),
        ("1F", "國際名品"),
        ("B1", "美食廣場"),
        ("B2", "地下停車"),
    )
    for i, (fl, label) in enumerate(rows):
        ry = 58.0 + i * 26.5
        if i > 0:
            tc.fill_rect(16.0, ry - 4.0, 176.0, ry - 3.0, (66, 82, 108))
        tc.fill_rect(16.0, ry + 1.0, 48.0, ry + 19.0, (214, 176, 94) if i % 2 == 0 else (56, 86, 134))
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, fl, 32.0, ry + 15.0, 12.0, (18, 24, 36) if i % 2 == 0 else (248, 250, 255), align="center")
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, label, 58.0, ry + 16.0, 14.5, (242, 246, 252), align="left")
    tc.fill_rect(14.0, 240.0, 178.0, 244.0, (218, 180, 96))
    return tc


def _draw_commercial_directory_board() -> _TileCanvas:
    tc = _TileCanvas(192, 256, (30, 38, 48))
    tc.fill_rect(4.0, 4.0, 188.0, 252.0, (176, 188, 202))
    tc.fill_rect(8.0, 8.0, 184.0, 248.0, (34, 44, 58))
    tc.fill_rect(8.0, 8.0, 184.0, 48.0, (24, 58, 98))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "大樓導覽", 96.0, 30.0, 20.0, (248, 252, 255), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "TENANT DIRECTORY", 96.0, 43.5, 10.5, (186, 214, 244), align="center")
    rows = (
        ("12F", "企業總部"),
        ("9F", "科技顧問"),
        ("6F", "法律事務"),
        ("3F", "金融中心"),
        ("1F", "迎賓大廳"),
        ("B1", "商業設施"),
        ("P", "訪客停車"),
    )
    for i, (fl, label) in enumerate(rows):
        ry = 58.0 + i * 26.5
        if i > 0:
            tc.fill_rect(16.0, ry - 4.0, 176.0, ry - 3.0, (78, 94, 114))
        tc.fill_rect(16.0, ry + 1.0, 50.0, ry + 19.0, (54, 102, 162))
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, fl, 33.0, ry + 15.0, 11.5, (248, 252, 255), align="center")
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, label, 60.0, ry + 16.0, 14.5, (238, 244, 252), align="left")
    tc.fill_rect(14.0, 240.0, 178.0, 244.0, (124, 168, 218))
    return tc


def _draw_pylon_sign_retail() -> _TileCanvas:
    """High-rise supercenter / hypermarket standalone pylon sign (384x256, real TTF CJK+EN)."""
    tc = _TileCanvas(384, 256, (16, 48, 126))
    # Crisp white outer rim + deep royal-blue field
    tc.fill_rect(4.0, 4.0, 380.0, 252.0, C_WHITE)
    tc.fill_rect(10.0, 10.0, 374.0, 246.0, (18, 56, 148))
    # Vibrant crimson top ribbon banner
    tc.fill_rect(10.0, 10.0, 374.0, 108.0, (184, 24, 34))
    tc.fill_rect(10.0, 108.0, 374.0, 118.0, (246, 200, 56))
    # Geometric white diamond star accent flanking headline
    for sx in (36.0, 348.0):
        tc.fill_tri(sx, 40.0, sx + 14.0, 58.0, sx, 76.0, (255, 224, 112))
        tc.fill_tri(sx, 40.0, sx - 14.0, 58.0, sx, 76.0, (255, 246, 196))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "大型賣場 · 購物中心", 192.0, 72.0, 34.0, (255, 252, 242), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "HYPERMARKET & PLAZA", 192.0, 162.0, 25.0, (255, 255, 255), align="center")
    # Subtle horizontal gold bar + bottom free-parking footer strip
    tc.fill_rect(36.0, 182.0, 348.0, 186.0, (246, 200, 56))
    tc.fill_rect(10.0, 194.0, 374.0, 246.0, (12, 34, 92))
    tc.fill_rect(34.0, 204.0, 68.0, 236.0, (24, 106, 214))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "P", 51.0, 229.0, 24.0, C_WHITE, align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "免費停車 · 24H", 214.0, 230.0, 24.0, (252, 226, 134), align="center")
    return tc


def _draw_pylon_sign_corporate() -> _TileCanvas:
    """High-rise corporate HQ / science-park standalone pylon sign (256x256, navy + gold)."""
    tc = _TileCanvas(256, 256, (16, 24, 42))
    tc.fill_rect(4.0, 4.0, 252.0, 252.0, (212, 178, 98))
    tc.fill_rect(10.0, 10.0, 246.0, 246.0, (18, 28, 50))
    # Centered champagne-gold geometric diamond emblem
    tc.fill_tri(128.0, 22.0, 158.0, 52.0, 128.0, 82.0, (226, 192, 108))
    tc.fill_tri(128.0, 22.0, 98.0, 52.0, 128.0, 82.0, (180, 144, 68))
    tc.fill_tri(128.0, 36.0, 144.0, 52.0, 128.0, 68.0, (18, 28, 50))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "企業總部", 128.0, 128.0, 38.0, (250, 232, 176), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "科技園區", 128.0, 170.0, 30.0, (236, 242, 252), align="center")
    tc.fill_rect(26.0, 184.0, 230.0, 188.0, (212, 178, 98))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "CORPORATE HQ", 128.0, 212.0, 18.0, (212, 182, 108), align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "PLAZA · PARKING", 128.0, 234.0, 13.0, (180, 200, 228), align="center")
    return tc


def _draw_pylon_sign_fuel() -> _TileCanvas:
    """Arterial Taipei fuel-station LED price pylon totem (192x256, real TTF CJK+EN)."""
    tc = _TileCanvas(192, 256, (18, 26, 38))
    tc.fill_rect(4.0, 4.0, 188.0, 252.0, C_WHITE)
    tc.fill_rect(8.0, 8.0, 184.0, 248.0, (18, 24, 34))
    # Header: royal-blue & crimson strip
    tc.fill_rect(8.0, 8.0, 184.0, 62.0, (16, 72, 166))
    tc.fill_rect(8.0, 62.0, 184.0, 72.0, (206, 28, 34))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "加油站", 96.0, 42.0, 30.0, C_WHITE, align="center")
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "FUEL", 96.0, 58.0, 12.0, (248, 226, 152), align="center")
    rows = (
        ("98", "31.8", (246, 86, 86), (255, 220, 72)),
        ("95", "29.8", (250, 198, 52), (255, 220, 72)),
        ("92", "28.3", (68, 214, 108), (132, 250, 148)),
        ("柴油", "27.1", (82, 164, 248), (144, 216, 255)),
    )
    for i, (grade, price, tag_col, led_col) in enumerate(rows):
        ry = 80.0 + i * 33.5
        tc.fill_rect(14.0, ry, 178.0, ry + 27.5, (10, 12, 16))
        tc.fill_rect(16.0, ry + 2.0, 76.0, ry + 25.5, tag_col)
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, grade, 46.0, ry + 20.0, 17.5 if len(grade) == 2 else 14.0, (18, 20, 26), align="center")
        rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, price, 168.0, ry + 21.0, 20.0, led_col, align="right")
    tc.fill_rect(8.0, 216.0, 184.0, 248.0, (16, 72, 166))
    rasterize_ttf_text_rgb(tc.buf, tc.w, tc.h, "24H 自助加油", 96.0, 239.0, 18.0, (255, 250, 232), align="center")
    return tc


def _validate_atlas_layout() -> None:
    """Architecture guard: fail immediately if any prop tile overflows or overlaps another tile."""
    rects: list[tuple[str, int, int, int, int]] = []
    for name, (col, row, cw, ch) in PROP_TILES.items():
        rects.append((name, col * CELL, row * CELL, (col + cw) * CELL, (row + ch) * CELL))
    for name, (x0, y0, tw, th) in PROP_RECT_TILES.items():
        rects.append((name, x0, y0, x0 + tw, y0 + th))
    for i, (n0, ax0, ay0, ax1, ay1) in enumerate(rects):
        if ax0 < 0 or ay0 < 0 or ax1 > ATLAS_W or ay1 > ATLAS_H or ax1 <= ax0 or ay1 <= ay0:
            raise ValueError(f"Prop atlas tile {n0!r} out of bounds: ({ax0},{ay0})-({ax1},{ay1}) vs {ATLAS_W}x{ATLAS_H}")
        for n1, bx0, by0, bx1, by1 in rects[i + 1 :]:
            if ax0 < bx1 and ax1 > bx0 and ay0 < by1 and ay1 > by0:
                raise ValueError(
                    f"Prop atlas tile overlap: {n0!r} ({ax0},{ay0})-({ax1},{ay1}) "
                    f"vs {n1!r} ({bx0},{by0})-({bx1},{by1})"
                )


def generate_prop_atlas(out_dir: pathlib.Path) -> pathlib.Path:
    """Render and write assets/props/prop_atlas.png (1024x1280 RGB PNG)."""
    _validate_atlas_layout()
    builders = {
        "sign_stop_tw": _draw_sign_stop,
        "sign_yield_tw": _draw_sign_yield,
        "sign_speed_50_tw": _draw_sign_speed_50,
        "sign_no_entry_tw": _draw_sign_no_entry,
        "sign_oneway_tw": _draw_sign_oneway,
        "sign_no_parking_tw": _draw_sign_no_parking,
        "sign_hook_turn_tw": _draw_sign_hook_turn,
        "sign_warn_ped_tw": _draw_sign_warn_ped,
        "sign_warn_signal_tw": _draw_sign_warn_signal,
        "sign_guide_crossing_tw": _draw_sign_guide_crossing,
        "sign_chevron_hazard_tw": _draw_sign_chevron_hazard,
        "sign_warn_ped_aux": _draw_sign_warn_ped_aux,
        "utility_box_door": _draw_utility_box_door,
        "signal_controller_door": _draw_signal_controller_door,
        "ac_unit_front": _draw_ac_unit_front,
        "speed_camera_front": _draw_speed_camera_front,
        "trash_bin_front": _draw_trash_bin_front,
        "postbox_red": lambda: _draw_postbox(C_POST_RED),
        "postbox_green": lambda: _draw_postbox(C_POST_GREEN),
        "bus_stop_panel": _draw_bus_stop_panel,
        "civic_hospital_cross": _draw_civic_hospital_cross,
        "civic_fire_shutter": _draw_civic_fire_shutter,
        "drain_grate_top": _draw_drain_grate_top,
        "tactile_tile_top": _draw_tactile_tile_top,
        "overhead_gantry_board": _draw_overhead_gantry_board,
        "storefront_convenience_fascia": _draw_storefront_convenience_fascia,
        "storefront_pharmacy_fascia": _draw_storefront_pharmacy_fascia,
        "storefront_horiz_fascia": _draw_storefront_horiz_fascia,
        "storefront_cvs_bluegreen": _draw_cvs_bluegreen,
        "storefront_cvs_redwhite": _draw_cvs_redwhite,
        "storefront_supermarket": _draw_supermarket,
        "storefront_drugstore_coral": _draw_drugstore_coral,
        "storefront_cafe_green": _draw_cafe_green,
        "storefront_cafe_amber": _draw_cafe_amber,
        "storefront_tea_shop": _draw_tea_shop,
        "storefront_fastfood": _draw_fastfood,
        "storefront_eatery_chain": _draw_eatery_chain,
        "storefront_telecom_3c": _draw_telecom_3c,
        "fuel_canopy_fascia": _draw_fuel_canopy_fascia,
        "parking_underground_fascia": _draw_parking_underground_fascia,
        "civic_church_fascia": _draw_civic_church_fascia,
        "taipei_doorplate_green": _draw_taipei_doorplate_green,
        "mall_sign_crown_gold": _draw_mall_sign_crown_gold,
        "mall_sign_crown_red": _draw_mall_sign_crown_red,
        "mall_sign_vertical_led": _draw_mall_sign_vertical_led,
        "mall_directory_totem": _draw_mall_directory_totem,
        "commercial_directory_board": _draw_commercial_directory_board,
        "pylon_sign_retail": _draw_pylon_sign_retail,
        "pylon_sign_corporate": _draw_pylon_sign_corporate,
        "pylon_sign_fuel": _draw_pylon_sign_fuel,
    }
    atlas = bytearray(ATLAS_W * ATLAS_H * 3)
    for name, (col, row, cw, ch) in PROP_TILES.items():
        tc = builders[name]()
        x0 = col * CELL
        y0 = row * CELL
        tw = cw * CELL
        th = ch * CELL
        assert tc.w == tw and tc.h == th, f"Tile {name} size mismatch: {tc.w}x{tc.h} vs {tw}x{th}"
        for ty in range(th):
            src_off = ty * tw * 3
            dst_off = ((y0 + ty) * ATLAS_W + x0) * 3
            atlas[dst_off : dst_off + tw * 3] = tc.buf[src_off : src_off + tw * 3]

    for name, (x0, y0, tw, th) in PROP_RECT_TILES.items():
        tc = builders[name]()
        assert tc.w == tw and tc.h == th, f"Rect tile {name} size mismatch: {tc.w}x{tc.h} vs {tw}x{th}"
        for ty in range(th):
            src_off = ty * tw * 3
            dst_off = ((y0 + ty) * ATLAS_W + x0) * 3
            atlas[dst_off : dst_off + tw * 3] = tc.buf[src_off : src_off + tw * 3]

    out_dir.mkdir(parents=True, exist_ok=True)
    out_path = out_dir / "prop_atlas.png"
    write_png_rgb(out_path, ATLAS_W, ATLAS_H, bytes(atlas))
    return out_path
