#!/usr/bin/env python3
"""Fetch real OpenStreetMap (ODbL v1.0) data for all 12 Taipei City districts via Overpass API.

Zero external dependencies (Python stdlib urllib only). Cached under data/taipei/osm/ (gitignored).

Usage:
  python3 tools/taipei/fetch_open_data.py --districts all --mode summary
  python3 tools/taipei/fetch_open_data.py --districts xinyi,daan --mode full --force
"""

from __future__ import annotations

import argparse
import json
import pathlib
import sys
import time
import urllib.parse
import urllib.request

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.districts import DISTRICT_MAP, DISTRICTS, TAIPEI_CITY_BBOX

OSM_DIR = _ROOT / "data" / "taipei" / "osm"
MIRRORS = (
    "https://overpass-api.de/api/interpreter",
    "https://overpass.kumi.systems/api/interpreter",
    "https://lz4.overpass-api.de/api/interpreter",
)
USER_AGENT = "ray-tracing-taipei-open-data/1.0 (https://github.com/fsps60312/ray-tracing)"


def overpass_query(ql: str, retries: int = 3) -> dict:
    payload = urllib.parse.urlencode({"data": ql}).encode("utf-8")
    last_err: Exception | None = None
    for attempt in range(retries):
        for url in MIRRORS:
            try:
                req = urllib.request.Request(url, data=payload, headers={"User-Agent": USER_AGENT})
                with urllib.request.urlopen(req, timeout=75) as resp:
                    raw = resp.read().decode("utf-8")
                return json.loads(raw)
            except Exception as exc:
                last_err = exc
                print(f"[fetch] WARN {url} attempt {attempt + 1}: {exc}", file=sys.stderr)
                time.sleep(1.5)
        time.sleep(3.0 * (attempt + 1))
    raise RuntimeError(f"All Overpass mirrors failed: {last_err}")


def fetch_district(slug: str, mode: str, force: bool) -> None:
    d = DISTRICT_MAP[slug]
    out_path = OSM_DIR / f"{slug}_{mode}.json"
    if out_path.exists() and not force:
        print(f"[fetch] Cached: {out_path.relative_to(_ROOT)}")
        return

    s, w, n, e = d.bbox_wgs84
    if mode == "summary":
        body = (
            f'way["building"]["height"]({s},{w},{n},{e});'
            f'way["building"]["building:levels"]({s},{w},{n},{e});'
            f'way["building:part"]["height"]({s},{w},{n},{e});'
            f'way["building:part"]["building:levels"]({s},{w},{n},{e});'
        )
    else:
        body = f'way["building"]({s},{w},{n},{e});way["building:part"]({s},{w},{n},{e});'

    ql = f"[out:json][timeout:60];({body});out geom;"
    print(f"[fetch] Downloading {d.en_name} ({d.zh_name}) [{mode}]...")
    data = overpass_query(ql)
    count = len(data.get("elements", []))
    out_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    print(f"[fetch] Saved {out_path.relative_to(_ROOT)} ({count} elements, {out_path.stat().st_size} bytes)")
    time.sleep(1.2)


def fetch_rivers_and_parks(force: bool) -> None:
    s, w, n, e = TAIPEI_CITY_BBOX
    water_path = OSM_DIR / "taipei_water.json"
    if not water_path.exists() or force:
        ql = (
            f"[out:json][timeout:60];("
            f'way["natural"="water"]({s},{w},{n},{e});'
            f'way["water"="river"]({s},{w},{n},{e});'
            f'way["waterway"="riverbank"]({s},{w},{n},{e});'
            f");out geom;"
        )
        print("[fetch] Downloading Taipei rivers & water polygons...")
        data = overpass_query(ql)
        water_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        print(f"[fetch] Saved {water_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements)")
        time.sleep(1.2)

    park_path = OSM_DIR / "taipei_parks.json"
    if not park_path.exists() or force:
        ql = f'[out:json][timeout:60];(way["leisure"="park"]({s},{w},{n},{e}););out geom;'
        print("[fetch] Downloading Taipei parks...")
        data = overpass_query(ql)
        park_path.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
        print(f"[fetch] Saved {park_path.relative_to(_ROOT)} ({len(data.get('elements', []))} elements)")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Fetch real OSM open data for Taipei City (ODbL v1.0).")
    ap.add_argument("--districts", default="all", help="Comma-separated slugs or 'all'.")
    ap.add_argument("--mode", choices=("summary", "full"), default="summary")
    ap.add_argument("--force", action="store_true", help="Re-download even if cached.")
    ap.add_argument("--skip-context", action="store_true", help="Skip rivers & parks.")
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

    if not args.skip_context:
        fetch_rivers_and_parks(args.force)
    for slug in targets:
        fetch_district(slug, args.mode, args.force)

    print(
        "\n[fetch] Done! Optional OGDL v1.0 datasets you can also drop in locally:\n"
        "  - MOI/NLSC 20m Taiwan DTM (.grd/.asc/.xyz) -> data/taipei/dtm/\n"
        "  - data.taipei / data.gov.tw building GeoJSON -> data/taipei/gov/"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
