#!/usr/bin/env python3
"""Fetch real OpenStreetMap (ODbL v1.0) data for all 12 Taipei City districts via Overpass API.

Zero external dependencies (Python stdlib urllib + concurrent.futures). Cached under data/taipei/osm/ (gitignored).
Parallelizes district/road queries politely across Overpass mirrors (per-mirror rate lock) and DEM tiles in parallel.

Usage:
  python3 tools/taipei/fetch_open_data.py --districts all --mode full --workers 3
  python3 tools/taipei/fetch_open_data.py --districts xinyi,daan --mode full --force
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import math
import pathlib
import sys
import threading
import time
import urllib.parse
import urllib.request

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.districts import DISTRICT_MAP, DISTRICTS, TAIPEI_CITY_BBOX

OSM_DIR = _ROOT / "data" / "taipei" / "osm"
GOV_DIR = _ROOT / "data" / "taipei" / "gov"
DEM_DIR = _ROOT / "data" / "taipei" / "dem"
ADDRESS_CSV_URL = (
    "https://data.taipei/api/dataset/b7c8e724-1e98-45ee-a0bd-f3840623ed97/"
    "resource/ce76ca0c-7f94-4935-ab47-1d2a41ca2abb/download"
)
TERRARIUM_URL = "https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png"
DEM_ZOOM = 12
DEM_BBOX = (24.93, 121.43, 25.24, 121.69)
MIRRORS = (
    "https://overpass-api.de/api/interpreter",
    "https://overpass.kumi.systems/api/interpreter",
    "https://lz4.overpass-api.de/api/interpreter",
)
USER_AGENT = "ray-tracing-taipei-open-data/1.0 (https://github.com/fsps60312/ray-tracing)"

_MIRROR_LOCKS = [threading.Lock() for _ in MIRRORS]
_MIRROR_LAST_TS = [0.0 for _ in MIRRORS]
_MIN_MIRROR_GAP_S = 0.85


def overpass_query(ql: str, retries: int = 3, mirror_offset: int = 0) -> dict:
    payload = urllib.parse.urlencode({"data": ql}).encode("utf-8")
    last_err: Exception | None = None
    nm = len(MIRRORS)
    for attempt in range(retries):
        for k in range(nm):
            idx = (mirror_offset + k) % nm
            url = MIRRORS[idx]
            try:
                with _MIRROR_LOCKS[idx]:
                    wait_s = _MIN_MIRROR_GAP_S - (time.monotonic() - _MIRROR_LAST_TS[idx])
                    if wait_s > 0.0:
                        time.sleep(wait_s)
                    req = urllib.request.Request(url, data=payload, headers={"User-Agent": USER_AGENT})
                    with urllib.request.urlopen(req, timeout=90) as resp:
                        raw = resp.read().decode("utf-8")
                    _MIRROR_LAST_TS[idx] = time.monotonic()
                return json.loads(raw)
            except Exception as exc:
                last_err = exc
                print(f"[fetch] WARN {url} attempt {attempt + 1}: {exc}", file=sys.stderr, flush=True)
                time.sleep(1.5)
        time.sleep(2.5 * (attempt + 1))
    raise RuntimeError(f"All Overpass mirrors failed: {last_err}")


def fetch_district(slug: str, mode: str, force: bool, mirror_offset: int = 0) -> str:
    d = DISTRICT_MAP[slug]
    out_path = OSM_DIR / f"{slug}_{mode}.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return slug

    s, w, n, e = d.bbox_wgs84
    if mode == "summary":
        body = (
            f'way["building"]["height"]({s},{w},{n},{e});'
            f'way["building"]["building:levels"]({s},{w},{n},{e});'
            f'way["building:part"]["height"]({s},{w},{n},{e});'
            f'way["building:part"]["building:levels"]({s},{w},{n},{e});'
        )
    else:
        body = (
            f'way["building"]({s},{w},{n},{e});'
            f'way["building:part"]({s},{w},{n},{e});'
            f'relation["building"]({s},{w},{n},{e});'
        )

    ql = f"[out:json][timeout:90];({body});out geom;"
    print(f"[fetch] Downloading {d.en_name} ({d.zh_name}) [{mode}]...", flush=True)
    data = overpass_query(ql, mirror_offset=mirror_offset)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)
    return slug


def fetch_rivers_and_parks(force: bool) -> None:
    s, w, n, e = TAIPEI_CITY_BBOX
    water_path = OSM_DIR / "taipei_water.json"
    if not water_path.exists() or force:
        ql = (
            f"[out:json][timeout:90];("
            f'way["natural"="water"]({s},{w},{n},{e});'
            f'relation["natural"="water"]({s},{w},{n},{e});'
            f'way["water"="river"]({s},{w},{n},{e});'
            f'relation["water"="river"]({s},{w},{n},{e});'
            f'way["waterway"="riverbank"]({s},{w},{n},{e});'
            f'relation["waterway"="riverbank"]({s},{w},{n},{e});'
            f");out geom;"
        )
        print("[fetch] Downloading Taipei rivers & water multipolygons...", flush=True)
        data = overpass_query(ql, mirror_offset=0)
        water_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        print(f"[fetch] Saved {water_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements)", flush=True)

    park_path = OSM_DIR / "taipei_parks.json"
    if not park_path.exists() or force:
        ql = (
            f"[out:json][timeout:90];("
            f'way["leisure"="park"]({s},{w},{n},{e});'
            f'relation["leisure"="park"]({s},{w},{n},{e});'
            f");out geom;"
        )
        print("[fetch] Downloading Taipei parks & riverside park multipolygons...", flush=True)
        data = overpass_query(ql, mirror_offset=1)
        park_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        print(f"[fetch] Saved {park_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements)", flush=True)


def _fetch_district_roads(slug: str, force: bool, mirror_offset: int) -> str:
    d = DISTRICT_MAP[slug]
    out_path = OSM_DIR / f"roads_{slug}.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return slug
    ds, dw, dn, de = d.bbox_wgs84
    ql = (
        f'[out:json][timeout:60];('
        f'way["highway"~"^(residential|unclassified|living_street)$"]({ds},{dw},{dn},{de});'
        f');out geom;'
    )
    print(f"[fetch] Downloading {d.en_name} local streets & alleys...", flush=True)
    data = overpass_query(ql, mirror_offset=mirror_offset)
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements, {out_path.stat().st_size} bytes)", flush=True)
    return slug


def fetch_roads(force: bool, district_slugs: list[str] | None = None, workers: int = 3) -> None:
    s, w, n, e = TAIPEI_CITY_BBOX
    major_path = OSM_DIR / "taipei_roads_major.json"
    if not major_path.exists() or force:
        ql = (
            f'[out:json][timeout:90];('
            f'way["highway"~"^(motorway|motorway_link|trunk|trunk_link|primary|primary_link|secondary|secondary_link|tertiary|tertiary_link)$"]({s},{w},{n},{e});'
            f');out geom;'
        )
        print("[fetch] Downloading Taipei major + tertiary roads...", flush=True)
        data = overpass_query(ql, mirror_offset=0)
        major_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        print(f"[fetch] Saved {major_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements, {major_path.stat().st_size} bytes)", flush=True)
    else:
        print(f"[fetch] Cached: {major_path.relative_to(_ROOT)}", flush=True)

    targets = district_slugs if district_slugs is not None else [d.slug for d in DISTRICTS]
    max_w = max(1, min(workers, len(MIRRORS), len(targets)))
    with ThreadPoolExecutor(max_workers=max_w) as pool:
        futs = [pool.submit(_fetch_district_roads, slug, force, idx % len(MIRRORS)) for idx, slug in enumerate(targets)]
        for fut in as_completed(futs):
            fut.result()


def _fetch_elevated_layer(name: str, ql_body: str, force: bool, mirror_offset: int) -> str:
    out_path = OSM_DIR / f"taipei_{name}.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return name
    ql = f"[out:json][timeout:90];({ql_body});out geom;"
    print(f"[fetch] Downloading Taipei elevated {name}...", flush=True)
    data = overpass_query(ql, mirror_offset=mirror_offset)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)
    return name


def fetch_elevated_structures(force: bool, workers: int = 3) -> None:
    """Download real OSM elevated rail/MRT viaducts, pedestrian skybridges, and river floodwalls."""
    s, w, n, e = TAIPEI_CITY_BBOX
    specs = (
        (
            "elevated_rail",
            (
                f'way["railway"~"^(subway|light_rail|rail|monorail)$"]["bridge"]({s},{w},{n},{e});'
                f'way["railway"~"^(subway|light_rail|rail|monorail)$"]["layer"~"^[1-9]"]({s},{w},{n},{e});'
                f'way["railway"~"^(subway|light_rail|rail|monorail)$"]["location"="overground"]({s},{w},{n},{e});'
            ),
        ),
        (
            "skybridges",
            (
                f'way["highway"~"^(footway|pedestrian|cycleway|path)$"]["bridge"]({s},{w},{n},{e});'
                f'way["highway"~"^(footway|pedestrian|cycleway|path)$"]["layer"~"^[1-9]"]({s},{w},{n},{e});'
            ),
        ),
        (
            "floodwalls",
            (
                f'way["man_made"~"^(dyke|embankment)$"]({s},{w},{n},{e});'
                f'way["barrier"="floodwall"]({s},{w},{n},{e});'
                f'way["barrier"="retaining_wall"]["height"]({s},{w},{n},{e});'
            ),
        ),
    )
    max_w = max(1, min(workers, len(MIRRORS), len(specs)))
    with ThreadPoolExecutor(max_workers=max_w) as pool:
        futs = [pool.submit(_fetch_elevated_layer, name, body, force, idx % len(MIRRORS)) for idx, (name, body) in enumerate(specs)]
        for fut in as_completed(futs):
            fut.result()


def fetch_transit_nodes(force: bool, workers: int = 3) -> None:
    """Download real OSM MRT stations, subway entrances, bus stops, and bus stations."""
    del workers
    out_path = OSM_DIR / "taipei_transit.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    s, w, n, e = TAIPEI_CITY_BBOX
    ql = (
        f"[out:json][timeout:90];("
        f'node["railway"="station"]({s},{w},{n},{e});'
        f'way["railway"="station"]({s},{w},{n},{e});'
        f'node["railway"="subway_entrance"]({s},{w},{n},{e});'
        f'node["highway"="bus_stop"]({s},{w},{n},{e});'
        f'node["amenity"="bus_station"]({s},{w},{n},{e});'
        f'way["amenity"="bus_station"]({s},{w},{n},{e});'
        f'node["public_transport"="platform"]["bus"="yes"]({s},{w},{n},{e});'
        f'way["public_transport"="platform"]["bus"="yes"]({s},{w},{n},{e});'
        f");out center;"
    )
    print("[fetch] Downloading Taipei MRT stations, entrances & bus stops/stations...", flush=True)
    data = overpass_query(ql, mirror_offset=1)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)


def fetch_cycleways(force: bool) -> None:
    """Download real OSM Taipei riverside & urban cycleways."""
    out_path = OSM_DIR / "taipei_cycleways.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    s, w, n, e = TAIPEI_CITY_BBOX
    ql = (
        f"[out:json][timeout:90];("
        f'way["highway"="cycleway"]({s},{w},{n},{e});'
        f'way["bicycle"="designated"]["highway"~"^(path|footway|track)$"]({s},{w},{n},{e});'
        f");out geom;"
    )
    print("[fetch] Downloading Taipei cycleways & riverside bike paths...", flush=True)
    data = overpass_query(ql, mirror_offset=0)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)


def fetch_underpasses(force: bool) -> None:
    """Download real OSM Taipei pedestrian underpasses (人行地下道)."""
    out_path = OSM_DIR / "taipei_underpasses.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    s, w, n, e = TAIPEI_CITY_BBOX
    ql = (
        f"[out:json][timeout:90];("
        f'way["highway"~"^(footway|pedestrian|steps|path)$"]["tunnel"~"^(yes|passage)$"]({s},{w},{n},{e});'
        f'way["highway"~"^(footway|pedestrian|steps)$"]["layer"~"^-1"]({s},{w},{n},{e});'
        f'node["entrance"]["name"~"地下道"]({s},{w},{n},{e});'
        f");out geom;"
    )
    print("[fetch] Downloading Taipei pedestrian underpasses...", flush=True)
    data = overpass_query(ql, mirror_offset=2)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)


def fetch_addresses(force: bool) -> None:
    """Download official Taipei City doorplate coordinates CSV (data.gov.tw #155472, OGDL v1.0)."""
    GOV_DIR.mkdir(parents=True, exist_ok=True)
    out_path = GOV_DIR / "taipei_addresses.csv"
    if out_path.exists() and out_path.stat().st_size > 1_000_000 and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)} ({out_path.stat().st_size} bytes)", flush=True)
        return
    tmp_path = out_path.with_suffix(".csv.tmp")
    print("[fetch] Downloading official Taipei doorplate CSV (data.taipei #155472, OGDL v1.0)...", flush=True)
    t0 = time.monotonic()
    req = urllib.request.Request(ADDRESS_CSV_URL, headers={"User-Agent": USER_AGENT})
    downloaded = 0
    last_log = 0
    with urllib.request.urlopen(req, timeout=180) as resp, tmp_path.open("wb") as f:
        total = int(resp.headers.get("Content-Length") or "0")
        while True:
            chunk = resp.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)
            downloaded += len(chunk)
            if downloaded - last_log >= 20 * (1 << 20):
                last_log = downloaded
                pct = (100.0 * downloaded / total) if total > 0 else 0.0
                print(f"[fetch]   addresses: {downloaded / 1e6:.1f}/{total / 1e6:.1f} MB ({pct:.0f}%)", flush=True)
    if downloaded < 1_000_000:
        tmp_path.unlink(missing_ok=True)
        raise RuntimeError(f"Address CSV too small ({downloaded} bytes)")
    tmp_path.replace(out_path)
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({downloaded} bytes in {time.monotonic() - t0:.1f}s)", flush=True)


