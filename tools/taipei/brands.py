#!/usr/bin/env python3
"""Zero-dependency Taipei chained-brand canonicalizer, spatial analyzer & JSON exporter.

Reads real OpenStreetMap (ODbL v1.0) POIs from data/taipei/osm/taipei_brands.json,
canonicalizes brand aliases into CHAIN_BRAND_CATALOG, deduplicates same-brand POIs
within 18 m, computes 12-district breakdowns, nearest-neighbor spacing, competitor
co-location, and MRT proximity, and maps each branch to a strictly zero-trademark
3D storefront fascia / fuel canopy prop.

Usage:
  python3 tools/taipei/brands.py --summary --export assets/taipei/brand_locations.json
"""

from __future__ import annotations

import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
import math
import pathlib
import statistics
import sys
from typing import Any

_ROOT = pathlib.Path(__file__).resolve().parents[2]
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.coords import wgs84_to_world_xz
from tools.taipei.districts import DISTRICTS, DistrictInfo

OSM_DIR = _ROOT / "data" / "taipei" / "osm"


@dataclass(frozen=True)
class BrandDef:
    brand_id: str
    display_name: str
    category: str          # convenience, supermarket, drugstore, coffee, tea, fastfood, eatery, bank, post, retail_3c, fuel
    zoning_archetype: str  # matches street_config.json commercial_zoning keys (or "fuel"/"post_library")
    prop: str              # strictly zero-trademark OBJ prop in assets/props/
    sign_rgb: tuple[float, float, float]
    emission: float
    taipei_benchmark: int  # approximate real-world Taipei branch count (0 = unbenchmarked)
    aliases: tuple[str, ...]


