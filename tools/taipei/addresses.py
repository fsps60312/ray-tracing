#!/usr/bin/env python3
"""Map official Taipei City doorplates (OGDL v1.0) + real OSM store/church/parking names to buildings.

Inputs:
  - data/taipei/gov/taipei_addresses.csv   (data.gov.tw #155472, 臺北市政府民政局, OGDL v1.0)
  - build/taipei/districts/*.scene         (all 125,958 parametric building footprints)
  - assets/taipei/brand_locations.json     (5,584 real OSM chained-brand POIs)
  - data/taipei/osm/taipei_civic_places.json (OSM underground parkings & Christian churches)

Output:
  - assets/taipei/taipei_places.bin        (compact zlib-compressed "RTPL" v1 binary)

Usage:
  python3 tools/taipei/addresses.py
"""

from __future__ import annotations

import argparse
import csv
import json
import math
import pathlib
import re
import struct
import sys
import time
import zlib

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.coords import twd97_to_world_xz, wgs84_to_world_xz

CSV_PATH = _ROOT / "data" / "taipei" / "gov" / "taipei_addresses.csv"
DISTRICTS_DIR = _ROOT / "build" / "taipei" / "districts"
BRANDS_JSON = _ROOT / "assets" / "taipei" / "brand_locations.json"
CIVIC_JSON = _ROOT / "data" / "taipei" / "osm" / "taipei_civic_places.json"
OUT_BIN = _ROOT / "assets" / "taipei" / "taipei_places.bin"

# Official MOI/Taipei City district codes (鄉鎮市區代碼)
AREA_CODE_MAP: dict[str, tuple[str, str]] = {
    "63000010": ("松山區", "Songshan"),
    "63000020": ("信義區", "Xinyi"),
    "63000030": ("大安區", "Da'an"),
    "63000040": ("中山區", "Zhongshan"),
    "63000050": ("中正區", "Zhongzheng"),
    "63000060": ("大同區", "Datong"),
    "63000070": ("萬華區", "Wanhua"),
    "63000080": ("文山區", "Wenshan"),
    "63000090": ("南港區", "Nangang"),
    "63000100": ("內湖區", "Neihu"),
    "63000110": ("士林區", "Shilin"),
    "63000120": ("北投區", "Beitou"),
}

_FW_TRANS = str.maketrans({
    "０": "0", "１": "1", "２": "2", "３": "3", "４": "4",
    "５": "5", "６": "6", "７": "7", "８": "8", "９": "9",
    "－": "-", "—": "-", "–": "-", "＿": "_", "　": " ",
    "Ａ": "A", "Ｂ": "B", "Ｃ": "C", "Ｄ": "D", "Ｅ": "E",
    "Ｆ": "F", "Ｇ": "G", "Ｈ": "H", "Ｉ": "I", "Ｊ": "J",
})

_FLOOR_SUFFIX_RE = re.compile(r"(?:地下[一二三四五六七八九十\d]*樓?|[一二三四五六七八九十百\d]+樓.*|[Bb]\d+.*|頂樓.*|夾層.*|屋頂.*|之\d+樓.*)$")
_BASE_NUM_RE = re.compile(r"^(\d+(?:[-之]\d+)?號)")
_NUM_INT_RE = re.compile(r"^(\d+)")
_PAREN_NOTE_RE = re.compile(r"[（(][^）)]*[）)]")
_BASEMENT_RE = re.compile(r"(?:^|[^A-Za-z])B\d+", re.IGNORECASE)
_ABOVE_FLOOR_RE = re.compile(r"([一二三四五六七八九十百廿卅\d]+)樓")
_ABOVE_FLOOR_F_RE = re.compile(r"(?:^|[^\dA-Za-z])(\d{1,3})F(?:\b|[^\w])", re.IGNORECASE)

_ZH_DIGITS: dict[str, int] = {
    "零": 0, "一": 1, "二": 2, "三": 3, "四": 4,
    "五": 5, "六": 6, "七": 7, "八": 8, "九": 9,
}


