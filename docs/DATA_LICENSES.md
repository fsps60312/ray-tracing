# Data Licenses & Attribution

This file separates **geographic/open-data licenses** from the repository's source code license so contributors and downstream users remain legally compliant.

---

## Explicitly Prohibited Data Sources

Do **NOT** commit, import, scrape, or trace any of the following:
- **Google Maps / Google Earth** (including Photorealistic 3D Tiles, Street View, screenshots, or RenderDoc rips) — prohibited by Google Maps Platform Terms of Service §3 and Map Tiles API Policies.
- **Taiwan 5 m / 1 m LiDAR DEM (`5公尺/1公尺數值地形模型`)** — classified as restricted government survey data (`管制圖資`) and not licensed for public redistribution.
- **Unverified third-party 3D models** (e.g., proprietary CAD, CC-NC, or "All Rights Reserved" assets).

---

## Permitted Open-Data Sources Used by `tools/taipei/`

### 1. OpenStreetMap — **ODbL v1.0**
* **Used in:** `assets/taipei/` (city-wide 12-district showcase) and local cached downloads in `data/taipei/osm/` (gitignored).
* **Attribution:** **© OpenStreetMap contributors** (<https://www.openstreetmap.org/copyright>).
* **License:** **Open Database License (ODbL) v1.0** (<https://opendatacommons.org/licenses/odbl/1-0/>).
* **Key terms:**
  - Free to use, copy, modify, and redistribute with attribution.
  - Derivative *databases* redistributed publicly must also be licensed under ODbL v1.0 (this does **not** relicense the C++/Python/Web source code of this ray tracer, nor rendered PNG images produced from the model).

### 2. Mapzen / Tilezen Terrarium Terrain Tiles (AWS Registry of Open Data)
* **Used in:** `assets/taipei/terrain.obj`, `assets/taipei/textures/taipei_ground.png`, `assets/taipei/dem_preview.json`, and local cached `z=12` PNG tiles in `data/taipei/dem/` (gitignored).
* **Source:** `https://s3.amazonaws.com/elevation-tiles-prod/terrarium/{z}/{x}/{y}.png` (anonymous AWS S3 public bucket).
* **Attribution:** **Terrain tiles by Mapzen / Tilezen**, over Taiwan derived from public-domain **NASA/USGS SRTM**, **USGS GMTED2010**, and **NOAA ETOPO1**.
* **Key terms:** Free, commercial/open-source redistribution permitted with attribution.

### 3. OpenStreetMap Detailed Road Network — **ODbL v1.0**
* **Used in:** On-the-fly vector ground map (`assets/taipei/taipei_ground.rtg` and embedded inside `taipei_city.rtb`) built from cached `data/taipei/osm/taipei_roads_major.json` + 12 per-district `roads_*.json` (19,344 deduplicated motorways, ramps, arterials, tertiary streets, residential streets & alleys; gitignored).
* **Attribution:** **© OpenStreetMap contributors** (**ODbL v1.0**).

### 4. Taipei City Open Data (`data.taipei`) & Taiwan MOI/NLSC (`data.gov.tw`) — **OGDL v1.0**
* **Used in:**
  - `data/taipei/gov/taipei_addresses.csv` (gitignored, **`1,159,286` rows**, `124.8 MB`, `data.gov.tw` dataset **#155472**, **臺北市政府民政局 — `臺北市門牌位置數值資料`**) — used both to calibrate missing/low OSM building heights from official floor counts (`樓`) and to build the compact `assets/taipei/taipei_places.bin` doorplate index (`66,644` buildings matched).
  - Optional `data/taipei/gov/` building GeoJSON/LOD1 and `data/taipei/dtm/` 20 m grid DTM (`全臺灣20公尺網格數值地形模型DTM資料`).
* **License:** **Open Government Data License, version 1.0 (`政府資料開放授權條款－第1版`)**, compatible with **CC BY 4.0**.
* **Attribution:** Credit the providing agency (e.g., Taipei City Government Department of Civil Affairs / Department of Urban Development / Ministry of the Interior / NLSC) plus dataset name and year.

### 5. OpenStreetMap Civic Places (Churches & Underground / Multi-Storey Parkings) — **ODbL v1.0**
* **Used in:** `data/taipei/osm/taipei_civic_places.json` (gitignored, `1,985` raw elements → `1,734` deduplicated Christian churches, underground parking ramps, and multi-storey parking garages) — drives `civic_church_facade.obj` & `underground_parking_entry.obj` placement, building roof/facade calibration, and `assets/taipei/taipei_places.bin` overlay labels.
* **Attribution:** **© OpenStreetMap contributors** (**ODbL v1.0**).

### 6. Embedded Fonts for Traditional Chinese HUD, Street Signs & Mall Signage
* **Droid Sans Fallback** (`DroidSansFallbackFull.ttf`, subsetted to Taipei glyphs into `src/ui/embedded_cjk_ttf.h` via `tools/build_cjk_font.py`): Copyright © 2006–2010 Google Corp., licensed under **Apache License 2.0**.
* **DejaVu Sans** (`DejaVuSans.ttf`, ASCII & Latin/punctuation subset rescaled to UPEM=256): licensed under the **Bitstream Vera / DejaVu Fonts License** (permissive redistribution permitted).

---

## Taiwan Architectural & Trademark Policy

* **Freedom of Panorama — Taiwan Copyright Act §58 (`著作權法第58條`):** Per TIPO guidance (`智著字第10700027550號`), creating and sharing digital 3D models of building **exteriors** permanently displayed in public outdoor places is permitted fair use (the restriction in §58(1) applies only to physically constructing a copy of the building).
* **Attribution (§64):** Notable landmark designs (e.g., Taipei 101 by C.Y. Lee & Partners) are modeled purely as simplified architectural silhouettes for identification.
* **No trademarks or logos:** All building facades under `assets/taipei/textures/` are strictly **procedural** (zero real brand logos, storefront signage, billboards, or commercial advertisements).
* **Exteriors only:** No private/restricted building interiors and no reproductions of copyrighted outdoor sculptures (§58(4)).