# Strictly zero-trademark mapping: real names stay in survey/index data only;
# 3D props use generic Taipei retail color-band & geometric iconography.
CHAIN_BRAND_CATALOG: tuple[BrandDef, ...] = (
    # --- Convenience Stores ---
    BrandDef("seven_eleven", "7-ELEVEN (統一超商)", "convenience", "convenience", "storefront_convenience.obj",
             (0.94, 0.48, 0.10), 1.75, 1530, ("7-eleven", "7-11", "統一超商", "seven-eleven", "7 eleven")),
    BrandDef("familymart", "全家 (FamilyMart)", "convenience", "convenience", "storefront_cvs_bluegreen.obj",
             (0.10, 0.68, 0.88), 1.75, 550, ("全家便利商店", "familymart", "family mart", "全家")),
    BrandDef("hilife", "萊爾富 (Hi-Life)", "convenience", "convenience", "storefront_cvs_redwhite.obj",
             (0.92, 0.18, 0.22), 1.70, 185, ("萊爾富", "hi-life", "hilife")),
    BrandDef("ok_mart", "OK超商 (OK Mart)", "convenience", "convenience", "storefront_cvs_redwhite.obj",
             (0.94, 0.24, 0.18), 1.70, 75, ("ok超商", "ok mart", "ok便利商店")),

    # --- Supermarkets & Hypermarkets ---
    BrandDef("px_mart", "全聯福利中心 (PX Mart)", "supermarket", "supermarket", "storefront_supermarket.obj",
             (0.12, 0.42, 0.88), 1.60, 140, ("全聯福利中心", "px mart", "全聯")),
    BrandDef("simple_mart", "美廉社 (Simple Mart)", "supermarket", "supermarket", "storefront_supermarket.obj",
             (0.16, 0.48, 0.86), 1.55, 90, ("美廉社", "simple mart")),
    BrandDef("carrefour", "家樂福 / 萬家福 / 樂家康", "supermarket", "supermarket", "storefront_supermarket.obj",
             (0.14, 0.44, 0.90), 1.65, 55, ("家樂福超市", "家樂福", "carrefour", "萬家福", "樂家康", "家樂福便利購")),
    BrandDef("costco", "好市多 (Costco)", "supermarket", "supermarket", "storefront_supermarket.obj",
             (0.86, 0.16, 0.18), 1.70, 2, ("好市多", "costco")),

    # --- Drugstores & Pharmacies ---
    BrandDef("watsons", "屈臣氏 (Watsons)", "drugstore", "pharmacy", "storefront_pharmacy.obj",
             (0.08, 0.72, 0.56), 1.65, 110, ("屈臣氏", "watsons")),
    BrandDef("cosmed", "康是美 (COSMED)", "drugstore", "pharmacy", "storefront_drugstore_coral.obj",
             (0.96, 0.36, 0.20), 1.65, 100, ("康是美", "cosmed")),
    BrandDef("poya", "寶雅 (POYA)", "drugstore", "pharmacy", "storefront_drugstore_coral.obj",
             (0.94, 0.26, 0.56), 1.65, 35, ("寶雅", "poya")),
    BrandDef("dashu_pharmacy", "大樹藥局", "drugstore", "pharmacy", "storefront_pharmacy.obj",
             (0.10, 0.74, 0.34), 1.60, 0, ("大樹藥局", "great tree")),
    BrandDef("japan_drug", "日藥本舖 / Tomod's", "drugstore", "pharmacy", "storefront_drugstore_coral.obj",
             (0.90, 0.24, 0.26), 1.60, 0, ("日藥本舖", "tomod's", "tomods", "三友藥妝")),
    BrandDef("ting_pharmacy", "丁丁 / 杏一藥局", "drugstore", "pharmacy", "storefront_pharmacy.obj",
             (0.12, 0.72, 0.38), 1.55, 0, ("丁丁藥局", "杏一", "medfirst", "佑全")),

    # --- Coffee Chains ---
    BrandDef("starbucks", "星巴克 (Starbucks)", "coffee", "cafe", "storefront_cafe_green.obj",
             (0.08, 0.46, 0.26), 1.40, 130, ("星巴克", "starbucks")),
    BrandDef("louisa", "路易莎咖啡 (Louisa)", "coffee", "cafe", "storefront_cafe_amber.obj",
             (0.92, 0.44, 0.14), 1.40, 105, ("路易莎咖啡", "路易莎", "louisa")),
    BrandDef("cama_cafe", "cama café", "coffee", "cafe", "storefront_cafe_amber.obj",
             (0.96, 0.74, 0.12), 1.45, 42, ("cama café", "cama cafe", "cama現烘咖啡專門店")),
    BrandDef("85c", "85度C", "coffee", "cafe", "storefront_cafe_amber.obj",
             (0.86, 0.22, 0.16), 1.50, 0, ("85度c", "85°c", "85c")),
    BrandDef("seattle_coffee", "西雅圖 / 丹堤 / 怡客", "coffee", "cafe", "storefront_cafe_amber.obj",
             (0.88, 0.48, 0.18), 1.35, 0, ("西雅圖極品咖啡", "丹堤咖啡", "怡客咖啡", "dante", "ikari", "barista coffee")),

    # --- Hand-Shaken Tea Chains ---
    BrandDef("50lan", "50嵐", "tea", "cafe", "storefront_tea_shop.obj",
             (0.96, 0.80, 0.10), 1.65, 65, ("50嵐", "50 lan")),
    BrandDef("qingxin", "清心福全", "tea", "cafe", "storefront_tea_shop.obj",
             (0.14, 0.64, 0.34), 1.60, 70, ("清心福全", "chingshin")),
    BrandDef("coco_tea", "CoCo都可", "tea", "cafe", "storefront_tea_shop.obj",
             (0.96, 0.50, 0.10), 1.65, 50, ("coco都可", "coco fresh tea")),
    BrandDef("kebuke", "可不可熟成紅茶", "tea", "cafe", "storefront_tea_shop.obj",
             (0.12, 0.26, 0.52), 1.45, 30, ("可不可熟成紅茶", "可不可", "kebuke")),
    BrandDef("milksha", "迷客夏 (Milksha)", "tea", "cafe", "storefront_tea_shop.obj",
             (0.22, 0.56, 0.32), 1.50, 0, ("迷客夏", "milksha", "milkshop")),
    BrandDef("other_tea", "茶湯會 / 大苑子 / 麻古 / 五桐號 / 得正", "tea", "cafe", "storefront_tea_shop.obj",
             (0.94, 0.72, 0.14), 1.55, 0, ("茶湯會", "大苑子", "麻古茶坊", "comebuy", "五桐號", "得正", "天仁茗茶", "烏弄")),

    # --- Fast Food Chains ---
    BrandDef("mcdonalds", "麥當勞 (McDonald's)", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.96, 0.18, 0.14), 1.75, 95, ("麥當勞", "mcdonald's", "mcdonalds")),
    BrandDef("mos_burger", "摩斯漢堡 (MOS Burger)", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.92, 0.22, 0.16), 1.65, 95, ("摩斯漢堡", "mos burger")),
    BrandDef("kfc", "肯德基 (KFC)", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.88, 0.14, 0.16), 1.70, 28, ("肯德基", "kfc")),
    BrandDef("subway", "Subway", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.14, 0.62, 0.28), 1.60, 0, ("subway", "賽百味")),
    BrandDef("pizza_chain", "必勝客 / 達美樂", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.92, 0.18, 0.16), 1.65, 0, ("必勝客", "pizza hut", "達美樂", "domino's", "dominos")),
    BrandDef("burger_king", "漢堡王 / 頂呱呱 / 胖老爹", "fastfood", "eatery", "storefront_fastfood.obj",
             (0.94, 0.34, 0.12), 1.65, 0, ("漢堡王", "burger king", "頂呱呱", "tkk", "胖老爹美式炸雞", "胖老爹")),

    # --- Chain Eateries & Breakfast ---
    BrandDef("bafang_yunji", "八方雲集", "eatery", "eatery", "storefront_eatery_chain.obj",
             (0.92, 0.24, 0.14), 1.65, 120, ("八方雲集", "bafang")),
    BrandDef("yoshinoya", "吉野家 / すき家 / 爭鮮", "eatery", "eatery", "storefront_eatery_chain.obj",
             (0.94, 0.38, 0.10), 1.60, 0, ("吉野家", "yoshinoya", "すき家", "sukiya", "爭鮮", "sushi express", "大戶屋", "大戸屋")),
    BrandDef("tw_eatery_chain", "三商巧福 / 鬍鬚張 / 四海遊龍 / 梁社漢", "eatery", "eatery", "storefront_eatery_chain.obj",
             (0.90, 0.26, 0.16), 1.60, 0, ("三商巧福", "鬍鬚張", "四海遊龍", "梁社漢排骨", "三媽臭臭鍋", "錢都涮涮鍋", "石二鍋", "溫州大餛飩", "大埔鐵板燒", "永和豆漿")),
    BrandDef("tw_breakfast", "連鎖早餐 (麥味登 / 呷尚寶 / 拉亞 / 美而美)", "eatery", "eatery", "storefront_eatery_chain.obj",
             (0.96, 0.56, 0.14), 1.55, 0, ("麥味登", "呷尚寶", "拉亞漢堡", "瑞麟美而美", "巨林美而美", "早安美芝城", "qburger", "弘爺漢堡", "美而美")),

    # --- Banks & Chunghwa Post ---
    BrandDef("taiwan_banks", "連鎖銀行分行 (華南/富邦/國泰/合庫/中信/一銀等)", "bank", "bank", "storefront_bank_fascia.obj",
             (0.18, 0.36, 0.76), 1.45, 1000, (
                 "華南商業銀行", "台北富邦商業銀行", "國泰世華商業銀行", "合作金庫商業銀行",
                 "永豐商業銀行", "中國信託商業銀行", "第一商業銀行", "彰化商業銀行",
                 "元大商業銀行", "臺灣銀行", "玉山商業銀行", "台新國際商業銀行",
                 "臺灣土地銀行", "臺灣新光商業銀行", "聯邦商業銀行", "板信商業銀行",
                 "兆豐國際商業銀行", "陽信商業銀行", "上海商業儲蓄銀行", "星展銀行",
                 "臺灣中小企業銀行", "安泰商業銀行", "遠東國際商業銀行", "華泰商業銀行",
                 "瑞興商業銀行", "凱基商業銀行", "渣打國際商業銀行", "台北市第五信用合作社",
                 "台灣企銀", "富邦銀行", "國泰世華", "玉山銀行", "台新銀行", "中信銀行",
             )),
    BrandDef("chunghwa_post", "中華郵政 (郵局)", "post", "post_library", "storefront_bank_fascia.obj",
             (0.10, 0.56, 0.28), 1.50, 100, ("中華郵政", "chunghwa post")),

    # --- Telecom, 3C & Chain Retail ---
    BrandDef("telecom_chain", "三大電信 (台灣大哥大 / 遠傳 / 中華電信)", "retail_3c", "retail", "storefront_telecom_3c.obj",
             (0.16, 0.54, 0.96), 1.65, 0, ("中華電信", "台灣大哥大", "遠傳電信", "taiwan mobile", "fareastone", "cht")),
    BrandDef("electronics_3c", "3C連鎖 (燦坤 / 全國電子)", "retail_3c", "retail", "storefront_telecom_3c.obj",
             (0.96, 0.76, 0.08), 1.65, 20, ("燦坤3c", "燦坤", "全國電子", "elifemall")),
    BrandDef("chain_retail", "連鎖零售 (寶島眼鏡 / NET / 蝦皮店到店 / 小北 / 義美)", "retail_3c", "retail", "storefront_telecom_3c.obj",
             (0.22, 0.48, 0.92), 1.55, 0, (
                 "蝦皮店到店", "寶島眼鏡", "小林眼鏡", "net", "義美食品", "小北百貨",
                 "uniqlo", "無印良品", "muji", "大創", "daiso", "誠品", "eslite",
                 "阿瘦皮鞋", "giordano", "mister donut", "樂田麵包屋", "聖德科斯",
             )),

    # --- Fuel Stations ---
    BrandDef("cpc_fuel", "台灣中油 (CPC)", "fuel", "fuel", "fuel_canopy_tw.obj",
             (0.10, 0.38, 0.86), 1.70, 65, ("台灣中油", "中油", "cpc")),
    BrandDef("other_fuel", "台亞 / 全國 / 速邁樂加油站", "fuel", "fuel", "fuel_canopy_tw.obj",
             (0.86, 0.20, 0.18), 1.65, 15, ("台亞", "全國加油站", "formosa", "速邁樂", "smile")),
)