def _parse_zh_or_int(tok: str) -> int:
    s = tok.strip()
    if not s:
        return 0
    if s.isdigit():
        return int(s)
    total = 0
    cur = 0
    for ch in s:
        if ch in _ZH_DIGITS:
            cur = _ZH_DIGITS[ch]
        elif ch == "廿":
            total += 20
            cur = 0
        elif ch == "卅":
            total += 30
            cur = 0
        elif ch == "十":
            total += (cur if cur > 0 else 1) * 10
            cur = 0
        elif ch == "百":
            total += (cur if cur > 0 else 1) * 100
            cur = 0
        else:
            return 0
    total += cur
    return total


def parse_floor_info(raw_num: str) -> tuple[int, bool]:
    """Parse Taipei doorplate floor field -> (above_ground_floor, has_basement)."""
    s = _norm(raw_num)
    if not s:
        return (0, False)
    idx = s.find("號")
    tail = s[idx + 1 :] if idx >= 0 else s
    tail = _PAREN_NOTE_RE.sub("", tail).strip()
    has_basement = ("地下" in tail) or bool(_BASEMENT_RE.search(tail))
    floor = 0
    # Strip basement clause before scanning above-ground floor tokens
    clean_tail = re.sub(r"地下[一二三四五六七八九十百廿卅\d]*樓?", "", tail)
    clean_tail = re.sub(r"(?:^|[^A-Za-z])B\d+", "", clean_tail, flags=re.IGNORECASE)
    m = _ABOVE_FLOOR_RE.search(clean_tail)
    if m:
        v = _parse_zh_or_int(m.group(1))
        if 1 <= v <= 101:
            floor = v
    else:
        mf = _ABOVE_FLOOR_F_RE.search(clean_tail)
        if mf:
            v = int(mf.group(1))
            if 1 <= v <= 101:
                floor = v
    if floor == 0 and not has_basement and idx >= 0:
        floor = 1
    return (floor, has_basement)


def load_building_calibration_priors(
    csv_path: pathlib.Path,
    osm_brands: list,
    civic_places: list,
    cell: float = 0.35,
) -> dict:
    """Build compact spatial priors from official doorplates + OSM brands + churches/multi-storey parkings."""
    t0 = time.monotonic()
    door_grid: dict[tuple[int, int], list[tuple[float, float, int, int, bool]]] = {}
    door_pts = 0
    if csv_path.exists():
        # Compress 1.16M rows by exact TWD97 coordinate pair -> [max_floor, row_count, has_basement]
        by_coord: dict[tuple[int, int], list] = {}
        with csv_path.open("r", encoding="utf-8-sig", newline="") as f:
            reader = csv.reader(f)
            header = next(reader, None)
            if header and len(header) >= 11:
                for row in reader:
                    if len(row) < 11:
                        continue
                    try:
                        # Round to 0.1 m integer key for compact, fast aggregation
                        tx_k = int(round(float(row[9]) * 10.0))
                        ty_k = int(round(float(row[10]) * 10.0))
                    except ValueError:
                        continue
                    fl, has_b = parse_floor_info(row[8])
                    rec = by_coord.get((tx_k, ty_k))
                    if rec is None:
                        by_coord[(tx_k, ty_k)] = [fl, 1, has_b]
                    else:
                        if fl > rec[0]:
                            rec[0] = fl
                        rec[1] += 1
                        if has_b:
                            rec[2] = True
        inv_c = 1.0 / cell
        for (tx_k, ty_k), (max_fl, rcnt, has_b) in by_coord.items():
            wx, wz = twd97_to_world_xz(tx_k * 0.1, ty_k * 0.1)
            gx = int(math.floor(wx * inv_c))
            gz = int(math.floor(wz * inv_c))
            door_grid.setdefault((gx, gz), []).append((wx, wz, max_fl, rcnt, has_b))
        door_pts = len(by_coord)

    inv_c = 1.0 / cell
    brand_grid: dict[tuple[int, int], list[tuple[float, float, str]]] = {}
    brand_pts = 0
    for b in osm_brands:
        cat = str(getattr(b, "category", "") or "")
        if not cat or cat == "fuel":
            continue
        pos = getattr(b, "pos_xz", None)
        if not pos:
            continue
        wx, wz = float(pos[0]), float(pos[1])
        gx = int(math.floor(wx * inv_c))
        gz = int(math.floor(wz * inv_c))
        brand_grid.setdefault((gx, gz), []).append((wx, wz, cat))
        brand_pts += 1

    civic_grid: dict[tuple[int, int], list[tuple[float, float, str]]] = {}
    civic_pts = 0
    for cp in civic_places:
        kind = str(getattr(cp, "kind", "") or "")
        if kind == "church":
            role = "church"
        elif bool(getattr(cp, "is_multi_storey", False)):
            role = "parking"
        else:
            continue
        wx, wz = float(cp.pos_xz[0]), float(cp.pos_xz[1])
        gx = int(math.floor(wx * inv_c))
        gz = int(math.floor(wz * inv_c))
        civic_grid.setdefault((gx, gz), []).append((wx, wz, role))
        civic_pts += 1

    print(
        f"[calibration] Loaded priors in {time.monotonic()-t0:.2f}s: "
        f"door_pts={door_pts}, brand_pts={brand_pts}, civic_pts={civic_pts}",
        flush=True,
    )
    return {
        "cell": cell,
        "door_grid": door_grid,
        "brand_grid": brand_grid,
        "civic_grid": civic_grid,
        "door_pts": door_pts,
        "brand_pts": brand_pts,
        "civic_pts": civic_pts,
    }


