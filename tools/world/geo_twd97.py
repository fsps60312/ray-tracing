"""WGS84 <-> TWD97/TM2 (EPSG:3826) <-> TileCoord + local [-10, +10) projection SSOT.

Why: Guarantees identical 2 km tile indexing and sub-millimeter local coordinates between
     Python world compilers and C++ runtime (src/math/world_pos.h, src/ui/nav_overlay.cpp).
Depends on: Python stdlib (math) only.
Used by: tools/world/compile_pbf_tiles.py, tools/world/test_world_pipeline.py.
"""

from __future__ import annotations

import math

TWD_A = 6378137.0
TWD_F = 1.0 / 298.257222101
TWD_E2 = TWD_F * (2.0 - TWD_F)
TWD_EP2 = TWD_E2 / (1.0 - TWD_E2)
TWD_K0 = 0.9999
TWD_FE = 250000.0
TWD_LON0_RAD = math.radians(121.0)

TAIPEI_ORIGIN_LAT = 25.0478
TAIPEI_ORIGIN_LON = 121.5170
METERS_PER_UNIT = 100.0
TILE_SIZE_WORLD = 20.0
TILE_HALF_WORLD = 10.0
TILE_SIZE_METERS = 2000.0


def wgs84_to_twd97(lat_deg: float, lon_deg: float) -> tuple[float, float]:
    """Converts WGS84 (lat, lon) degrees to TWD97/TM2 (Easting, Northing) meters."""
    phi = math.radians(lat_deg)
    lam = math.radians(lon_deg)
    sp = math.sin(phi)
    cp = math.cos(phi)
    tp = sp / cp if abs(cp) > 1e-12 else 0.0
    n = TWD_A / math.sqrt(1.0 - TWD_E2 * sp * sp)
    t = tp * tp
    c = TWD_EP2 * cp * cp
    a = cp * (lam - TWD_LON0_RAD)

    e4 = TWD_E2 * TWD_E2
    e6 = e4 * TWD_E2
    m = TWD_A * (
        (1.0 - TWD_E2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * phi
        - (3.0 * TWD_E2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) * math.sin(2.0 * phi)
        + (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * math.sin(4.0 * phi)
        - (35.0 * e6 / 3072.0) * math.sin(6.0 * phi)
    )
    a2 = a * a
    a3 = a2 * a
    a4 = a2 * a2
    a5 = a4 * a
    a6 = a4 * a2
    easting = TWD_FE + TWD_K0 * n * (
        a
        + (1.0 - t + c) * a3 / 6.0
        + (5.0 - 18.0 * t + t * t + 72.0 * c - 58.0 * TWD_EP2) * a5 / 120.0
    )
    northing = TWD_K0 * (
        m
        + n
        * tp
        * (
            a2 / 2.0
            + (5.0 - t + 9.0 * c + 4.0 * c * c) * a4 / 24.0
            + (61.0 - 58.0 * t + t * t + 600.0 * c - 330.0 * TWD_EP2) * a6 / 720.0
        )
    )
    return easting, northing


def twd97_to_wgs84(easting: float, northing: float) -> tuple[float, float]:
    """Converts TWD97/TM2 (Easting, Northing) meters back to WGS84 (lat, lon) degrees."""
    e1 = (1.0 - math.sqrt(1.0 - TWD_E2)) / (1.0 + math.sqrt(1.0 - TWD_E2))
    e4 = TWD_E2 * TWD_E2
    e6 = e4 * TWD_E2
    m = northing / TWD_K0
    mu = m / (TWD_A * (1.0 - TWD_E2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0))
    e1_2 = e1 * e1
    e1_3 = e1_2 * e1
    e1_4 = e1_2 * e1_2
    phi1 = (
        mu
        + (3.0 * e1 / 2.0 - 27.0 * e1_3 / 32.0) * math.sin(2.0 * mu)
        + (21.0 * e1_2 / 16.0 - 55.0 * e1_4 / 32.0) * math.sin(4.0 * mu)
        + (151.0 * e1_3 / 96.0) * math.sin(6.0 * mu)
        + (1097.0 * e1_4 / 512.0) * math.sin(8.0 * mu)
    )
    sp1 = math.sin(phi1)
    cp1 = math.cos(phi1)
    tp1 = sp1 / cp1
    n1 = TWD_A / math.sqrt(1.0 - TWD_E2 * sp1 * sp1)
    r1 = TWD_A * (1.0 - TWD_E2) / ((1.0 - TWD_E2 * sp1 * sp1) ** 1.5)
    t1 = tp1 * tp1
    c1 = TWD_EP2 * cp1 * cp1
    d = (easting - TWD_FE) / (n1 * TWD_K0)
    d2 = d * d
    d3 = d2 * d
    d4 = d2 * d2
    d5 = d4 * d
    d6 = d4 * d2
    lat_r = phi1 - (n1 * tp1 / r1) * (
        d2 / 2.0
        - (5.0 + 3.0 * t1 + 10.0 * c1 - 4.0 * c1 * c1 - 9.0 * TWD_EP2) * d4 / 24.0
        + (61.0 + 90.0 * t1 + 298.0 * c1 + 45.0 * t1 * t1 - 252.0 * TWD_EP2 - 3.0 * c1 * c1) * d6 / 720.0
    )
    lon_r = TWD_LON0_RAD + (
        d
        - (1.0 + 2.0 * t1 + c1) * d3 / 6.0
        + (5.0 - 2.0 * c1 + 28.0 * t1 - 3.0 * c1 * c1 + 8.0 * TWD_EP2 + 24.0 * t1 * t1) * d5 / 120.0
    ) / cp1
    return math.degrees(lat_r), math.degrees(lon_r)


ORIGIN_E, ORIGIN_N = wgs84_to_twd97(TAIPEI_ORIGIN_LAT, TAIPEI_ORIGIN_LON)


def wgs84_to_world_xz(lat_deg: float, lon_deg: float) -> tuple[float, float]:
    """Converts WGS84 (lat, lon) to global world XZ units (+X East, +Z South, 1 u = 100 m)."""
    e, n = wgs84_to_twd97(lat_deg, lon_deg)
    return (e - ORIGIN_E) / METERS_PER_UNIT, -(n - ORIGIN_N) / METERS_PER_UNIT


def wgs84_to_tile_local(lat_deg: float, lon_deg: float) -> tuple[int, int, float, float]:
    """Converts WGS84 (lat, lon) directly into (tx, tz, lx, lz) with lx, lz in [-10, +10)."""
    e, n = wgs84_to_twd97(lat_deg, lon_deg)
    dx_m = e - ORIGIN_E
    dz_m = -(n - ORIGIN_N)
    tx = math.floor((dx_m + 0.5 * TILE_SIZE_METERS) / TILE_SIZE_METERS)
    tz = math.floor((dz_m + 0.5 * TILE_SIZE_METERS) / TILE_SIZE_METERS)
    lx = (dx_m - tx * TILE_SIZE_METERS) / METERS_PER_UNIT
    lz = (dz_m - tz * TILE_SIZE_METERS) / METERS_PER_UNIT
    return tx, tz, lx, lz


def tile_local_to_wgs84(tx: int, tz: int, lx: float, lz: float) -> tuple[float, float]:
    """Converts (tx, tz, lx, lz) back to WGS84 (lat, lon) using exact integer tile arithmetic."""
    e = ORIGIN_E + tx * TILE_SIZE_METERS + lx * METERS_PER_UNIT
    n = ORIGIN_N - (tz * TILE_SIZE_METERS + lz * METERS_PER_UNIT)
    return twd97_to_wgs84(e, n)