def fetch_civic_places(force: bool) -> None:
    """Download real OSM Taipei underground/multi-storey parkings and Christian churches."""
    out_path = OSM_DIR / "taipei_civic_places.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    s, w, n, e = TAIPEI_CITY_BBOX
    ql = (
        f"[out:json][timeout:90];("
        f'node["amenity"="parking_entrance"]({s},{w},{n},{e});'
        f'way["amenity"="parking_entrance"]({s},{w},{n},{e});'
        f'node["amenity"="parking"]["parking"~"^(underground|multi-storey)$"]({s},{w},{n},{e});'
        f'way["amenity"="parking"]["parking"~"^(underground|multi-storey)$"]({s},{w},{n},{e});'
        f'node["amenity"="place_of_worship"]["religion"="christian"]({s},{w},{n},{e});'
        f'way["amenity"="place_of_worship"]["religion"="christian"]({s},{w},{n},{e});'
        f'node["building"~"^(church|cathedral|chapel)$"]({s},{w},{n},{e});'
        f'way["building"~"^(church|cathedral|chapel)$"]({s},{w},{n},{e});'
        f");out center;"
    )
    print("[fetch] Downloading Taipei underground/multi-storey parkings & churches...", flush=True)
    data = overpass_query(ql, mirror_offset=0)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)