BRAND_BY_ID: dict[str, BrandDef] = {b.brand_id: b for b in CHAIN_BRAND_CATALOG}

# Precompiled alias list (longest first so "家樂福超市" / "全家便利商店" match cleanly)
_ALIAS_LIST: list[tuple[str, BrandDef]] = sorted(
    ((alias.lower(), b) for b in CHAIN_BRAND_CATALOG for alias in b.aliases),
    key=lambda kv: -len(kv[0]),
)


def match_brand_tags(tags: dict[str, Any]) -> BrandDef | None:
    """Match OSM element tags to a canonical BrandDef (checks brand/operator/name)."""
    if tags.get("amenity") in ("bicycle_rental", "parcel_locker", "atm"):
        return None
    candidates = [
        str(tags.get("brand:zh", "")),
        str(tags.get("brand", "")),
        str(tags.get("brand:en", "")),
        str(tags.get("operator", "")),
        str(tags.get("name", "")),
    ]
    for raw in candidates:
        s = raw.strip().lower()
        if not s:
            continue
        for alias, bdef in _ALIAS_LIST:
            if s == alias:
                return bdef
            if len(alias) >= 2 and alias in s:
                # Guard ultra-short latin aliases like "net" or "cht" from matching substrings
                if alias.isascii() and len(alias) <= 4:
                    padded = f" {s} "
                    if any(f"{p}{alias}{q}" in padded for p in (" ", "-", "/") for q in (" ", "-", "/")):
                        return bdef
                else:
                    return bdef
    return None


