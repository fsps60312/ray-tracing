"""Metadata for all 12 administrative districts of Taipei City."""

from __future__ import annotations

from dataclasses import dataclass


@dataclass(frozen=True)
class DistrictInfo:
    slug: str
    en_name: str
    zh_name: str
    bbox_wgs84: tuple[float, float, float, float]  # (south, west, north, east)
    default_height_m: float
    showcase_cap: int  # Max real buildings emitted in --profile showcase


TAIPEI_CITY_BBOX = (24.960, 121.456, 25.212, 121.668)

DISTRICTS: tuple[DistrictInfo, ...] = (
    DistrictInfo("zhongzheng", "Zhongzheng", "中正區", (25.012, 121.503, 25.052, 121.538), 24.0, 160),
    DistrictInfo("datong",     "Datong",     "大同區", (25.048, 121.504, 25.080, 121.525), 20.0, 110),
    DistrictInfo("zhongshan",  "Zhongshan",  "中山區", (25.042, 121.519, 25.095, 121.560), 26.0, 180),
    DistrictInfo("songshan",   "Songshan",   "松山區", (25.041, 121.542, 25.076, 121.584), 26.0, 150),
    DistrictInfo("daan",       "Da'an",      "大安區", (25.008, 121.521, 25.048, 121.561), 28.0, 200),
    DistrictInfo("wanhua",     "Wanhua",     "萬華區", (25.013, 121.484, 25.052, 121.512), 18.0, 120),
    DistrictInfo("xinyi",      "Xinyi",      "信義區", (25.010, 121.552, 25.052, 121.594), 34.0, 220),
    DistrictInfo("shilin",     "Shilin",     "士林區", (25.078, 121.495, 25.178, 121.608), 16.0, 130),
    DistrictInfo("beitou",     "Beitou",     "北投區", (25.098, 121.457, 25.211, 121.568), 16.0, 120),
    DistrictInfo("neihu",      "Neihu",      "內湖區", (25.056, 121.555, 25.132, 121.642), 24.0, 170),
    DistrictInfo("nangang",    "Nangang",    "南港區", (25.012, 121.580, 25.069, 121.667), 24.0, 140),
    DistrictInfo("wenshan",    "Wenshan",    "文山區", (24.960, 121.531, 25.020, 121.617), 18.0, 130),
)

DISTRICT_MAP: dict[str, DistrictInfo] = {d.slug: d for d in DISTRICTS}
