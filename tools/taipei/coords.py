"""Coordinate transforms: WGS84 (EPSG:4326) <-> TWD97/TM2 (EPSG:3826) <-> Taipei local world."""

from __future__ import annotations

import math

# GRS80 ellipsoid parameters used by TWD97 / TM2 (EPSG:3826)
_A = 6378137.0
_F = 1.0 / 298.257222101
_E2 = 2.0 * _F - _F * _F
_EP2 = _E2 / (1.0 - _E2)
_K0 = 0.9999
_LON0 = math.radians(121.0)
_FE = 250000.0
_FN = 0.0

# Taipei local world coordinate system:
#   origin: Taipei Main Station (25.0478° N, 121.5170° E)
#   scale:  1.0 world unit = 100.0 meters
#   axes:   +X = East, +Y = Up, -Z = North
ORIGIN_LAT = 25.0478
ORIGIN_LON = 121.5170
METERS_PER_UNIT = 100.0


def _meridional_arc(lat_rad: float) -> float:
    e2 = _E2
    e4 = e2 * e2
    e6 = e4 * e2
    return _A * (
        (1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * lat_rad
        - (3.0 * e2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) * math.sin(2.0 * lat_rad)
        + (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * math.sin(4.0 * lat_rad)
        - (35.0 * e6 / 3072.0) * math.sin(6.0 * lat_rad)
    )


def wgs84_to_twd97(lat: float, lon: float) -> tuple[float, float]:
    """Convert WGS84 (lat, lon in degrees) to TWD97 / TM2 (easting, northing in meters)."""
    phi = math.radians(lat)
    lam = math.radians(lon)
    sin_p = math.sin(phi)
    cos_p = math.cos(phi)
    tan_p = math.tan(phi)
    n = _A / math.sqrt(1.0 - _E2 * sin_p * sin_p)
    t = tan_p * tan_p
    c = _EP2 * cos_p * cos_p
    a_val = (lam - _LON0) * cos_p
    m = _meridional_arc(phi)

    easting = _FE + _K0 * n * (
        a_val
        + (1.0 - t + c) * (a_val**3) / 6.0
        + (5.0 - 18.0 * t + t * t + 72.0 * c - 58.0 * _EP2) * (a_val**5) / 120.0
    )
    northing = _FN + _K0 * (
        m
        + n
        * tan_p
        * (
            (a_val**2) / 2.0
            + (5.0 - t + 9.0 * c + 4.0 * c * c) * (a_val**4) / 24.0
            + (61.0 - 58.0 * t + t * t + 600.0 * c - 330.0 * _EP2) * (a_val**6) / 720.0
        )
    )
    return easting, northing


def twd97_to_wgs84(easting: float, northing: float) -> tuple[float, float]:
    """Convert TWD97 / TM2 (easting, northing in meters) to WGS84 (lat, lon in degrees)."""
    x = easting - _FE
    y = northing - _FN
    m = y / _K0
    e1 = (1.0 - math.sqrt(1.0 - _E2)) / (1.0 + math.sqrt(1.0 - _E2))
    mu = m / (_A * (1.0 - _E2 / 4.0 - 3.0 * _E2**2 / 64.0 - 5.0 * _E2**3 / 256.0))

    phi1 = (
        mu
        + (3.0 * e1 / 2.0 - 27.0 * e1**3 / 32.0) * math.sin(2.0 * mu)
        + (21.0 * e1**2 / 16.0 - 55.0 * e1**4 / 32.0) * math.sin(4.0 * mu)
        + (151.0 * e1**3 / 96.0) * math.sin(6.0 * mu)
        + (1097.0 * e1**4 / 512.0) * math.sin(8.0 * mu)
    )

    sin_p = math.sin(phi1)
    cos_p = math.cos(phi1)
    tan_p = math.tan(phi1)
    n1 = _A / math.sqrt(1.0 - _E2 * sin_p * sin_p)
    r1 = _A * (1.0 - _E2) / ((1.0 - _E2 * sin_p * sin_p) ** 1.5)
    t1 = tan_p * tan_p
    c1 = _EP2 * cos_p * cos_p
    d = x / (n1 * _K0)

    lat = phi1 - (n1 * tan_p / r1) * (
        (d**2) / 2.0
        - (5.0 + 3.0 * t1 + 10.0 * c1 - 4.0 * c1 * c1 - 9.0 * _EP2) * (d**4) / 24.0
        + (61.0 + 90.0 * t1 + 298.0 * c1 + 45.0 * t1 * t1 - 252.0 * _EP2 - 3.0 * c1 * c1) * (d**6) / 720.0
    )
    lon = _LON0 + (
        d
        - (1.0 + 2.0 * t1 + c1) * (d**3) / 6.0
        + (5.0 - 2.0 * c1 + 28.0 * t1 - 3.0 * c1 * c1 + 8.0 * _EP2 + 24.0 * t1 * t1) * (d**5) / 120.0
    ) / cos_p
    return math.degrees(lat), math.degrees(lon)


ORIGIN_TWD97_E, ORIGIN_TWD97_N = wgs84_to_twd97(ORIGIN_LAT, ORIGIN_LON)


def twd97_to_world_xz(easting: float, northing: float) -> tuple[float, float]:
    """Convert TWD97 meters to local world (x, z) in 100m units (+X East, -Z North)."""
    x = (easting - ORIGIN_TWD97_E) / METERS_PER_UNIT
    z = -(northing - ORIGIN_TWD97_N) / METERS_PER_UNIT
    return x, z


def wgs84_to_world_xz(lat: float, lon: float) -> tuple[float, float]:
    """Convert WGS84 degrees to local world (x, z) in 100m units (+X East, -Z North)."""
    e, n = wgs84_to_twd97(lat, lon)
    return twd97_to_world_xz(e, n)


def world_xz_to_twd97(x: float, z: float) -> tuple[float, float]:
    """Convert local world (x, z) to TWD97 (easting, northing) in meters."""
    return ORIGIN_TWD97_E + x * METERS_PER_UNIT, ORIGIN_TWD97_N - z * METERS_PER_UNIT


def world_xz_to_wgs84(x: float, z: float) -> tuple[float, float]:
    """Convert local world (x, z) to WGS84 (lat, lon) in degrees."""
    e, n = world_xz_to_twd97(x, z)
    return twd97_to_wgs84(e, n)


def meters_to_world(meters: float) -> float:
    return meters / METERS_PER_UNIT