@dataclass(frozen=True)
class BrandPOI:
    brand_id: str
    category: str
    zoning_archetype: str
    prop: str
    sign_rgb: tuple[float, float, float]
    emission: float
    lat: float
    lon: float
    pos_xz: tuple[float, float]
    district: str
    osm_id: int
    osm_name: str
    is_fuel: bool = False


def _district_for_latlon(lat: float, lon: float) -> str:
    best: DistrictInfo | None = None
    best_d2 = float("inf")
    for d in DISTRICTS:
        s, w, n, e = d.bbox_wgs84
        if s <= lat <= n and w <= lon <= e:
            cl = 0.5 * (s + n)
            co = 0.5 * (w + e)
            d2 = (lat - cl) ** 2 + (lon - co) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best = d
    if best is not None:
        return best.slug
    return "outside"


def load_osm_brands(osm_dir: pathlib.Path = OSM_DIR, dedup_m: float = 18.0) -> list[BrandPOI]:
    """Load and deduplicate real OSM chained-brand POIs across Taipei City."""
    path = osm_dir / "taipei_brands.json"
    if not path.exists():
        return []
    data = json.loads(path.read_text(encoding="utf-8"))
    elems = data.get("elements", [])
    dedup_u = dedup_m / 100.0
    dedup_u2 = dedup_u * dedup_u
    cell = max(0.18, dedup_u)
    seen: dict[tuple[str, int, int], list[tuple[float, float]]] = defaultdict(list)

    out: list[BrandPOI] = []
    for el in elems:
        tags = el.get("tags") or {}
        bdef = match_brand_tags(tags)
        if bdef is None:
            continue
        if "lat" in el and "lon" in el:
            lat, lon = float(el["lat"]), float(el["lon"])
        elif "center" in el:
            lat, lon = float(el["center"]["lat"]), float(el["center"]["lon"])
        else:
            continue
        dist = _district_for_latlon(lat, lon)
        if dist == "outside":
            continue
        wx, wz = wgs84_to_world_xz(lat, lon)
        cx, cz = int(math.floor(wx / cell)), int(math.floor(wz / cell))
        dup = False
        for dx in (-1, 0, 1):
            for dz in (-1, 0, 1):
                for sx, sz in seen.get((bdef.brand_id, cx + dx, cz + dz), ()):
                    if (wx - sx) ** 2 + (wz - sz) ** 2 < dedup_u2:
                        dup = True
                        break
                if dup:
                    break
            if dup:
                break
        if dup:
            continue
        seen[(bdef.brand_id, cx, cz)].append((wx, wz))
        out.append(BrandPOI(
            brand_id=bdef.brand_id,
            category=bdef.category,
            zoning_archetype=bdef.zoning_archetype,
            prop=bdef.prop,
            sign_rgb=bdef.sign_rgb,
            emission=bdef.emission,
            lat=lat,
            lon=lon,
            pos_xz=(wx, wz),
            district=dist,
            osm_id=int(el.get("id", 0)),
            osm_name=str(tags.get("name") or tags.get("brand") or bdef.display_name),
            is_fuel=(bdef.category == "fuel"),
        ))
    return out