def fetch_new_taipei_rim(force: bool) -> None:
    """Download real OSM buildings across visible opposite-riverbank urban strips (Sanchong/Luzhou & Yonghe/Zhonghe)."""
    out_path = OSM_DIR / "new_taipei_rim_full.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    # Sanchong/Luzhou (west of Tamsui River) + Yonghe/Zhonghe (south of Xindian River)
    boxes = (
        (25.015, 121.462, 25.092, 121.506),
        (24.988, 121.498, 25.022, 121.536),
    )
    body = "".join(
        f'way["building"]({s},{w},{n},{e});relation["building"]({s},{w},{n},{e});'
        for s, w, n, e in boxes
    )
    ql = f"[out:json][timeout:120];({body});out geom;"
    print("[fetch] Downloading New Taipei opposite-riverbank building rim (Sanchong/Luzhou + Yonghe/Zhonghe)...", flush=True)
    data = overpass_query(ql, mirror_offset=2)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)", flush=True)


def fetch_brands(force: bool) -> None:
    """Fetch real OSM chained-brand, retail, bank, cafe, fast-food & fuel POIs across Taipei City."""
    out_path = OSM_DIR / "taipei_brands.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}", flush=True)
        return
    s, w, n, e = TAIPEI_CITY_BBOX
    queries = (
        (
            "brand-tagged POIs",
            f'[out:json][timeout:120];(node["brand"]({s},{w},{n},{e});way["brand"]({s},{w},{n},{e}););out center;',
            0,
        ),
        (
            "shop & amenity POIs",
            (
                f"[out:json][timeout:120];("
                f'node["shop"~"^(convenience|supermarket|chemist|cosmetics|department_store|mobile_phone|variety_store|electronics|bakery|tea|coffee|optician|books)$"]({s},{w},{n},{e});'
                f'way["shop"~"^(convenience|supermarket|chemist|cosmetics|department_store|mobile_phone|variety_store|electronics|bakery|tea|coffee|optician|books)$"]({s},{w},{n},{e});'
                f'node["amenity"~"^(fast_food|cafe|bank|pharmacy|post_office|fuel)$"]({s},{w},{n},{e});'
                f'way["amenity"~"^(fast_food|cafe|bank|pharmacy|post_office|fuel)$"]({s},{w},{n},{e});'
                f");out center;"
            ),
            1,
        ),
    )
    merged: dict[tuple[str, int], dict] = {}
    for label, ql, m_off in queries:
        print(f"[fetch] Downloading Taipei {label}...", flush=True)
        data = overpass_query(ql, mirror_offset=m_off)
        elems = data.get("elements", [])
        for el in elems:
            key = (str(el.get("type", "")), int(el.get("id", 0)))
            if key not in merged:
                merged[key] = el
        print(f"[fetch]   got {len(elems)} {label} (merged={len(merged)})", flush=True)
    out = {"version": 0.6, "generator": "ray-tracing/fetch_brands", "elements": list(merged.values())}
    out_path.write_text(json.dumps(out, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({len(merged)} elements, {out_path.stat().st_size} bytes)", flush=True)


def _latlon_to_tile(lat: float, lon: float, z: int) -> tuple[int, int]:
    n = 1 << z
    tx = int((lon + 180.0) / 360.0 * n)
    lat_r = math.radians(lat)
    ty = int((1.0 - math.asinh(math.tan(lat_r)) / math.pi) * 0.5 * n)
    return tx, ty


def _download_dem_tile(tx: int, ty: int, force: bool) -> bool:
    out = DEM_DIR / f"{DEM_ZOOM}_{tx}_{ty}.png"
    if out.exists() and not force:
        return False
    url = TERRARIUM_URL.format(z=DEM_ZOOM, x=tx, y=ty)
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=30) as resp:
        raw = resp.read()
    out.write_bytes(raw)
    return True


def fetch_dem_tiles(force: bool) -> None:
    DEM_DIR.mkdir(parents=True, exist_ok=True)
    s, w, n, e = DEM_BBOX
    tx0, ty0 = _latlon_to_tile(n, w, DEM_ZOOM)
    tx1, ty1 = _latlon_to_tile(s, e, DEM_ZOOM)
    coords = [(tx, ty) for tx in range(tx0, tx1 + 1) for ty in range(ty0, ty1 + 1)]
    fetched = 0
    with ThreadPoolExecutor(max_workers=min(8, len(coords) or 1)) as pool:
        futs = [pool.submit(_download_dem_tile, tx, ty, force) for tx, ty in coords]
        for fut in as_completed(futs):
            if fut.result():
                fetched += 1
    print(f"[fetch] DEM Terrarium z={DEM_ZOOM}: {fetched} downloaded, {len(coords)} total tiles under {DEM_DIR.relative_to(_ROOT)}", flush=True)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Fetch real OSM open data for Taipei City (ODbL v1.0).")
    ap.add_argument("--districts", default="all", help="Comma-separated slugs or 'all'.")
    ap.add_argument("--mode", choices=("summary", "full"), default="summary")
    ap.add_argument("--force", action="store_true", help="Re-download even if cached.")
    ap.add_argument("--skip-context", action="store_true", help="Skip rivers & parks.")
    ap.add_argument("--roads-only", action="store_true", help="Download detailed roads only.")
    ap.add_argument("--elevated-only", action="store_true", help="Download elevated rail, skybridges, and floodwalls only.")
    ap.add_argument("--transit-only", action="store_true", help="Download MRT stations, entrances, and bus stops/stations only.")
    ap.add_argument("--cycleways-only", action="store_true", help="Download Taipei cycleways and riverside bike paths only.")
    ap.add_argument("--underpasses-only", action="store_true", help="Download Taipei pedestrian underpasses only.")
    ap.add_argument("--brands-only", action="store_true", help="Download Taipei chained-brand and commercial POIs only.")
    ap.add_argument("--addresses-only", action="store_true", help="Download official Taipei doorplate coordinates CSV only.")
    ap.add_argument("--places-only", action="store_true", help="Download Taipei underground parkings & churches only.")
    ap.add_argument("--rim-only", action="store_true", help="Download opposite-riverbank New Taipei building rim only.")
    ap.add_argument("--water-parks-only", action="store_true", help="Download river and park multipolygons only.")
    ap.add_argument("--workers", type=int, default=3, help="Concurrent Overpass mirror workers (capped to mirror count).")
    args = ap.parse_args(argv)

    OSM_DIR.mkdir(parents=True, exist_ok=True)
    if args.districts == "all":
        targets = [d.slug for d in DISTRICTS]
    else:
        targets = [s.strip() for s in args.districts.split(",") if s.strip()]
        for s in targets:
            if s not in DISTRICT_MAP:
                print(f"[fetch] Unknown district slug: {s}", file=sys.stderr)
                return 2

    if args.roads_only:
        fetch_roads(args.force, targets, workers=args.workers)
        return 0

    if args.elevated_only:
        fetch_elevated_structures(args.force, workers=args.workers)
        return 0

    if args.transit_only:
        fetch_transit_nodes(args.force, workers=args.workers)
        return 0

    if args.cycleways_only:
        fetch_cycleways(args.force)
        return 0

    if args.underpasses_only:
        fetch_underpasses(args.force)
        return 0

    if args.brands_only:
        fetch_brands(args.force)
        return 0

    if args.addresses_only:
        fetch_addresses(args.force)
        return 0

    if args.places_only:
        fetch_civic_places(args.force)
        return 0

    if args.rim_only:
        fetch_new_taipei_rim(args.force)
        return 0

    if args.water_parks_only:
        fetch_rivers_and_parks(args.force)
        return 0

    if not args.skip_context:
        fetch_rivers_and_parks(args.force)
        fetch_roads(args.force, targets, workers=args.workers)
        fetch_elevated_structures(args.force, workers=args.workers)
        fetch_transit_nodes(args.force, workers=args.workers)
        fetch_cycleways(args.force)
        fetch_underpasses(args.force)
        fetch_brands(args.force)
        fetch_addresses(args.force)
        fetch_civic_places(args.force)
        fetch_new_taipei_rim(args.force)
        fetch_dem_tiles(args.force)

    max_w = max(1, min(args.workers, len(MIRRORS), len(targets)))
    total = len(targets)
    t0 = time.monotonic()
    done = 0
    with ThreadPoolExecutor(max_workers=max_w) as pool:
        futs = [pool.submit(fetch_district, slug, args.mode, args.force, idx % len(MIRRORS)) for idx, slug in enumerate(targets)]
        for fut in as_completed(futs):
            slug = fut.result()
            done += 1
            el = time.monotonic() - t0
            eta = el * (total - done) / done if done > 0 else 0.0
            pct = 100.0 * done / total if total > 0 else 100.0
            print(
                f"[progress] stage=fetch_open_data done={done} total={total} pct={pct:.1f} "
                f"elapsed_s={el:.1f} eta_s={eta:.1f} label=District {slug} ({done}/{total})",
                flush=True,
            )

    print(
        "\n[fetch] Done! Optional OGDL v1.0 datasets you can also drop in locally:\n"
        "  - MOI/NLSC 20m Taiwan DTM (.grd/.asc/.xyz) -> data/taipei/dtm/\n"
        "  - data.taipei / data.gov.tw building GeoJSON -> data/taipei/gov/"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