def _norm(s: str) -> str:
    return s.translate(_FW_TRANS).strip()


def _base_door_number(raw_num: str) -> tuple[str, int]:
    """Strip floor/unit suffixes -> ('91號', 91) or ('91之1號', 91)."""
    s = _norm(raw_num)
    if not s:
        return ("", -1)
    # Strip trailing floor markers
    s = _FLOOR_SUFFIX_RE.sub("", s).strip()
    m = _BASE_NUM_RE.match(s)
    if m:
        base = m.group(1)
    else:
        idx = s.find("號")
        base = s[: idx + 1] if idx >= 0 else s
    mi = _NUM_INT_RE.match(base)
    num_int = int(mi.group(1)) if mi else -1
    return (base, num_int)


def _point_in_poly(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    if n < 3:
        return False
    j = n - 1
    for i in range(n):
        xi, zi = poly[i]
        xj, zj = poly[j]
        if (zi > pz) != (zj > pz):
            dz = zj - zi
            if abs(dz) > 1e-12 and px < xi + (xj - xi) * ((pz - zi) / dz):
                inside = not inside
        j = i
    return inside


def _dist_seg_sq(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    dx, dz = bx - ax, bz - az
    l2 = dx * dx + dz * dz
    if l2 < 1e-10:
        return (px - ax) ** 2 + (pz - az) ** 2
    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
    qx, qz = ax + t * dx, az + t * dz
    return (px - qx) ** 2 + (pz - qz) ** 2


def _load_buildings(districts_dir: pathlib.Path) -> list[tuple[float, float, float, float, list[tuple[float, float]], str]]:
    """Return list of (x0, z0, x1, z1, poly_xz, dist_en)."""
    out = []
    for fp in sorted(districts_dir.glob("*.scene")):
        slug = fp.stem
        if slug == "new_taipei":
            continue
        dist_en = slug.replace("_", " ").title()
        if slug == "daan":
            dist_en = "Da'an"
        with fp.open("r", encoding="utf-8") as f:
            for line in f:
                if not line.startswith("building "):
                    continue
                idx = line.find(" pts ")
                if idx < 0:
                    continue
                pts_s = line[idx + 5 :].strip()
                poly: list[tuple[float, float]] = []
                x0 = z0 = float("inf")
                x1 = z1 = float("-inf")
                for tok in pts_s.split(";"):
                    if not tok:
                        continue
                    xs, zs = tok.split(",", 1)
                    x, z = float(xs), float(zs)
                    poly.append((x, z))
                    if x < x0: x0 = x
                    if x > x1: x1 = x
                    if z < z0: z0 = z
                    if z > z1: z1 = z
                if len(poly) >= 3:
                    # Drop duplicate closing vertex for faster PIP
                    if poly[0] == poly[-1]:
                        poly.pop()
                    if len(poly) >= 3:
                        out.append((x0, z0, x1, z1, poly, dist_en))
    return out


def _format_address_group(dist_zh: str, dist_en: str, entries: list[tuple[str, str, str, str, int]]) -> tuple[str, str]:
    """Compact [(road, lane, alley, base_num, num_int)] -> (zh_addr, ascii_hint)."""
    if not entries:
        return ("", "")
    # Group by (road, lane, alley)
    by_prefix: dict[tuple[str, str, str], list[tuple[int, str]]] = {}
    for road, lane, alley, base, ni in entries:
        key = (road, lane, alley)
        by_prefix.setdefault(key, []).append((ni, base))
    # Sort prefixes by number of attached doorplates descending
    parts_zh: list[str] = []
    ascii_nums = ""
    for (road, lane, alley), nums in sorted(by_prefix.items(), key=lambda kv: -len(kv[1])):
        uniq = sorted(set(nums), key=lambda t: (t[0] if t[0] >= 0 else 10**9, t[1]))
        prefix = f"{road}{lane}{alley}"
        if len(uniq) == 1:
            num_str = uniq[0][1]
            if not ascii_nums:
                ascii_nums = f"#{uniq[0][0]}" if uniq[0][0] >= 0 else ""
        else:
            first_i, first_s = uniq[0]
            last_i, last_s = uniq[-1]
            if first_i >= 0 and last_i >= 0 and last_i > first_i:
                num_str = f"{first_i}-{last_i}號"
                if not ascii_nums:
                    ascii_nums = f"#{first_i}-{last_i}"
            else:
                num_str = f"{first_s},{last_s}"
                if not ascii_nums:
                    ascii_nums = f"#{first_i}" if first_i >= 0 else ""
        parts_zh.append(f"{prefix}{num_str}")
        if len(parts_zh) >= 2:
            break
    zh = f"{dist_zh}{''.join(parts_zh[:1])}" if len(parts_zh) == 1 else f"{dist_zh}{' / '.join(parts_zh)}"
    asc = f"{dist_en} {ascii_nums}".strip()
    return (zh, asc)


def _ascii_only(s: str) -> str:
    return "".join(ch if 32 <= ord(ch) <= 126 else " " for ch in s).strip()


def _clean_brand_ascii(s: str) -> str:
    out = re.sub(r"\s+", " ", _ascii_only(s)).strip()
    return out


# Exact hero landmarks excluded from OSM buildings in tools/taipei/landmarks.py
HERO_LANDMARKS: tuple[tuple[str, float, float, float, str, str, str], ...] = (
    # (zh_name, lat, lon, excl_r_world, zh_addr, en_name, en_addr)
    ("台北101", 25.033964, 121.564468, 1.35, "信義區信義路五段7號", "Taipei 101", "Xinyi #7 Sec 5 Xinyi Rd"),
    ("南山廣場", 25.034250, 121.567350, 0.85, "信義區松仁路100號", "Nan Shan Plaza", "Xinyi #100 Songren Rd"),
    ("台北天空塔", 25.035900, 121.565300, 0.80, "信義區松智路/松壽路口", "Taipei Sky Tower", "Xinyi Songzhi/Songshou"),
    ("富邦A25總部", 25.038750, 121.569400, 0.85, "信義區松高路77號", "Fubon A25", "Xinyi #77 Songgao Rd"),
    ("國泰置地廣場", 25.039850, 121.566450, 0.78, "信義區忠孝東路五段68號", "Cathay Landmark", "Xinyi #68 Sec 5 Zhongxiao E Rd"),
    ("新光人壽保險摩天大樓", 25.046170, 121.515290, 0.72, "中正區忠孝西路一段66號", "Shin Kong Life Tower", "Zhongzheng #66 Sec 1 Zhongxiao W Rd"),
    ("臺北大巨蛋", 25.042200, 121.560000, 1.65, "信義區忠孝東路四段515號", "Taipei Dome", "Xinyi #515 Sec 4 Zhongxiao E Rd"),
    ("國父紀念館", 25.040000, 121.560200, 0.72, "信義區仁愛路四段505號", "Sun Yat-sen Memorial Hall", "Xinyi #505 Sec 4 Ren'ai Rd"),
    ("艋舺龍山寺", 25.037200, 121.499900, 0.50, "萬華區廣州街211號", "Longshan Temple", "Wanhua #211 Guangzhou St"),
    ("國立中正紀念堂", 25.034810, 121.521520, 1.30, "中正區中山南路21號", "CKS Memorial Hall", "Zhongzheng #21 Zhongshan S Rd"),
    ("國家音樂廳", 25.036990, 121.519260, 0.92, "中正區中山南路21-1號", "National Concert Hall", "Zhongzheng #21-1 Zhongshan S Rd"),
    ("國家戲劇院", 25.035320, 121.518250, 0.92, "中正區中山南路21-1號", "National Theater", "Zhongzheng #21-1 Zhongshan S Rd"),
    ("自由廣場牌樓", 25.036650, 121.517720, 0.65, "中正區中山南路21號", "Liberty Square Paifang", "Zhongzheng #21 Zhongshan S Rd"),
    ("臺北府城北門 (承恩門)", 25.047720, 121.511210, 0.28, "中正區忠孝西路一段", "Beimen North Gate", "Zhongzheng Sec 1 Zhongxiao W Rd"),
    ("圓山大飯店", 25.078550, 121.526200, 1.30, "中山區中山北路四段1號", "Grand Hotel", "Zhongshan #1 Sec 4 Zhongshan N Rd"),
    ("美麗華摩天輪", 25.083600, 121.557200, 0.75, "中山區敬業三路20號", "Miramar Ferris Wheel", "Zhongshan #20 Jingye 3rd Rd"),
    ("中華民國總統府", 25.040000, 121.511900, 1.05, "中正區重慶南路一段122號", "Presidential Office", "Zhongzheng #122 Sec 1 Chongqing S Rd"),
    ("臺北車站", 25.047800, 121.517000, 1.10, "中正區北平西路3號", "Taipei Main Station", "Zhongzheng #3 Beiping W Rd"),
    ("臺北表演藝術中心", 25.085000, 121.524170, 0.72, "士林區劍潭路1號", "Taipei Performing Arts Center", "Shilin #1 Jiantan Rd"),
    ("臺北流行音樂中心", 25.052600, 121.607900, 1.00, "南港區市民大道八段99號", "Taipei Music Center", "Nangang #99 Sec 8 Civic Blvd"),
    ("臺北松山機場航廈", 25.063700, 121.551700, 1.00, "松山區敦化北路340-9號", "Songshan Airport Terminal", "Songshan #340-9 Dunhua N Rd"),
)


def build_places_bin(
    csv_path: pathlib.Path = CSV_PATH,
    districts_dir: pathlib.Path = DISTRICTS_DIR,
    brands_json: pathlib.Path = BRANDS_JSON,
    civic_json: pathlib.Path = CIVIC_JSON,
    out_bin: pathlib.Path = OUT_BIN,
) -> int:
    t0 = time.monotonic()
    blds = _load_buildings(districts_dir)
    print(f"[addresses] Loaded {len(blds)} building footprints from {districts_dir.relative_to(_ROOT)} ({time.monotonic()-t0:.2f}s)")

    # Spatial hash of buildings (cell = 0.45 world units = 45 m)
    cell = 0.45
    grid: dict[tuple[int, int], list[int]] = {}
    for bi, (x0, z0, x1, z1, _poly, _den) in enumerate(blds):
        gx0 = int(math.floor(x0 / cell))
        gx1 = int(math.floor(x1 / cell))
        gz0 = int(math.floor(z0 / cell))
        gz1 = int(math.floor(z1 / cell))
        for gz in range(gz0, gz1 + 1):
            for gx in range(gx0, gx1 + 1):
                grid.setdefault((gx, gz), []).append(bi)

    def match_building(wx: float, wz: float, snap_w: float = 0.14) -> int:
        gx, gz = int(math.floor(wx / cell)), int(math.floor(wz / cell))
        seen: set[int] = set()
        cands: list[int] = []
        # Check cell first for fast exact PIP hit
        for bi in grid.get((gx, gz), ()):
            x0, z0, x1, z1, poly, _ = blds[bi]
            if x0 <= wx <= x1 and z0 <= wz <= z1 and _point_in_poly(wx, wz, poly):
                return bi
            seen.add(bi)
            cands.append(bi)
        # Fallback: nearest building edge within snap_w (14 m)
        best_bi = -1
        best_d2 = snap_w * snap_w
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for bi in grid.get((gx + dx, gz + dz), ()):
                    if bi in seen:
                        continue
                    seen.add(bi)
                    cands.append(bi)
        for bi in cands:
            x0, z0, x1, z1, poly, _ = blds[bi]
            if wx < x0 - snap_w or wx > x1 + snap_w or wz < z0 - snap_w or wz > z1 + snap_w:
                continue
            if _point_in_poly(wx, wz, poly):
                return bi
            n = len(poly)
            for i in range(n):
                ax, az = poly[i]
                bx, bz = poly[(i + 1) % n]
                d2 = _dist_seg_sq(wx, wz, ax, az, bx, bz)
                if d2 < best_d2:
                    best_d2 = d2
                    best_bi = bi
        return best_bi

    # 1. Stream official Taipei City doorplate CSV & deduplicate base street addresses
    t1 = time.monotonic()
    raw_rows = 0
    seen_base: set[tuple[str, str, str, str, str]] = set()
    bld_addrs: dict[int, list[tuple[str, str, str, str, int]]] = {}
    bld_dist_zh: dict[int, str] = {}
    matched_doors = 0
    unmatched_doors = 0

    with csv_path.open("r", encoding="utf-8-sig", newline="") as f:
        reader = csv.reader(f)
        header = next(reader, None)
        if not header or len(header) < 11:
            raise RuntimeError(f"Unexpected address CSV header: {header}")
        for row in reader:
            if len(row) < 11:
                continue
            raw_rows += 1
            area_code = row[1].strip()
            road = _norm(row[4])
            if not road:
                road = _norm(row[5])
            lane = _norm(row[6])
            alley = _norm(row[7])
            base_num, num_int = _base_door_number(row[8])
            if not road or not base_num:
                continue
            key = (area_code, road, lane, alley, base_num)
            if key in seen_base:
                continue
            seen_base.add(key)
            try:
                tx = float(row[9])
                ty = float(row[10])
            except ValueError:
                continue
            wx, wz = twd97_to_world_xz(tx, ty)
            bi = match_building(wx, wz, snap_w=0.14)
            if bi >= 0:
                dist_zh = AREA_CODE_MAP.get(area_code, ("", ""))[0]
                bld_dist_zh.setdefault(bi, dist_zh)
                bld_addrs.setdefault(bi, []).append((road, lane, alley, base_num, num_int))
                matched_doors += 1
            else:
                unmatched_doors += 1

    print(
        f"[addresses] CSV streamed in {time.monotonic()-t1:.2f}s: "
        f"raw_rows={raw_rows}, unique_base={len(seen_base)}, matched={matched_doors}, unmatched={unmatched_doors}, "
        f"buildings_with_addr={len(bld_addrs)}"
    )

    # 2. Join real OSM store/chain names from brand_locations.json
    bld_stores: dict[int, list[str]] = {}
    bld_en_names: dict[int, str] = {}
    standalone: list[tuple[float, float, float, float, str, str, str]] = []

    def _add_bld_name(bi: int, name: str, prepend: bool = False, en_hint: str = "") -> None:
        if not name:
            return
        nl = name.lower()
        lst = bld_stores.setdefault(bi, [])
        if any(x.lower() == nl for x in lst):
            if en_hint and bi not in bld_en_names:
                bld_en_names[bi] = en_hint
            return
        if prepend:
            lst.insert(0, name)
            if len(lst) > 3:
                del lst[3:]
        elif len(lst) < 3:
            lst.append(name)
        if en_hint and bi not in bld_en_names:
            bld_en_names[bi] = en_hint

    # 1b. Join real OSM building names (prepend ahead of ground-floor chain stores)
    osm_dir = _ROOT / "data" / "taipei" / "osm"
    named_blds_matched = 0
    if osm_dir.exists():
        seen_osm_bld: set[int] = set()
        for df in sorted(osm_dir.glob("*_full.json")):
            if df.name.startswith(("taipei_", "new_taipei_")):
                continue
            try:
                odata = json.loads(df.read_text(encoding="utf-8"))
            except Exception:
                continue
            nodes_ll: dict[int, tuple[float, float]] = {}
            for el in odata.get("elements", []):
                if el.get("type") == "node" and "lat" in el and "lon" in el:
                    nodes_ll[int(el["id"])] = (float(el["lat"]), float(el["lon"]))
            for el in odata.get("elements", []):
                eid = int(el.get("id", -1))
                if eid >= 0 and eid in seen_osm_bld:
                    continue
                tags = el.get("tags") or {}
                if "building" not in tags and "building:part" not in tags:
                    continue
                name = str(tags.get("name") or tags.get("name:zh") or tags.get("name:en") or "").strip()
                if not name:
                    continue
                en_name = str(tags.get("name:en") or "").strip()
                lat = lon = None
                geom = el.get("geometry")
                if geom:
                    lat = sum(g["lat"] for g in geom) / len(geom)
                    lon = sum(g["lon"] for g in geom) / len(geom)
                elif el.get("center"):
                    lat = el["center"].get("lat")
                    lon = el["center"].get("lon")
                elif el.get("nodes"):
                    pts_ll = [nodes_ll[n] for n in el["nodes"] if n in nodes_ll]
                    if pts_ll:
                        lat = sum(p[0] for p in pts_ll) / len(pts_ll)
                        lon = sum(p[1] for p in pts_ll) / len(pts_ll)
                if lat is None or lon is None:
                    continue
                if eid >= 0:
                    seen_osm_bld.add(eid)
                wx, wz = wgs84_to_world_xz(float(lat), float(lon))
                bi = match_building(wx, wz, snap_w=0.06)
                if bi >= 0:
                    _add_bld_name(bi, name, prepend=True, en_hint=_clean_brand_ascii(en_name))
                    named_blds_matched += 1
        print(f"[addresses] Joined OSM building names: matched_to_bld={named_blds_matched}")

    # 1c. Add all 21 Taipei hero landmarks (excluded from OSM buildings in landmarks.py)
    for zh_name, lat, lon, excl_r, zh_addr, en_name, en_addr in HERO_LANDMARKS:
        wx, wz = wgs84_to_world_xz(lat, lon)
        hw = excl_r * 0.65
        asc = f"{en_name} | {en_addr}" if en_addr else en_name
        standalone.append((wx - hw, wz - hw, wx + hw, wz + hw, zh_addr, zh_name, asc))
    print(f"[addresses] Added hero landmarks: {len(HERO_LANDMARKS)}")

    if brands_json.exists():
        bdata = json.loads(brands_json.read_text(encoding="utf-8"))
        b_matched = 0
        b_standalone = 0
        for loc in bdata.get("locations", []):
            name = str(loc.get("n") or "").strip()
            if not name:
                continue
            xz = loc.get("xz")
            if not xz or len(xz) != 2:
                continue
            wx, wz = float(xz[0]), float(xz[1])
            bi = match_building(wx, wz, snap_w=0.18)
            if bi >= 0:
                _add_bld_name(bi, name, prepend=False)
                b_matched += 1
            else:
                # Fuel stations / standalone kiosks
                standalone.append((wx - 0.06, wz - 0.06, wx + 0.06, wz + 0.06, "", name, _clean_brand_ascii(name)))
                b_standalone += 1
        print(f"[addresses] Joined OSM brands: matched_to_bld={b_matched}, standalone={b_standalone}")

    # 3. Join real OSM churches & underground parkings
    if civic_json.exists():
        cdata = json.loads(civic_json.read_text(encoding="utf-8"))
        cp_seen: set[tuple[str, int, int]] = set()
        cp_matched = 0
        cp_standalone = 0
        for el in cdata.get("elements", []):
            tags = el.get("tags") or {}
            am = str(tags.get("amenity", "")).lower()
            bval = str(tags.get("building", "")).lower()
            rel = str(tags.get("religion", "")).lower()
            if am == "parking_entrance" or (am == "parking" and str(tags.get("parking", "")).lower() in ("underground", "multi-storey")):
                kind_tag = "地下停車場" if am == "parking_entrance" or str(tags.get("parking", "")).lower() == "underground" else "立體停車場"
                kind_en = "Parking"
            elif (rel == "christian" and am == "place_of_worship") or bval in ("church", "cathedral", "chapel"):
                kind_tag = "教會"
                kind_en = "Church"
            else:
                continue
            name = str(tags.get("name") or tags.get("name:zh") or tags.get("name:en") or "").strip()
            if not name:
                name = kind_tag
            lat = el.get("lat")
            lon = el.get("lon")
            if lat is None or lon is None:
                c = el.get("center")
                if c:
                    lat, lon = c.get("lat"), c.get("lon")
            if lat is None or lon is None:
                continue
            wx, wz = wgs84_to_world_xz(float(lat), float(lon))
            dk = (name, int(round(wx * 4)), int(round(wz * 4)))
            if dk in cp_seen:
                continue
            cp_seen.add(dk)
            bi = match_building(wx, wz, snap_w=0.16)
            if bi >= 0 and kind_en == "Church":
                _add_bld_name(bi, name, prepend=True)
                cp_matched += 1
            else:
                standalone.append((wx - 0.05, wz - 0.05, wx + 0.05, wz + 0.05, "", name, f"{kind_en}: {_clean_brand_ascii(name)}".strip(": ")))
                cp_standalone += 1
        print(f"[addresses] Joined OSM churches & parkings: matched_to_bld={cp_matched}, standalone={cp_standalone}")

    # 4. Pack compact "RTPL" v1 binary with deduplicated UTF-8 string pool + zlib
    pool = bytearray(b"\x00")
    str_offs: dict[str, int] = {"": 0}

    def intern(s: str) -> int:
        if not s:
            return 0
        off = str_offs.get(s)
        if off is not None:
            return off
        off = len(pool)
        pool.extend(s.encode("utf-8"))
        pool.append(0)
        str_offs[s] = off
        return off

    recs = bytearray()
    count = 0
    all_bis = sorted(set(bld_addrs.keys()) | set(bld_stores.keys()))
    for bi in all_bis:
        x0, z0, x1, z1, _poly, dist_en = blds[bi]
        dist_zh = bld_dist_zh.get(bi, "")
        addr_zh, addr_asc = _format_address_group(dist_zh, dist_en, bld_addrs.get(bi, []))
        store_zh = " · ".join(bld_stores.get(bi, []))
        store_asc = bld_en_names.get(bi, "") or _clean_brand_ascii(store_zh)
        if store_asc and addr_asc:
            asc = f"{store_asc} | {addr_asc}"
        elif store_asc:
            asc = store_asc
        else:
            asc = addr_asc
        ao = intern(addr_zh)
        so = intern(store_zh)
        asco = intern(asc)
        recs.extend(struct.pack("<4f3I", x0, z0, x1, z1, ao, so, asco))
        count += 1

    for x0, z0, x1, z1, addr_zh, store_zh, asc in standalone:
        ao = intern(addr_zh)
        so = intern(store_zh)
        asco = intern(asc)
        recs.extend(struct.pack("<4f3I", x0, z0, x1, z1, ao, so, asco))
        count += 1

    raw_payload = bytes(recs) + struct.pack("<I", len(pool)) + bytes(pool)
    z_payload = zlib.compress(raw_payload, level=6)
    header = struct.pack("<4sIII", b"RTPL", 1, count, 1)
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    out_bin.write_bytes(header + z_payload)
    print(
        f"[addresses] Wrote {out_bin.relative_to(_ROOT)}: "
        f"records={count} (buildings={len(all_bis)}, standalone={len(standalone)}), "
        f"pool={len(pool)/1e6:.2f} MB, raw={len(raw_payload)/1e6:.2f} MB, "
        f"zlib={len(header)+len(z_payload):.0f} bytes ({(len(header)+len(z_payload))/1e6:.2f} MB) "
        f"in {time.monotonic()-t0:.2f}s"
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Build compact RTPL v1 Taipei address + store/POI index.")
    ap.add_argument("--csv", type=pathlib.Path, default=CSV_PATH)
    ap.add_argument("--districts-dir", type=pathlib.Path, default=DISTRICTS_DIR)
    ap.add_argument("--brands", type=pathlib.Path, default=BRANDS_JSON)
    ap.add_argument("--civic", type=pathlib.Path, default=CIVIC_JSON)
    ap.add_argument("--out", type=pathlib.Path, default=OUT_BIN)
    args = ap.parse_args()
    return build_places_bin(args.csv, args.districts_dir, args.brands, args.civic, args.out)


if __name__ == "__main__":
    raise SystemExit(main())