def _median_nn_m(pts: list[tuple[float, float]]) -> float | None:
    if len(pts) < 2:
        return None
    dists: list[float] = []
    for i, (ax, az) in enumerate(pts):
        best = float("inf")
        for j, (bx, bz) in enumerate(pts):
            if i == j:
                continue
            d2 = (ax - bx) ** 2 + (az - bz) ** 2
            if d2 < best:
                best = d2
        if best < float("inf"):
            dists.append(math.sqrt(best) * 100.0)
    return round(statistics.median(dists), 1) if dists else None


def _colocation_pct(a_pts: list[tuple[float, float]], b_pts: list[tuple[float, float]], radius_m: float) -> float:
    if not a_pts or not b_pts:
        return 0.0
    r2 = (radius_m / 100.0) ** 2
    hits = 0
    for ax, az in a_pts:
        for bx, bz in b_pts:
            if (ax - bx) ** 2 + (az - bz) ** 2 <= r2:
                hits += 1
                break
    return round(100.0 * hits / len(a_pts), 1)


def analyze_brands(pois: list[BrandPOI], osm_dir: pathlib.Path = OSM_DIR) -> dict[str, Any]:
    by_brand: dict[str, list[BrandPOI]] = defaultdict(list)
    by_cat: Counter[str] = Counter()
    by_dist: dict[str, Counter[str]] = defaultdict(Counter)
    by_prop: Counter[str] = Counter()
    for p in pois:
        by_brand[p.brand_id].append(p)
        by_cat[p.category] += 1
        by_dist[p.district][p.category] += 1
        by_prop[p.prop] += 1

    # Load MRT stations for proximity analysis
    mrt_pts: list[tuple[float, float]] = []
    transit_path = osm_dir / "taipei_transit.json"
    if transit_path.exists():
        td = json.loads(transit_path.read_text(encoding="utf-8"))
        for el in td.get("elements", []):
            tags = el.get("tags") or {}
            if tags.get("station") == "subway" or tags.get("railway") == "station":
                if "lat" in el and "lon" in el:
                    mrt_pts.append(wgs84_to_world_xz(float(el["lat"]), float(el["lon"])))

    brand_rows = []
    for bdef in CHAIN_BRAND_CATALOG:
        lst = by_brand.get(bdef.brand_id, [])
        if not lst:
            continue
        pts = [x.pos_xz for x in lst]
        brand_rows.append({
            "brand_id": bdef.brand_id,
            "name": bdef.display_name,
            "category": bdef.category,
            "prop": bdef.prop,
            "osm_count": len(lst),
            "taipei_benchmark": bdef.taipei_benchmark,
            "coverage_pct": round(100.0 * len(lst) / bdef.taipei_benchmark, 1) if bdef.taipei_benchmark else None,
            "median_nn_m": _median_nn_m(pts),
            "mrt_300m_pct": _colocation_pct(pts, mrt_pts, 300.0) if mrt_pts else None,
        })
    brand_rows.sort(key=lambda r: -r["osm_count"])

    pts_of = lambda bid: [x.pos_xz for x in by_brand.get(bid, [])]
    coloc = {
        "7eleven_near_familymart_100m_pct": _colocation_pct(pts_of("seven_eleven"), pts_of("familymart"), 100.0),
        "familymart_near_7eleven_100m_pct": _colocation_pct(pts_of("familymart"), pts_of("seven_eleven"), 100.0),
        "watsons_near_cosmed_150m_pct": _colocation_pct(pts_of("watsons"), pts_of("cosmed"), 150.0),
        "starbucks_near_louisa_150m_pct": _colocation_pct(pts_of("starbucks"), pts_of("louisa"), 150.0),
        "mcdonalds_near_mos_200m_pct": _colocation_pct(pts_of("mcdonalds"), pts_of("mos_burger"), 200.0),
    }

    dist_table = {}
    for d in DISTRICTS:
        c = by_dist.get(d.slug, Counter())
        dist_table[d.slug] = {"zh_name": d.zh_name, "en_name": d.en_name, "total": sum(c.values()), **dict(c)}

    return {
        "source": "OpenStreetMap Overpass API (ODbL v1.0)",
        "total_mapped_pois": len(pois),
        "categories": dict(by_cat.most_common()),
        "props": dict(by_prop.most_common()),
        "mrt_station_refs": len(mrt_pts),
        "colocation": coloc,
        "brands": brand_rows,
        "districts": dist_table,
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Analyze & export Taipei chained-brand OSM POIs.")
    ap.add_argument("--summary", action="store_true", help="Print summary tables.")
    ap.add_argument("--export", default="", help="Write compact brand_locations.json path.")
    args = ap.parse_args(argv)

    pois = load_osm_brands(OSM_DIR)
    stats = analyze_brands(pois, OSM_DIR)
    if args.summary or not args.export:
        print(f"[brands] Total deduplicated Taipei chain POIs: {stats['total_mapped_pois']} (MRT refs={stats['mrt_station_refs']})")
        print("[brands] Categories:", stats["categories"])
        print("[brands] Props:", stats["props"])
        print("[brands] Co-location:", stats["colocation"])
        print("\nTop brands:")
        for r in stats["brands"]:
            cov = f"{r['coverage_pct']:5.1f}%" if r["coverage_pct"] is not None else "   n/a"
            nn = f"{r['median_nn_m']:6.1f}m" if r["median_nn_m"] is not None else "    n/a"
            mrt = f"{r['mrt_300m_pct']:5.1f}%" if r["mrt_300m_pct"] is not None else "   n/a"
            print(f"  {r['osm_count']:4d} | bench={r['taipei_benchmark']:4d} ({cov}) | nn={nn} | mrt300={mrt} | {r['prop']:28s} | {r['name']}")
        print("\nDistricts:")
        for slug, info in stats["districts"].items():
            print(f"  {slug:12s} {info['zh_name']} : total={info['total']:4d} | cvs={info.get('convenience',0):3d} bank={info.get('bank',0):3d} coffee={info.get('coffee',0):3d} tea={info.get('tea',0):2d} drug={info.get('drugstore',0):2d} ff={info.get('fastfood',0):2d} fuel={info.get('fuel',0):2d}")

    if args.export:
        out_path = pathlib.Path(args.export)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        compact = {
            "meta": stats,
            "locations": [
                {
                    "b": p.brand_id,
                    "c": p.category,
                    "d": p.district,
                    "p": p.prop,
                    "lat": round(p.lat, 6),
                    "lon": round(p.lon, 6),
                    "xz": [round(p.pos_xz[0], 4), round(p.pos_xz[1], 4)],
                    "n": p.osm_name,
                }
                for p in pois
            ],
        }
        out_path.write_text(json.dumps(compact, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
        print(f"[brands] Exported {len(pois)} POIs -> {out_path} ({out_path.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
