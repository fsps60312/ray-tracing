"""Procedural zero-trademark Taipei PBR facade/terrain textures and MTL writer."""

from __future__ import annotations

import math
import pathlib
import sys

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent.parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from png_util import write_png_rgb


def _clamp_b(v: float) -> int:
    return max(0, min(255, int(v * 255.0 + 0.5)))


def _hash2(x: int, y: int) -> float:
    n = (x * 374761393 + y * 668265263) & 0xFFFFFFFF
    n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
    return ((n ^ (n >> 16)) & 0xFFFF) / 65535.0


def _gen_window_grid(
    path: pathlib.Path,
    size: int,
    cols: int,
    rows: int,
    frame_rgb: tuple[float, float, float],
    glass_a: tuple[float, float, float],
    glass_b: tuple[float, float, float],
    mullion_u: float = 0.14,
    mullion_v: float = 0.22,
    lit_prob: float = 0.05,
    lit_rgb: tuple[float, float, float] = (0.72, 0.68, 0.60),
    emissive_path: pathlib.Path | None = None,
    em_lit_prob: float = 0.26,
    em_seed: int = 0,
    em_warm_rgb: tuple[float, float, float] = (0.98, 0.78, 0.42),
    em_cool_rgb: tuple[float, float, float] = (0.86, 0.90, 0.96),
    style: str = "residential",
) -> None:
    buf = bytearray(size * size * 3)
    em_buf = bytearray(size * size * 3) if emissive_path is not None else None
    for y in range(size):
        # Engine computes wv = 1.0 - fract(v), so fv_up=0 is floor slab bottom, fv_up=1 is top of story.
        v_up = (1.0 - (y + 0.5) / size) * rows
        ry = int(v_up)
        fv = v_up - ry
        for x in range(size):
            u = ((x + 0.5) / size) * cols
            cx = int(u)
            fu = u - cx
            in_win = (mullion_u <= fu <= (1.0 - mullion_u)) and (mullion_v <= fv <= (1.0 - mullion_v))
            idx = (y * size + x) * 3
            if not in_win:
                if style == "curtain":
                    # Brushed aluminum vertical mullions + darker structural spandrel panels
                    vert_mull = fu < mullion_u or fu > (1.0 - mullion_u)
                    spandrel_shade = 0.74 if (fv < mullion_v or fv > 1.0 - mullion_v) else 0.98
                    grain = (_hash2(x, y // 2) - 0.5) * 0.03
                    if vert_mull:
                        s = 0.88 + grain
                    else:
                        s = spandrel_shade + (0.04 if (0.0 < fv - mullion_v < 0.03) else 0.0) + grain
                    r, g, b = frame_rgb[0] * s, frame_rgb[1] * s, frame_rgb[2] * s
                else:
                    # Taiwanese ceramic facade tile grid (二丁掛) + concrete floor cornice + rain streaks
                    tx = int(x // 4)
                    ty = int(y // 2)
                    tile_h = (_hash2(tx, ty) - 0.5) * 0.048
                    grout = -0.045 if (x % 4 == 0 or y % 2 == 0) else 0.0
                    cornice = 0.0
                    if fv < 0.045:
                        cornice = -0.09
                    elif fv < 0.085:
                        cornice = 0.07
                    # Subtropical rainwater weathering streaks trailing beneath window sill
                    streak = 0.0
                    if (mullion_u - 0.02 <= fu <= 1.0 - mullion_u + 0.02) and (fv < mullion_v):
                        dist_s = (mullion_v - fv) / max(mullion_v, 1e-4)
                        edge_f = 1.0 - min(1.0, abs(fu - 0.5) / 0.42) * 0.35
                        n_st = _hash2(x, ry * 13 + 3)
                        streak = -(0.06 + 0.08 * n_st) * (1.0 - dist_s * 0.65) * edge_f
                    # Pale concrete window sill highlight right beneath opening
                    sill = 0.12 if (mullion_u - 0.03 <= fu <= 1.0 - mullion_u + 0.03 and mullion_v - 0.055 <= fv < mullion_v) else 0.0
                    # Dark upper lintel shadow right above opening
                    lintel = -0.10 if (mullion_u <= fu <= 1.0 - mullion_u and 1.0 - mullion_v < fv <= 1.0 - mullion_v + 0.045) else 0.0
                    s = 1.0 + tile_h + grout + cornice + streak + sill + lintel
                    r, g, b = frame_rgb[0] * s, frame_rgb[1] * s, frame_rgb[2] * s
                if em_buf is not None:
                    em_buf[idx + 0] = 0
                    em_buf[idx + 1] = 0
                    em_buf[idx + 2] = 0
            else:
                # Normalized window interior coordinates [0, 1]
                wu = (fu - mullion_u) / max(1e-4, 1.0 - 2.0 * mullion_u)
                wv = (fv - mullion_v) / max(1e-4, 1.0 - 2.0 * mullion_v)
                # Sliding-sash center mullion (2 panes residential/curtain, 3 panes commercial)
                inner_mull = False
                if style == "commercial":
                    inner_mull = (0.315 <= wu <= 0.345) or (0.655 <= wu <= 0.685)
                else:
                    inner_mull = 0.475 <= wu <= 0.525
                h = _hash2(cx, ry)
                # Realistic sky-reflecting architectural window glass (brighter cool sky upper reflection)
                t = 0.20 + 0.80 * wv
                r = (glass_a[0] * (1.0 - t) + glass_b[0] * t)
                g = (glass_a[1] * (1.0 - t) + glass_b[1] * t)
                b = (glass_a[2] * (1.0 - t) + glass_b[2] * t)
                sky_sheen = (0.10 + 0.16 * wv) * (0.65 + 0.35 * (1.0 - abs(wu - 0.35)))
                diag = 0.08 * math.exp(-((wu * 0.85 - wv * 0.72 + 0.12) / 0.16) ** 2)
                r = r * 0.88 + 0.56 * sky_sheen + diag * 0.68
                g = g * 0.88 + 0.66 * sky_sheen + diag * 0.76
                b = b * 0.90 + 0.80 * sky_sheen + diag * 0.86
                # Subtle Venetian blind / curtain gradient at top of pane
                if wv > 0.62 and h > 0.42:
                    bl_mix = (wv - 0.62) * 0.46
                    r = r * (1.0 - bl_mix) + 0.66 * bl_mix
                    g = g * (1.0 - bl_mix) + 0.65 * bl_mix
                    b = b * (1.0 - bl_mix) + 0.62 * bl_mix
                if inner_mull:
                    r, g, b = frame_rgb[0] * 0.44, frame_rgb[1] * 0.46, frame_rgb[2] * 0.48
                elif h < lit_prob:
                    mix = 0.18 + 0.12 * (h / max(lit_prob, 1e-4))
                    r = r * (1.0 - mix) + lit_rgb[0] * mix
                    g = g * (1.0 - mix) + lit_rgb[1] * mix
                    b = b * (1.0 - mix) + lit_rgb[2] * mix
                else:
                    s = 0.90 + 0.18 * h
                    r, g, b = r * s, g * s, b * s
                # Dark upper recess shadow inside window reveal
                if wv > 0.86:
                    r, g, b = r * 0.66, g * 0.67, b * 0.69
                if em_buf is not None:
                    he = _hash2(cx + em_seed * 17, ry + em_seed * 31)
                    if he < em_lit_prob and not inner_mull:
                        hv = _hash2(cx * 3 + 7, ry * 5 + em_seed)
                        br = 0.44 + 0.56 * hv
                        blind = 0.52 + 0.48 * wv
                        tint = em_cool_rgb if hv > 0.78 else em_warm_rgb
                        em_buf[idx + 0] = _clamp_b(tint[0] * br * blind)
                        em_buf[idx + 1] = _clamp_b(tint[1] * br * blind)
                        em_buf[idx + 2] = _clamp_b(tint[2] * br * blind)
                    else:
                        em_buf[idx + 0] = 0
                        em_buf[idx + 1] = 0
                        em_buf[idx + 2] = 0
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))
    if emissive_path is not None and em_buf is not None:
        write_png_rgb(emissive_path, size, size, bytes(em_buf))


def _gen_noise_tex(
    path: pathlib.Path,
    size: int,
    base_rgb: tuple[float, float, float],
    alt_rgb: tuple[float, float, float],
    freq1: float,
    freq2: float,
) -> None:
    buf = bytearray(size * size * 3)
    for y in range(size):
        v = y / size
        for x in range(size):
            u = x / size
            w1 = 0.5 + 0.5 * math.sin(2.0 * math.pi * (u * freq1 + v * freq2 * 0.5) + 0.8 * math.cos(2.0 * math.pi * v * freq1))
            w2 = 0.5 + 0.5 * math.sin(2.0 * math.pi * (u * freq2 * 2.0 - v * freq1 * 1.5))
            t = 0.6 * w1 + 0.4 * w2
            r = base_rgb[0] * (1.0 - t) + alt_rgb[0] * t
            g = base_rgb[1] * (1.0 - t) + alt_rgb[1] * t
            b = base_rgb[2] * (1.0 - t) + alt_rgb[2] * t
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_roof_tex(
    path: pathlib.Path,
    size: int,
    base_rgb: tuple[float, float, float],
    parapet_rgb: tuple[float, float, float],
    unit_rgb: tuple[float, float, float],
) -> None:
    buf = bytearray(size * size * 3)
    for y in range(size):
        v = y / size
        for x in range(size):
            u = x / size
            edge = min(u, 1.0 - u, v, 1.0 - v)
            h = _hash2(x // 4, y // 4)
            if edge < 0.06:
                r, g, b = parapet_rgb
            elif (0.18 < u < 0.34 and 0.22 < v < 0.38) or (0.62 < u < 0.78 and 0.56 < v < 0.70):
                r, g, b = unit_rgb
            else:
                s = 0.90 + 0.18 * h
                seam = 0.93 if (x % 16 == 0 or y % 16 == 0) else 1.0
                r, g, b = base_rgb[0] * s * seam, base_rgb[1] * s * seam, base_rgb[2] * s * seam
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _asphalt_pixel(x: int, y: int, u: float, v: float, base_tone: float = 0.36) -> tuple[float, float, float]:
    wear = 0.045 * math.exp(-((v - 0.28) / 0.11) ** 2) + 0.045 * math.exp(-((v - 0.72) / 0.11) ** 2)
    seam = -0.05 if (y % 128 < 2) else 0.0
    h1 = _hash2(x, y)
    h2 = _hash2(x // 2, y // 2)
    h3 = _hash2(x // 8, y // 8)
    patch = 0.032 * math.sin(2.0 * math.pi * (u * 2.0 + v * 1.0)) * math.cos(2.0 * math.pi * u * 3.0)
    grain = (h1 - 0.5) * 0.095 + (h2 - 0.5) * 0.060 + (h3 - 0.5) * 0.042
    base = base_tone + grain + wear + seam + patch
    return (base * 0.98, base * 0.99, base * 1.03)


def _asphalt_road_pixel(x: int, y: int, u: float, v_norm: float, base_tone: float = 0.36, wear_centers: tuple[float, ...] = (0.25, 0.75)) -> tuple[float, float, float]:
    """Grainy asphalt with longitudinal tire-wear tracks aligned along V (road axis)."""
    wear = 0.0
    for wc in wear_centers:
        wear += 0.042 * math.exp(-((u - wc) / 0.09) ** 2)
    h1 = _hash2(x, y)
    h2 = _hash2(x // 2, y // 2)
    h3 = _hash2(x // 8, y // 8)
    patch = 0.026 * math.sin(2.0 * math.pi * (u * 1.0 + v_norm * 2.0)) * math.cos(2.0 * math.pi * v_norm * 3.0)
    grain = (h1 - 0.5) * 0.090 + (h2 - 0.5) * 0.056 + (h3 - 0.5) * 0.038
    base = base_tone + grain + wear + patch
    return (base * 0.98, base * 0.99, base * 1.03)


def _gen_asphalt_tex(path: pathlib.Path, size: int = 256) -> None:
    buf = bytearray(size * size * 3)
    for y in range(size):
        v = y / size
        for x in range(size):
            u = x / size
            r, g, b = _asphalt_pixel(x, y, u, v, 0.36)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _blend_paint(r: float, g: float, b: float, pr: float, pg: float, pb: float, alpha: float) -> tuple[float, float, float]:
    ia = 1.0 - alpha
    return (r * ia + pr * alpha, g * ia + pg * alpha, b * ia + pb * alpha)


def _gen_road_arterial_2way_tex(path: pathlib.Path, size: int = 256) -> None:
    """Two-way arterial asphalt (U across width, V along road): red curbs, white edges, dashed lanes, double yellow."""
    buf = bytearray(size * size * 3)
    for y in range(size):
        v_norm = 1.0 - (y + 0.5) / size
        dash_on = 0.15 <= v_norm <= 0.55
        for x in range(size):
            u = (x + 0.5) / size
            r, g, b = _asphalt_road_pixel(x, y, u, v_norm, 0.36, (0.17, 0.37, 0.63, 0.83))
            grit = (_hash2(x, y) - 0.5) * 0.04
            if u < 0.024 or u > 0.976:
                r, g, b = _blend_paint(r, g, b, 0.78 + grit, 0.14 + grit * 0.4, 0.12 + grit * 0.4, 0.92)
            elif (0.032 <= u <= 0.046) or (0.954 <= u <= 0.968):
                r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.90 + grit, 0.88 + grit, 0.90)
            elif dash_on and ((0.262 <= u <= 0.278) or (0.722 <= u <= 0.738)):
                r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.90 + grit, 0.88 + grit, 0.88)
            elif (0.478 <= u <= 0.493) or (0.507 <= u <= 0.522):
                r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.70 + grit * 0.7, 0.13 + grit * 0.3, 0.92)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_road_oneway_tex(path: pathlib.Path, size: int = 256) -> None:
    """One-way carriageway asphalt: solid white shoulders + dashed white lane dividers."""
    buf = bytearray(size * size * 3)
    for y in range(size):
        v_norm = 1.0 - (y + 0.5) / size
        dash_on = 0.15 <= v_norm <= 0.55
        for x in range(size):
            u = (x + 0.5) / size
            r, g, b = _asphalt_road_pixel(x, y, u, v_norm, 0.36, (0.19, 0.50, 0.81))
            grit = (_hash2(x, y) - 0.5) * 0.04
            if (0.028 <= u <= 0.044) or (0.956 <= u <= 0.972):
                r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.90 + grit, 0.88 + grit, 0.90)
            elif dash_on and ((0.332 <= u <= 0.348) or (0.652 <= u <= 0.668)):
                r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.90 + grit, 0.88 + grit, 0.88)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_road_local_tex(path: pathlib.Path, size: int = 256) -> None:
    """Local Taipei street/alley asphalt: subtle darker gutter edges + thin red/white edge lines."""
    buf = bytearray(size * size * 3)
    for y in range(size):
        v_norm = 1.0 - (y + 0.5) / size
        for x in range(size):
            u = (x + 0.5) / size
            r, g, b = _asphalt_road_pixel(x, y, u, v_norm, 0.38, (0.30, 0.70))
            grit = (_hash2(x, y) - 0.5) * 0.04
            if u < 0.040 or u > 0.960:
                r, g, b = r * 0.82, g * 0.82, b * 0.82
            if u < 0.022 or u > 0.978:
                r, g, b = _blend_paint(r, g, b, 0.72 + grit, 0.17 + grit * 0.4, 0.15 + grit * 0.4, 0.68)
            elif (0.022 <= u <= 0.032) or (0.968 <= u <= 0.978):
                r, g, b = _blend_paint(r, g, b, 0.86 + grit, 0.86 + grit, 0.84 + grit, 0.45)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_road_expressway_tex(path: pathlib.Path, size: int = 256) -> None:
    """Elevated expressway / freeway asphalt: darker surface + crisp shoulders + dashed lane lines."""
    buf = bytearray(size * size * 3)
    for y in range(size):
        v_norm = 1.0 - (y + 0.5) / size
        dash_on = 0.12 <= v_norm <= 0.48
        for x in range(size):
            u = (x + 0.5) / size
            r, g, b = _asphalt_road_pixel(x, y, u, v_norm, 0.31, (0.19, 0.50, 0.81))
            grit = (_hash2(x, y) - 0.5) * 0.035
            if (0.030 <= u <= 0.050) or (0.950 <= u <= 0.970):
                r, g, b = _blend_paint(r, g, b, 0.92 + grit, 0.92 + grit, 0.90 + grit, 0.92)
            elif dash_on and ((0.332 <= u <= 0.348) or (0.652 <= u <= 0.668)):
                r, g, b = _blend_paint(r, g, b, 0.92 + grit, 0.92 + grit, 0.90 + grit, 0.90)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_road_crosswalk_tex(path: pathlib.Path, size: int = 256, oneway: bool = False) -> None:
    """Approach road strip (v_norm=0 at intersection mouth, v_norm=1 far end) with baked crosswalk, stop bar & red curbs."""
    buf = bytearray(size * size * 3)
    n_stripes = 8
    for y in range(size):
        # Engine computes wv = 1.0 - fract(v), so v_norm=0 is the bottom PNG row (y=size-1).
        v_norm = 1.0 - (y + 0.5) / size
        in_green = 0.08 <= v_norm <= 0.68
        in_zebra_v = 0.12 <= v_norm <= 0.64
        in_stop = 0.82 <= v_norm <= 0.90
        for x in range(size):
            u = (x + 0.5) / size
            r, g, b = _asphalt_road_pixel(x, y, u, v_norm, 0.36, (0.24, 0.76))
            grit = (_hash2(x, y) - 0.5) * 0.04
            if u < 0.026 or u > 0.974:
                r, g, b = _blend_paint(r, g, b, 0.80 + grit, 0.14 + grit * 0.4, 0.12 + grit * 0.4, 0.94)
            else:
                if in_green and 0.034 <= u <= 0.966:
                    r, g, b = _blend_paint(r, g, b, 0.14 + grit * 0.5, 0.46 + grit * 0.7, 0.25 + grit * 0.5, 0.90)
                if in_zebra_v and 0.055 <= u <= 0.945:
                    su = ((u - 0.055) / 0.890) * n_stripes
                    fsu = su - math.floor(su)
                    if 0.22 <= fsu <= 0.78:
                        r, g, b = _blend_paint(r, g, b, 0.92 + grit, 0.92 + grit, 0.90 + grit, 0.94)
                if in_stop:
                    stop_u_ok = (0.04 <= u <= 0.96) if oneway else (0.04 <= u <= 0.48)
                    if stop_u_ok:
                        r, g, b = _blend_paint(r, g, b, 0.92 + grit, 0.92 + grit, 0.90 + grit, 0.94)
                if not oneway and v_norm >= 0.70 and ((0.478 <= u <= 0.493) or (0.507 <= u <= 0.522)):
                    r, g, b = _blend_paint(r, g, b, 0.90 + grit, 0.70 + grit * 0.7, 0.13 + grit * 0.3, 0.92)
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_sidewalk_pavers_tex(path: pathlib.Path, size: int = 256) -> None:
    buf = bytearray(size * size * 3)
    cols, rows = 8, 8
    cw = size // cols
    rh = size // rows
    for y in range(size):
        ry = y // rh
        ly = y % rh
        for x in range(size):
            # Running-bond interlocking Taipei sidewalk block pattern
            shift = (cw // 2) if (ry % 2 == 1) else 0
            sx = (x + shift) % size
            cx = sx // cw
            lx = sx % cw
            is_grout = lx < 2 or ly < 2
            bevel = -0.045 if (lx == 2 or ly == 2 or lx == cw - 1 or ly == rh - 1) else 0.0
            h_tile = _hash2(cx + ry * 17, ry * 31)
            h_grit = (_hash2(x, y) - 0.5) * 0.045
            if is_grout:
                r, g, b = 0.30, 0.30, 0.29
            else:
                tone = 0.50 + (h_tile - 0.5) * 0.11 + bevel + h_grit
                warm = (h_tile - 0.5) * 0.025
                r, g, b = tone + warm, tone + warm * 0.4, tone - warm * 0.7
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_curb_granite_tex(path: pathlib.Path, size: int = 128) -> None:
    buf = bytearray(size * size * 3)
    for y in range(size):
        for x in range(size):
            is_joint = (x % 32 < 2) or (y < 2) or (y > size - 3)
            h = _hash2(x, y)
            blk = _hash2(x // 32, 7)
            if is_joint:
                v = 0.22
            else:
                v = 0.42 + (blk - 0.5) * 0.08 + (h - 0.5) * 0.09
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(v * 0.99)
            buf[idx + 1] = _clamp_b(v * 0.99)
            buf[idx + 2] = _clamp_b(v * 0.96)
    write_png_rgb(path, size, size, bytes(buf))


def _gen_sound_barrier_tex(path: pathlib.Path, size: int = 256) -> None:
    """Highway acoustic sound barrier: galvanized H-beam posts, louvered aluminum base, clear polycarbonate upper screen."""
    buf = bytearray(size * size * 3)
    for y in range(size):
        # Engine computes wv = 1.0 - fract(v), so v_norm=0 is bottom (y=size-1), v_norm=1 is top (y=0).
        v_norm = 1.0 - (y + 0.5) / size
        for x in range(size):
            u = (x + 0.5) / size
            grit = (_hash2(x, y) - 0.5) * 0.025
            in_post = (u <= 0.045) or (0.478 <= u <= 0.522) or (u >= 0.955)
            if in_post:
                # Galvanized steel H-beam post with center web highlight
                flange = (0.015 <= u <= 0.030) or (0.493 <= u <= 0.507) or (0.970 <= u <= 0.985)
                base = 0.34 if flange else 0.26
                r, g, b = base + grit, base + 0.03 + grit, base + 0.06 + grit
            elif v_norm >= 0.94:
                # Top galvanized steel cap channel
                r, g, b = 0.29 + grit, 0.32 + grit, 0.35 + grit
            elif v_norm >= 0.56:
                # Upper polycarbonate clear-view acoustic screen (subtle sky tint + bird-deterrent line)
                if 0.74 <= v_norm <= 0.76:
                    r, g, b = 0.88 + grit, 0.90 + grit, 0.92 + grit
                else:
                    grad = (v_norm - 0.56) / 0.38
                    r = 0.48 + 0.08 * grad + grit * 0.6
                    g = 0.58 + 0.09 * grad + grit * 0.6
                    b = 0.64 + 0.10 * grad + grit * 0.6
            elif v_norm >= 0.545:
                # Dark horizontal transom bar separating louvered base & upper screen
                r, g, b = 0.24 + grit, 0.27 + grit, 0.30 + grit
            else:
                # Lower acoustic louvered aluminum panel (7 crisp horizontal louvers)
                lv = (v_norm / 0.545) * 7.0
                flv = lv - math.floor(lv)
                shade = -0.10 if flv < 0.16 else (0.03 if flv > 0.82 else (flv - 0.5) * 0.06)
                perf = (_hash2(x // 2, y) - 0.5) * 0.025
                r = 0.68 + shade + perf + grit * 0.5
                g = 0.72 + shade + perf + grit * 0.5
                b = 0.74 + shade + perf + grit * 0.5
            idx = (y * size + x) * 3
            buf[idx + 0] = _clamp_b(r)
            buf[idx + 1] = _clamp_b(g)
            buf[idx + 2] = _clamp_b(b)
    write_png_rgb(path, size, size, bytes(buf))


def generate_taipei_materials(out_dir: pathlib.Path, tex_size: int = 256) -> None:
    tex_dir = out_dir / "textures"
    tex_dir.mkdir(parents=True, exist_ok=True)

    # 7 distinct zero-trademark Taipei facade palettes + pixel-aligned map_Ke emissive window masks
    _gen_window_grid(
        tex_dir / "glass_blue.png", tex_size, cols=8, rows=12,
        frame_rgb=(0.50, 0.58, 0.66),
        glass_a=(0.58, 0.72, 0.84),
        glass_b=(0.34, 0.50, 0.68),
        mullion_u=0.09, mullion_v=0.16, lit_prob=0.015,
        lit_rgb=(0.74, 0.72, 0.64),
        emissive_path=tex_dir / "glass_blue_emissive.png",
        em_lit_prob=0.26, em_seed=1, style="curtain",
    )
    _gen_window_grid(
        tex_dir / "glass_bronze.png", tex_size, cols=8, rows=12,
        frame_rgb=(0.52, 0.46, 0.40),
        glass_a=(0.60, 0.56, 0.48),
        glass_b=(0.38, 0.34, 0.28),
        mullion_u=0.10, mullion_v=0.16, lit_prob=0.015,
        lit_rgb=(0.74, 0.68, 0.58),
        emissive_path=tex_dir / "glass_bronze_emissive.png",
        em_lit_prob=0.26, em_seed=2, style="curtain",
    )
    _gen_window_grid(
        tex_dir / "modern_white.png", tex_size, cols=6, rows=10,
        frame_rgb=(0.86, 0.85, 0.82),
        glass_a=(0.46, 0.56, 0.66),
        glass_b=(0.32, 0.42, 0.52),
        mullion_u=0.20, mullion_v=0.28, lit_prob=0.015,
        lit_rgb=(0.70, 0.68, 0.62),
        emissive_path=tex_dir / "modern_white_emissive.png",
        em_lit_prob=0.24, em_seed=3, style="commercial",
    )
    _gen_window_grid(
        tex_dir / "commercial_facade.png", tex_size, cols=6, rows=10,
        frame_rgb=(0.75, 0.73, 0.70),
        glass_a=(0.44, 0.56, 0.66),
        glass_b=(0.30, 0.42, 0.52),
        mullion_u=0.17, mullion_v=0.26, lit_prob=0.015,
        lit_rgb=(0.70, 0.67, 0.60),
        emissive_path=tex_dir / "commercial_facade_emissive.png",
        em_lit_prob=0.20, em_seed=4, style="commercial",
    )
    _gen_window_grid(
        tex_dir / "residential_cream.png", tex_size, cols=5, rows=8,
        frame_rgb=(0.84, 0.79, 0.70),
        glass_a=(0.44, 0.50, 0.56),
        glass_b=(0.32, 0.38, 0.44),
        mullion_u=0.22, mullion_v=0.33, lit_prob=0.015,
        lit_rgb=(0.68, 0.64, 0.56),
        emissive_path=tex_dir / "residential_cream_emissive.png",
        em_lit_prob=0.20, em_seed=5, style="residential",
    )
    _gen_window_grid(
        tex_dir / "residential_warm.png", tex_size, cols=5, rows=8,
        frame_rgb=(0.74, 0.58, 0.48),
        glass_a=(0.42, 0.46, 0.52),
        glass_b=(0.30, 0.34, 0.40),
        mullion_u=0.23, mullion_v=0.34, lit_prob=0.015,
        lit_rgb=(0.66, 0.62, 0.54),
        emissive_path=tex_dir / "residential_warm_emissive.png",
        em_lit_prob=0.18, em_seed=6, style="residential",
    )
    _gen_window_grid(
        tex_dir / "residential_slate.png", tex_size, cols=5, rows=8,
        frame_rgb=(0.64, 0.66, 0.68),
        glass_a=(0.42, 0.48, 0.56),
        glass_b=(0.30, 0.36, 0.44),
        mullion_u=0.22, mullion_v=0.33, lit_prob=0.015,
        lit_rgb=(0.68, 0.65, 0.58),
        emissive_path=tex_dir / "residential_slate_emissive.png",
        em_lit_prob=0.22, em_seed=7, style="residential",
    )
    _gen_window_grid(
        tex_dir / "landmark_teal.png", tex_size, cols=8, rows=10,
        frame_rgb=(0.42, 0.60, 0.62),
        glass_a=(0.56, 0.78, 0.76),
        glass_b=(0.34, 0.62, 0.64),
        mullion_u=0.09, mullion_v=0.16, lit_prob=0.015,
        lit_rgb=(0.74, 0.78, 0.72),
        emissive_path=tex_dir / "landmark_teal_emissive.png",
        em_lit_prob=0.34, em_seed=8, style="curtain",
    )
    _gen_window_grid(
        tex_dir / "shinkong_rose.png", tex_size, cols=6, rows=10,
        frame_rgb=(0.68, 0.48, 0.44),
        glass_a=(0.38, 0.44, 0.52),
        glass_b=(0.24, 0.30, 0.38),
        mullion_u=0.18, mullion_v=0.28, lit_prob=0.015,
        lit_rgb=(0.74, 0.68, 0.58),
        emissive_path=tex_dir / "shinkong_rose_emissive.png",
        em_lit_prob=0.28, em_seed=9, style="commercial",
    )
    _gen_noise_tex(tex_dir / "park_foliage.png", tex_size, (0.20, 0.38, 0.20), (0.26, 0.44, 0.23), 3.0, 4.0)
    _gen_noise_tex(tex_dir / "river_water.png", tex_size, (0.07, 0.14, 0.16), (0.12, 0.20, 0.22), 2.0, 4.0)
    _gen_roof_tex(tex_dir / "roof_concrete.png", 64, (0.62, 0.61, 0.58), (0.72, 0.71, 0.68), (0.50, 0.50, 0.48))
    _gen_roof_tex(tex_dir / "roof_green.png", 64, (0.28, 0.48, 0.36), (0.64, 0.64, 0.60), (0.54, 0.56, 0.54))
    _gen_asphalt_tex(tex_dir / "asphalt_road.png", 256)
    _gen_road_arterial_2way_tex(tex_dir / "road_arterial_2way.png", 256)
    _gen_road_oneway_tex(tex_dir / "road_oneway.png", 256)
    _gen_road_local_tex(tex_dir / "road_local.png", 256)
    _gen_road_expressway_tex(tex_dir / "road_expressway.png", 256)
    _gen_road_crosswalk_tex(tex_dir / "road_crosswalk.png", 256, oneway=False)
    _gen_road_crosswalk_tex(tex_dir / "road_crosswalk_oneway.png", 256, oneway=True)
    _gen_sidewalk_pavers_tex(tex_dir / "sidewalk_pavers.png", 256)
    _gen_curb_granite_tex(tex_dir / "curb_granite.png", 128)
    _gen_sound_barrier_tex(tex_dir / "sound_barrier.png", 256)

    mtl = """# Procedural zero-trademark materials for Taipei City 3D model
newmtl taipei_ground
Kd 1.0 1.0 1.0
map_Kd taipei_ground.rtg
illum 2

newmtl taipei_glass_blue
Kd 1.0 1.0 1.0
Ks 0.90 0.95 1.0
Ke 0.92 0.72 0.40
Pm 0.0
Pr 0.10
Ni 1.52
map_Kd textures/glass_blue.png
map_Ke textures/glass_blue_emissive.png
illum 2

newmtl taipei_glass_bronze
Kd 1.0 1.0 1.0
Ks 0.92 0.86 0.78
Ke 0.96 0.74 0.40
Pm 0.0
Pr 0.10
Ni 1.52
map_Kd textures/glass_bronze.png
map_Ke textures/glass_bronze_emissive.png
illum 2

newmtl taipei_modern_white
Kd 1.0 1.0 1.0
Ks 0.45 0.50 0.55
Ke 0.80 0.64 0.36
Pm 0.0
Pr 0.18
Ni 1.50
map_Kd textures/modern_white.png
map_Ke textures/modern_white_emissive.png
illum 2

newmtl taipei_commercial
Kd 1.0 1.0 1.0
Ks 0.45 0.50 0.55
Ke 0.62 0.48 0.26
Pm 0.0
Pr 0.18
Ni 1.50
map_Kd textures/commercial_facade.png
map_Ke textures/commercial_facade_emissive.png
illum 2

newmtl taipei_residential_cream
Kd 1.0 1.0 1.0
Ke 0.68 0.52 0.28
map_Kd textures/residential_cream.png
map_Ke textures/residential_cream_emissive.png
illum 2

newmtl taipei_residential_warm
Kd 1.0 1.0 1.0
Ke 0.65 0.50 0.26
map_Kd textures/residential_warm.png
map_Ke textures/residential_warm_emissive.png
illum 2

newmtl taipei_residential_slate
Kd 1.0 1.0 1.0
Ke 0.72 0.56 0.30
map_Kd textures/residential_slate.png
map_Ke textures/residential_slate_emissive.png
illum 2

newmtl taipei_roof_concrete
Kd 1.0 1.0 1.0
map_Kd textures/roof_concrete.png
illum 2

newmtl taipei_roof_green
Kd 1.0 1.0 1.0
map_Kd textures/roof_green.png
illum 2

newmtl taipei_bridge_deck
Kd 0.46 0.47 0.49
illum 2

newmtl taipei_bridge_arch
Kd 0.74 0.08 0.07
illum 2

newmtl taipei_landmark_teal
Kd 1.0 1.0 1.0
Ks 0.85 0.98 0.95
Ke 1.55 1.18 0.58
Pm 0.0
Pr 0.08
Ni 1.52
map_Kd textures/landmark_teal.png
map_Ke textures/landmark_teal_emissive.png
illum 2

newmtl taipei_landmark_stone
Kd 0.86 0.84 0.80
illum 2

newmtl taipei_landmark_crimson
Kd 0.68 0.18 0.15
illum 2

newmtl taipei_landmark_gold
Kd 0.92 0.74 0.30
Ks 1.0 0.9 0.7
Pm 1.0
Pr 0.14
illum 3

newmtl taipei_landmark_roof_blue
Kd 0.10 0.26 0.60
Ks 0.55 0.68 0.90
Pm 0.0
Pr 0.22
Ni 1.50
illum 2

newmtl taipei_dome_shell
Kd 0.88 0.90 0.92
Ks 0.85 0.88 0.92
Pm 1.0
Pr 0.26
illum 3

newmtl taipei_river
Kd 1.0 1.0 1.0
Ks 0.92 0.96 1.0
Pm 0.0
Pr 0.05
Ni 1.33
map_Kd textures/river_water.png
illum 2

newmtl taipei_park
Kd 1.0 1.0 1.0
map_Kd textures/park_foliage.png
illum 2

newmtl taipei_spire
Kd 0.84 0.88 0.92
Ks 0.95 0.96 0.98
Pm 1.0
Pr 0.12
illum 3

newmtl taipei_landmark_beacon
Kd 1.0 0.08 0.06
Ke 9.5 0.35 0.20
illum 2

newmtl taipei_landmark_glow
Kd 1.0 0.84 0.48
Ke 2.8 1.9 0.85
illum 2

newmtl taipei_window_lit
Kd 1.0 0.86 0.54
Ke 1.45 1.05 0.50
illum 2

newmtl taipei_asphalt
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.68
Ni 1.38
map_Kd textures/asphalt_road.png
illum 2

newmtl taipei_road_arterial_2way
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.68
Ni 1.38
map_Kd textures/road_arterial_2way.png
illum 2

newmtl taipei_road_oneway
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.68
Ni 1.38
map_Kd textures/road_oneway.png
illum 2

newmtl taipei_road_local
Kd 1.0 1.0 1.0
Ks 0.24 0.25 0.26
Pm 0.0
Pr 0.72
Ni 1.36
map_Kd textures/road_local.png
illum 2

newmtl taipei_road_expressway
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.66
Ni 1.38
map_Kd textures/road_expressway.png
illum 2

newmtl taipei_road_crosswalk
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.68
Ni 1.38
map_Kd textures/road_crosswalk.png
illum 2

newmtl taipei_road_crosswalk_oneway
Kd 1.0 1.0 1.0
Ks 0.28 0.29 0.30
Pm 0.0
Pr 0.68
Ni 1.38
map_Kd textures/road_crosswalk_oneway.png
illum 2

newmtl taipei_road_white
Kd 0.90 0.90 0.88
illum 2

newmtl taipei_road_yellow
Kd 0.88 0.68 0.12
illum 2

newmtl taipei_road_green
Kd 0.14 0.44 0.24
illum 2

newmtl taipei_curb_red
Kd 0.78 0.14 0.12
illum 2

newmtl taipei_sidewalk
Kd 1.0 1.0 1.0
map_Kd textures/sidewalk_pavers.png
illum 2

newmtl taipei_curb
Kd 1.0 1.0 1.0
map_Kd textures/curb_granite.png
illum 2

newmtl taipei_pole_metal
Kd 0.20 0.22 0.25
Ks 0.5 0.5 0.5
Pm 0.8
Pr 0.35
illum 3

newmtl taipei_signal_body
Kd 0.08 0.09 0.10
illum 2

newmtl taipei_signal_red
Kd 1.0 0.04 0.02
Ke 10.0 0.14 0.04
illum 2

newmtl taipei_signal_off
Kd 0.07 0.08 0.07
Ks 0.8 0.8 0.8
Pr 0.08
Ni 1.5
illum 2

newmtl taipei_tree_bark
Kd 0.28 0.21 0.15
illum 2

newmtl taipei_tree_leaf
Kd 0.16 0.38 0.16
illum 2

newmtl taipei_lamp_glow
Kd 0.95 0.92 0.84
illum 2

newmtl taipei_sound_barrier
Kd 1.0 1.0 1.0
Ks 0.25 0.28 0.30
Pm 0.0
Pr 0.42
Ni 1.48
map_Kd textures/sound_barrier.png
illum 2

newmtl taipei_canopy_panel
Kd 0.86 0.88 0.90
Ks 0.35 0.35 0.38
Pm 0.2
Pr 0.38
illum 2

newmtl taipei_station_roof
Kd 0.56 0.30 0.22
Ks 0.20 0.16 0.14
Pm 0.0
Pr 0.58
illum 2

newmtl taipei_plaza_stone
Kd 0.62 0.61 0.58
illum 2

newmtl taipei_beimen_brick
Kd 0.52 0.16 0.11
illum 2

newmtl taipei_shinkong_rose
Kd 1.0 1.0 1.0
Ks 0.52 0.46 0.44
Ke 0.78 0.60 0.34
Pm 0.0
Pr 0.18
Ni 1.50
map_Kd textures/shinkong_rose.png
map_Ke textures/shinkong_rose_emissive.png
illum 2

newmtl taipei_pier_wood
Kd 0.46 0.31 0.20
illum 2

newmtl taipei_container_teal
Kd 0.12 0.44 0.50
illum 2

newmtl taipei_container_navy
Kd 0.14 0.22 0.38
illum 2

newmtl taipei_mrt_brown
Kd 0.62 0.40 0.16
Ks 0.35 0.32 0.28
Pm 0.0
Pr 0.30
illum 2

newmtl taipei_mrt_red
Kd 0.80 0.14 0.16
Ks 0.45 0.38 0.38
Pm 0.0
Pr 0.24
illum 2

newmtl taipei_mrt_green
Kd 0.06 0.50 0.28
Ks 0.38 0.45 0.40
Pm 0.0
Pr 0.26
illum 2

newmtl taipei_mrt_orange
Kd 0.90 0.52 0.08
Ks 0.45 0.40 0.32
Pm 0.0
Pr 0.24
illum 2

newmtl taipei_mrt_yellow
Kd 0.88 0.72 0.08
Ks 0.45 0.42 0.32
Pm 0.0
Pr 0.24
illum 2
"""
    (out_dir / "taipei_city.mtl").write_text(mtl, encoding="utf-8")
