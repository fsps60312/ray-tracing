# Taipei Urban, Traffic, Infrastructure & Commercial Rules Survey

> **Purpose:** Consolidated legal, engineering, and empirical reference for Taiwan / Taipei's official traffic markings, building codes, civil infrastructure standards, statutory civic facility lower bounds, and commercial demand/supply zoning rules — serving as the single design specification for our on-the-fly procedural city generator (`src/io/ground_gen.cpp`, `src/io/proc_mesh.cpp`, `tools/taipei/`).
>
> **Status:** Draft specification for review **before** heavy implementation of civic lower-bound backfill and commercial zoning in `tools/taipei/street_detail.py`.

---

## 1. Traffic & Road Marking Rules

**Primary Sources:**
- 《道路交通標誌標線號誌設置規則》 (MOTC Regulations for Road Traffic Signs, Markings, and Signals)
- 《道路交通安全規則》第111條 (Road Traffic Safety Rules, Art. 111 — no-parking zones)
- 臺北市交通管制工程處 (Taipei City Traffic Engineering Office — setback, green walkways, refuge islands, riverside bikeways)

| Rule / Marking | Official Standard | Generator Mapping | Status |
|---|---|---|---|
| Zebra crosswalk (`枕木紋行人穿越道線`, Art. 185) | `2–8 m` length; **`40 cm`** bar width; **`40–80 cm`** uniform gap; optional green anti-skid `>= 65 BPN` | `bar_hw = 0.20 * ppm`, `1.00 m` pitch (`60 cm` gap) in `src/io/ground_gen.cpp` | Implemented |
| Crosswalk setback (`行穿線退縮`) | **`2–5 m`** from intersection corner | `s0 = apron_m + 1.2 m`, `s1 = apron_m + 5.2 m` (synced with 3D props) | Implemented |
| Stop line (`停止線`, Art. 170) | **`30–40 cm`** white bar, `1–3 m` behind crosswalk | `40 cm` bar at `10.2–10.6 m` past apron (`1.5 m` buffer) | Implemented |
| Scooter waiting box (`機車停等區`, Art. 174-2) | Roads `<= 60 km/h`; **`20 cm`** front/rear bars, **`10–15 cm`** side lines, **`2.5–6.0 m`** depth + scooter icon | `apron_m + 6.7..6.9 m` front, `10.2..10.6 m` rear (`3.5 m` depth), `15 cm` sides + white scooter icon | Implemented |
| Two-stage left-turn hook-turn box (`待轉區`, Art. 191) | Ahead of crosswalk; **`15 cm`** white border; **`>= 50 cm`** gap from crosswalk | `0.60 m` ahead of crosswalk, `15 cm` white border on `hw_m >= 6.0` | Implemented |
| No-lane-change lines (`禁止變換車道線`, Art. 167) | **`10 cm`** solid white (or double white w/ `10 cm` gap) | `18 m` approach lines, `10 cm` solid white | Implemented |
| Pedestrian refuge island (`行人庇護島`) | Recommended if crosswalk `>= 15 m`, required if `>= 25 m`; **`1.5–1.8 m`** wide; `<= 20 cm` curb + hazard chevrons | `1.6 m` wide island + hazard chevrons on `max_c >= 4 && !oneway && hw_m >= 9.0` | Implemented |
| Yellow crisscross box (`黃色網狀線`, Art. 173) | **`20 cm`** outer frame, **`10 cm`** 45° diagonals, `1–5 m` pitch | `20 cm` frame + `10 cm` 45° diagonals (`1.5 m` pitch) at `max_c == 2` | Implemented |
| Red / yellow curbs (`紅黃線`, Art. 168/169 & Art. 111) | **`10 cm`** wide; red mandatory **`10 m`** at intersection corners, **`10 m`** at bus stops, **`5 m`** around fire hydrants (even if unpainted); yellow temp-loading spaced every **`100–150 m`** | `edge_w = max(0.48, 0.055 * ppm)`; `10 m` corner red vs. mid-block yellow (`fine_street_mode && cls in (2,3) && (my_id % 4)==1`, outside `apron_m + 14.5 m`); `PreJunc` `bound_px = apron_m + max_hw_m + 32 m`, curb mask radius `apron_m + 5.5 m` | Curb lines implemented; **5 m hydrant / 10 m bus-stop prop clearances pending** in `street_detail.py` |
| Road edge line (`路面邊線`) | **`15 cm`** solid white | `0.075 * ppm` | Implemented |
| Double-yellow centerline (`分向限制線`) | **`10 cm`** twin lines, **`10 cm`** gap | Twin `10 cm` yellow with `10 cm` gap | Implemented |
| Lane dividers (`車道線`) | **`4 m`** dash / **`6 m`** gap / **`10 cm`** wide | `4 m / 6 m / 10 cm` | Implemented |
| Marked green pedestrian walkway (`標線型人行道`) | **`0.9–1.5 m`** anti-skid green (`>= 65 BPN`) + **`10 cm`** white border | `cls == 1 && half_w_m >= 3.0`: `1.15 m` / `0.90 m` green + `10 cm` white border | Implemented |
| Riverside bikeway widening (`臺北市水利處`) | Widened from `< 2.5 m` to **`4.0 m`** (urban street bike lanes `2.5–4.0 m`) | `hw_class == 8`: riverside `(flags & 8)==0` -> `clamp(w * 0.5, 1.75, 2.4) m`; urban -> `clamp(w * 0.5, 1.25, 2.0) m` | Implemented |
| Dashed yellow centerline (`行車分向線`, Art. 165) | `4 m` dash / `6 m` gap / `10 cm` wide yellow | `!oneway && cls == 2 && half_w_m >= 3.8` (`ground_gen.cpp`) | Implemented |
| Bus stop bay (`公共汽車停靠區`, Art. 177) | `15 m × 3.0 m` white-framed bay (`20 cm` border) + lettering | `fine_street_mode && cls in (3,4) && half_w_m >= 6.5 && len >= 22 m` | Implemented |
| Parallel car & scooter bays (`停車格`, Art. 190) | `2.1 × 5.5 m` car / `1.0 × 2.0 m` scooter, `10 cm` white | `fine_street_mode && cls == 2 && half_w_m >= 5.2 && !near_corner` | Implemented |
| Channelizing V-nose chevrons (`槽化線`, Art. 171) | Yellow tapering V-nose + `15 cm` diagonal chevrons | `6.0 m` V-nose behind refuge islands (`max_c >= 4 && !oneway && hw_m >= 9.0`) | Implemented |
| Speed reduction bars (`減速標線`, Art. 159) | `6 × 10 cm` white transverse bars, `20 cm` gap | `s = apron_m + 31.0 m` on `max_c >= 4 && width_m >= 12.0` | Implemented |
| Visual speed-reduction bars (`視覺化減速標線`, Art. 159-1) | Paired `45°` white optical-narrowing bars | `5` pairs (`s = apron_m + 7.5..15.0 m`) on `max_c == 2` | Implemented |
| Yield triangles (`讓路線`, Art. 172) | Row of inverted `60 × 90 cm` white triangles | `s = apron_m + 11.4 m` on minor arms (`a.cls < jc.max_c`) | Implemented |
| Lane arrows (`指向線`, Art. 188) | `4.5 m` white straight / left / straight+right arrows | `s = apron_m + 15.0 m` on `max_c >= 3` approaches | Implemented |
| `慢` stencil (Art. 163) & `禁行機車` (Art. 178) | White `慢` / yellow `禁行機車` elongated stencils | `慢` at `apron_m + 4.5 m` (`max_c==2`) & `26.5 m`; `禁行機車` at `21.5 m` on fast inner lanes | Implemented |

### 1.2 Statutory Road Signs (`標誌` — 4 MOTC Categories, 11 Reusable Props)

| Category | Prop (`assets/props/`) | Shape & Color | Placement Rule (`street_detail.py`) |
|---|---|---|---|
| **Regulatory (`禁制`)** | `sign_stop_tw.obj` (`停車再開`) | Red octagon, white border | Minor arms (`cls < max_arm_cls`) entering major junctions |
| **Regulatory (`禁制`)** | `sign_yield_tw.obj` (`讓路`) | Inverted red/white triangle | Minor arms (`cls < max_arm_cls`, alternating w/ Stop) |
| **Regulatory (`禁制`)** | `sign_speed_50_tw.obj` (`速限 50`) | White circle, red ring, `"50"` | Arterial corridors (`cls >= 3`, `sign_step`) |
| **Regulatory (`禁制`)** | `sign_no_entry_tw.obj` (`禁止進入`) | Solid red circle, white bar | Oneway intersection arms |
| **Regulatory (`禁制`)** | `sign_oneway_tw.obj` (`單行道`) | Blue rectangle, white arrow | Oneway arms & corridors |
| **Regulatory (`禁制`)** | `sign_no_parking_tw.obj` (`禁止臨時停車`) | Blue circle, red ring & X | `cls >= 2` sidewalks (`sign_step`) |
| **Regulatory (`禁制`)** | `sign_hook_turn_tw.obj` (`兩段左轉`) | Blue circle, white 90° L-turn | Wide `cls >= 3` (`hw >= 6 m`) crosswalk entries |
| **Warning (`警告`)** | `sign_warn_ped_tw.obj` (`注意行人/當心兒童`) | Upright red/white triangle + yellow plate | `4.5 m` beside every `civic_school_gate.obj` |
| **Warning (`警告`)** | `sign_warn_signal_tw.obj` (`注意號誌`) | Upright red/white triangle, R/Y/G dots | `cls >= 3` arterial approaches (`sign_step`) |
| **Guide (`指示`)** | `sign_guide_crossing_tw.obj` (`行人穿越道`) | Blue square, white triangle, zebra | `cls >= 3` crosswalk entries |
| **Auxiliary (`輔助`)** | `sign_chevron_hazard_tw.obj` (`障礙物標誌`) | `1.4 m` yellow/black chevron post | Divided arterial refuge-island noses (`cls >= 4 && !oneway && hw >= 9 m`) |

---

## 2. Building & Architectural Rules

**Primary Sources:**
- 《建築技術規則》 (Building Technical Regulations — Art. 38, Art. 243)
- 《臺北市建築管理自治條例》第7條 (Taipei Building Management Ordinance, Art. 7 — `騎樓` arcade)
- 《臺北市建築物樓層高度及夾層挑空設計管理規則》 (Taipei Floor Height & Mezzanine Design Rules)

| Element | Official Standard | Generator Mapping (`src/io/proc_mesh.cpp`) | Status |
|---|---|---|---|
| Ground-floor arcade (`騎樓`, Art. 7) | **`>= 3.64 m`** net width (`>= 3.52 m` wall setback, `>= 2.5 m` clear between columns, columns `15 cm` back), **`>= 3.33 m`** clear headroom, `10–20 cm` curb rise, `1/40` slope | `4.05 m` belt cornice clearing `3.85 m` arcade fascia | Implemented |
| Rooftop parapet (`女兒牆`, Art. 38) | **`1.1–1.5 m`** (`< 10F`), **`1.2–1.5 m`** (`>= 10F`); exempt from building height up to `1.5 m` | `1.15 m` (`< 10F`), `1.35 m` (`>= 10F`) + `26 cm` inward concrete coping cap | Implemented |
| High-rise refuge / mechanical floor (Art. 243) | Required on high-rises (`>= 16F / 48 m`) | `0.75 m` tall mid-tower spandrel band at `0.55 * h` for `>= 16F / 48 m` | Implemented |
| Floor-to-floor height reference | `3.6 m` base non-residential (`<= 80 m²` units); up to `4.6 m` (1F) / `4.0 m` (upper) with central MEP & `>= 60 cm` beams | Reference baseline for future floor-band variations | Documented |

---

## 3. Civil Infrastructure Rules

**Primary Sources:**
- 《公路橋梁設計規範》 (Highway Bridge Design Specifications)
- 《市區道路及附屬工程設計規範》 (Urban Road & Auxiliary Engineering Design Standards)
- 臺北捷運局高架設計準則 (TRTS Elevated Guideway & Station Design Guidelines)
- 經濟部水利署 & 臺北市水利處 (Water Resources Agency / Taipei Hydraulic Engineering Office)
- 臺北市路燈設置標準 (Taipei Streetlight Spacing Standards)
- 《各類場所消防安全設備設置標準》 (Fire Safety Equipment Installation Standards)

| Infrastructure | Official Standard | Generator Mapping | Status |
|---|---|---|---|
| Expressway viaduct (`BoxDeck`) | `>= 70 cm` (`85–100 cm` urban) crash parapet; `2–5 m` acoustic barriers with steel coping, anti-glare & bird-strike considerations; `100-yr` design life | `>= 0.85 m` crash parapet + steel barrier coping rails (`proc_mesh.cpp`) | Implemented |
| Elevated MRT trough (`UGuideway`) | `>= 1.2 m` (`2–3 m` enclosed sections) acoustic trough walls + crest coping + emergency walkway | `>= 1.20 m` acoustic walls + metallic crest strips + `0.90 m` central evacuation walkway | Implemented |
| MRT elevated station (`ProcStationDesc`) | **`>= 5.1 m`** under-concourse road clearance; `20–22 m` side/island platform width (`8.6 m` stacked); **`1.45 m`** half-height glass platform screen doors (`半高式月台門`) | LOD 0 & 1: `>= 5.1 m` clearance, `1.15 m` pier collars, `1.45 m` glass PSDs | Implemented |
| Viaduct piers (`ProcPillarDesc`) | Anti-collision collars at street level + elastomeric seismic bearings | `2.5 m` embed accounted for: `collar_y1 = min(-0.020, shaft_bot + 0.0365)` (`1.15 m` visible) + twin dark elastomeric bearings | Implemented |
| Pedestrian skybridge (`Skybridge`) | `110–140 cm` balustrades (`<= 15 cm` spacing below `70 cm`, `<= 20 cm` above; `>= 1.4 m` bike bridges), `>= 5 cm` kickplates (`防護緣`), `>= 2.1 m` headroom | `12 cm` kickplates, `>= 2.40 m` covered headroom, `>= 1.15 m` open balustrades | Implemented |
| Sidewalk (`Sidewalk`) | `>= 1.5 m` net width, `<= 15 cm` curb (`<= 20 cm` traffic-guiding), `0.5–2.0%` cross-slope, `1:12` (`8.33%`) barrier-free curb ramps (`>= 1.2 m` wide) | `1.5%` drainage cross-slope toward road gutter (`proc_mesh.cpp`) | Cross-slope implemented; curb ramps noted for future pass |
| Floodwalls & medians (`Wall`) | `Q200` protection + **`>= 1.5 m`** freeboard (crest `>= Q500`), `>= 3 m` maintenance top width; medians `<= 20 cm` near-vertical curb | `+8 cm` floodwall crown coping (`wh >= 0.015`); `>= 0.20 m` median curb (`0.88 * w` top) | Implemented |
| Streetlights (`臺北市路燈設置標準`) | **`3.0–4.5 × H`** (`22.2–33.3 m` for `7.4 m` poles) | `lamp_spacing_m.full`: `36.0 -> 32.0 m` (`street_config.json`) | Config updated; rebuild pending |
| Outdoor fire hydrants | `<= 40 m` from building envelope / `<= 90 m` arterial spacing; `5 m` Art. 111 no-parking zone | `hydrant_spacing_m`: `showcase = 140.0 m`, `full = 90.0 m` (`street_config.json`) | Config updated; placement + 5 m clearance pending |

---

## 4. Statutory Lower-Bound Civic Facility Coverage

**Primary Sources:**
- 《都市計畫定期通盤檢討實施辦法》 (Regulations for Periodic Comprehensive Review of Urban Plans — Art. 17, Art. 21)
- 臺北市「一國中學區一日照」政策 (Taipei "One Day-Care Center per Junior-High Catchment" Policy)
- 《圖書館設立及營運標準》 (Library Establishment and Operation Standards)

### 4.1 Real Civic Amenity Counts in Cached `data/taipei/osm/*_full.json`

| OSM Tag Group | Cached Count | Coverage Assessment |
|---|---|---|
| `building=school` / `university` / `college` / `kindergarten` | `3,245` / `1,227` / `160` / `65` *(+ `amenity=kindergarten: 16`, `university: 2`, `college: 2`)* | Strong OSM coverage |
| `building=public` / `building=civic` | `371` / `16` | Moderate |
| `building=hospital` / `amenity=hospital` / `healthcare=hospital` | `311` / `22` / `22` | Strong hospital polygons; sparse clinics (`amenity=clinic: 20`, `healthcare=clinic: 14`, `building=clinic: 2`) |
| `amenity=police` / `building=police` | `101` / `1` | Good station coverage |
| `amenity=library` / `building=library` | `92` / `1` | Good |
| `amenity=community_centre` | `87` | Good |
| `amenity=marketplace` / `building=marketplace` | `83` / `2` | Good |
| `amenity=fire_station` / `building=fire_station` | `67` / `35` | Good |
| `amenity=post_office` | `43` | Moderate |
| `amenity=social_facility` / `social_facility=nursing_home` / `healthcare=nursing_home` | `21` / `8` / `2` | **Severely under-tagged** vs. `一國中學區一日照` — primary justification for statutory lower-bound backfill |
| Parks (`taipei_parks.json`) | `1,584` polygons | Already loaded directly |

### 4.2 Statutory Coverage Standards & Proposed `civic_lower_bounds`

| Civic Role | Statutory Basis / Target | `service_radius_m` | `min_cell_buildings` | `dedup_m` | Reusable 3D Prop |
|---|---|---|---|---|---|
| `school` | Elementary (`文小`): `~600 m` radius, `>= 2.0 ha` *(Junior high `文中`: `~1,500 m`, `>= 2.5 ha`)* | `600.0` | `20` | `140.0` | `civic_school_gate.obj` |
| `elder_care` | `一國中學區一日照`: `>= 1` day-care center per junior-high catchment | `1500.0` | `15` | `180.0` | `civic_elder_care_canopy.obj` |
| `police` | `派出所`: `1–2 km` (`500–800 m` dense core) | `1200.0` | `18` | `180.0` | `civic_police_totem.obj` |
| `fire_station` | `消防分隊`: `3–5 km` driving radius | `2400.0` | `25` | `240.0` | `civic_fire_bay.obj` |
| `hospital` | Hospital / clinic: `500–1,000 m` primary accessibility | `900.0` | `16` | `160.0` | `civic_hospital_sign.obj` |
| `post_library` | Public library / post / market: `2–3 km` (`>= 1` per district) | `1500.0` | `18` | `180.0` | `postbox_taipei.obj` *(reused)* |
| Parks *(reference)* | Art. 17/21: neighborhood `>= 0.5 ha`, community `>= 4 ha` (`>= 100k` pop), playground `>= 0.1 ha`, `>= 10%` on new developments `>= 1 ha`, non-decreasing total area | — | — | — | Already rendered via `taipei_parks.json` |

*Additional prop created for hospitals/fire stations:* `civic_ambulance_taipei.obj`.

### 4.3 Two-Pass Placement Rationale (Planned for `street_detail.py`)
1. **Pass 1 (Real OSM Civic Ground Truth):** Place civic signage/props at buildings tagged with `civic_role` (parsed via `classify_civic_role(tags)` in `tools/taipei/loaders.py`), deduplicated by `dedup_m`.
2. **Pass 2 (Statutory Lower-Bound Backfill):** Divide the city into cells of size `service_radius_m`. For any dense cell (`>= min_cell_buildings`) lacking that `civic_role` (notably `elder_care`, sparse `post_library`, and under-tagged clinics), promote the most suitable eligible frontage building to satisfy the statutory minimum without inventing fake polygons.

---

## 5. Commercial Demand/Supply, Frequencies & Spatial Zoning

**Primary Sources:**
- 臺北市商業處 (Taipei City Office of Commerce)
- 財政部稅籍統計 (Ministry of Finance Tax Registration Statistics)
- 未來流通研究所 (Mirai Business Research Institute — Taiwan retail/convenience density)
- 《臺北市土地使用分區管制自治條例》 & 《附條件允許使用核准標準》 (Taipei Land Use Zoning Control Ordinance & Conditional Use Approval Standards)

### 5.1 Macro Context (Taipei City)
- **`~245,000`** registered businesses (`~180,000` companies + `~60,000+` commercial registrations).
- **`> 42,000`** retail outlets.
- **`~23,800`** food & beverage (F&B) establishments (`~13%` of Taiwan's national total; `18.9%` operating `>= 20` years).
- **Convenience stores:** `~7 per 10,000` residents nationally (higher in Taipei; market share approx. **7-Eleven `~47%`**, **FamilyMart `~30%`**).

### 5.2 Core–Periphery Geography
- **High-density CBD:** Da'an (`大安`), Zhongshan (`中山`), Xinyi (`信義`), Zhongzheng (`中正`) — highest concentration of banks, corporate cafes, eateries, and flagship retail.
- **Dense neighborhood mixed-use:** Songshan (`松山`), Neihu (`內湖`), Shilin (`士林`), Wanhua (`萬華`) — balanced convenience, pharmacies, neighborhood dining, and scooter service.
- **Residential / educational outer ring:** Wenshan (`文山`), Beitou (`北投`), Nangang (`南港`) — lower density, higher relative weight on schools/cram schools, supermarkets, and local eateries.

### 5.3 Statutory Exclusions & Buffers
- **Gas stations:** prohibited in residential zones (`R1–R3`); require arterial road-width minimums (`12–30 m` for large/hazardous uses).
- **School / kindergarten buffer:** **`>= 100 m`** separation between schools/kindergartens and gas stations, hospitals, or nuisance auto/scooter repair facilities.
- **Arterial access:** large-format retail, banks, and hazardous/nuisance uses favor wider collector/arterial roads (`12–30 m`).

### 5.4 Proposed 9-Archetype Storefront Distribution (`Σ = 100%`)

| Archetype | Target Share | `min_spacing_m` | Road Width (`min`–`max` m) | Building Height (`min`–`max` m) | `min_area_m2` | Prefer | Avoid | `sign_rgb` | Storefront Prop |
|---|---:|---:|---|---|---|---|---|---|---|
| `eatery` | **36%** | `18` | `6`–`24` | `6`–`45` | `40` | Near transit, offices, schools, dense mixed-use | Isolated industrial edges | Warm red/amber | Existing fascia / awning signs |
| `cafe` | **15%** | `30` | `6`–`24` | `6`–`60` | `35` | CBD, transit nodes, parks, universities | Auto/scooter repair clusters | Cream / dark espresso | Existing fascia / awning signs |
| `convenience` | **11%** | `85` | `6`–`30` | `6`–`55` | `55` | Corner lots, arterial/collector junctions, transit, dense housing | Immediate twin competitor (`< 85 m`) | Tri-stripe orange/green/red | **`storefront_convenience.obj`** *(planned)* |
| `pharmacy` | **9%** | `90` | `8`–`28` | `6`–`45` | `45` | Near `hospital` / clinics, elder care, dense residential | Gas stations, nuisance industry | Cross green / white | **`storefront_pharmacy.obj`** *(planned)* |
| `education` | **7%** | `75` | `6`–`24` | `9`–`50` | `60` | Near `school` / MRT nodes (cram schools, tutoring) | Auto/scooter repair, gas stations | Blue / bright yellow | Existing fascia / awning signs |
| `bank` | **6%** | `140` | `12`–`36` | `18`–`120` | `140` | High-density CBD, major intersections, tall office towers | Narrow alleys (`< 12 m`), residential interior | Corporate navy / gold | **`storefront_bank_fascia.obj`** *(planned)* |
| `retail` | **6%** | `28` | `8`–`30` | `6`–`55` | `50` | CBD, shopping corridors, pedestrian walkways | Industrial / floodwall fringe | Mixed accent palette | Existing fascia / awning signs |
| `supermarket` | **5%** | `220` | `10`–`32` | `9`–`60` | `200` | Larger floorplates in residential & mixed-use hubs | Tiny shophouses, narrow alleys | Fresh green / red | Existing fascia / awning signs |
| `scooter_svc` | **5%** | `110` | `8`–`24` | `6`–`28` | `45` | Mid-ring mixed-use, arterial edges, commuter corridors | **`>= 100 m` from `school`**, CBD flagship cores | Blue / yellow utility | Existing fascia / awning signs |

> **Note:** Target shares sum to `36 + 15 + 11 + 9 + 7 + 6 + 6 + 5 + 5 = 100%`. Exact RGB tuples, `prefer`/`avoid` radii, and affinity multipliers will be stored declaratively in `tools/taipei/street_config.json` under `commercial_zoning`.

### 5.5 Proposed O(1) Per-Building Zoning Scorer
For each eligible ground-floor frontage building, evaluate each archetype `a` using only local spatial-grid lookups and running city-wide quota counts:

```text
score(a) = weight(a)
         × affinity_mult(a, nearby_roles, road_w, bldg_h, area_m2)
         × clamp(0.35, 2.5, (target_share(a) + 0.01) / (actual_share(a) + 0.01))
```

- **Hard exclusions** (e.g., `scooter_svc` within `100 m` of `school`, `min_spacing_m` violation, or road-width/floor-area bounds) set `score(a) = 0`.
- **Quota self-balancing** keeps realized city-wide frequencies close to empirical Taipei shares regardless of local map crop (`showcase` vs. `full`).
- **Determinism:** Ties break deterministically via building ID hash (zero randomness, zero hardcoded coordinates).

---

## 6. Current Working-Tree Status & Implementation Roadmap

### Completed & Verified (`make test` passed before Step 1–3 civic edits)
- [x] `src/io/ground_gen.cpp` — MOTC Art. 167/168/169/170/173/174-2/185/191 markings, crosswalk setback, Taipei refuge islands, green marked walkways, `10 m` corner red vs. mid-block yellow loading curbs, riverside `4.0 m` bikeway widening.
- [x] `src/io/proc_mesh.cpp` — Art. 38 parapet + coping cap, Art. 7 `4.05 m` belt cornice, Art. 243 high-rise mid-tower band, `BoxDeck` crash parapet & acoustic coping, `UGuideway` acoustic trough & evacuation walkway, `Skybridge` kickplates/headroom/balustrades, `Wall` median curb & floodwall coping, `Sidewalk` `1.5%` cross-slope, viaduct pier `1.15 m` anti-collision collars + elastomeric bearings, MRT station `5.1 m` clearance & `1.45 m` half-height glass PSDs.
- [x] `assets/taipei/taipei_city.rtb` — Repacked to match updated `proc_mesh.cpp` triangle counts (`590,972 tri`, `414,438 bvh`, `9,115 inst`, `19.60 MB`).

### Realized Build & Distribution Stats (`v0.36.0`)
- **`showcase` (`assets/taipei/taipei_city.rtb`):** `86` reusable OBJ units (`16,984` unique tris), `57` elevated MRT stations (line-colored), `mrt_exits(vault=34,box=47,open=191,elevator=16)`, `overpass_stairs=811`, `underpasses=349`, `road_signs=2,153`, `54,614` TLAS/BLAS instances (`0` flat ground 3D props), `595,437` packed tris, **`19.67 MB`** compressed (`street_detail=9.42 s`, `total=53.52 s`).
- **`full` (`build/taipei/taipei_city.rtp` → synced to `assets/taipei/taipei_city.rtp`):** `125,958` buildings, `13,811` sweeps, `18,718` pillars, `57` line-colored elevated MRT stations, `mrt_exits(vault=28,box=30,open=146,elevator=12)`, `overpass_stairs=1,121`, `underpasses=293`, `road_signs=6,133`, **`333,721`** prop instances (`0` flat ground 3D props), **`14.89 MB`** compressed (`street_detail=52.66 s`, `total=169.63 s`).
- **Civic (`full`):** `police` (`84` real + `85` backfill → `122` props), `fire_station` (`62+24 → 51`), `hospital` (`310+141 → 196`), `school` (`4,016+87 → 521`), `elder_care` (`77+51 → 87`), `post_library` (`427+38 → 154`).
- **Commercial (`full`, `n=17,782`):** `eatery` `54.1%` (`9,627`), `cafe` `22.3%` (`3,964`), `convenience` `8.5%` (`1,511`), `education` `4.5%` (`795`), `pharmacy` `4.1%` (`735`), `retail` `2.3%` (`402`), `scooter_svc` `1.6%` (`276`), `bank` `1.5%` (`261`), `supermarket` `1.2%` (`211`).
- **Texture-First Ground Policy:** Flat ground markings (`lane_arrow`, `tactile_tile`, `zebra_stripe`), curbside storm-drain grates (`側溝水溝蓋`, every `28 m` + crosswalk flanks), and circular manhole covers (`人孔蓋`, every `44 m` + junction arms) live exclusively in `src/io/ground_gen.cpp` (`RTG1` `fine_street_mode`).
- **Transit & Pedestrian Exits:** Real OSM `taipei_underpasses.json` (`661` raw elements → `544` filtered portals) + `457` `subway_entrance` nodes across 4 exit styles (curved vault, cantilevered box, open granite stair, accessible glass elevator) + `overpass_stair_tower.obj` grounding free `layer=1` skybridge ends.

### Implemented & Rebuilt
- [x] `src/io/ground_gen.cpp` — Complete MOTC road markings (Art. 159/159-1/163/165/167/168/169/170/171/172/173/174-2/177/178/185/188/190/191, crosswalk setback, refuge islands, green marked walkways, `4.0 m` riverside bikeways).
- [x] `tools/taipei/prop_library.py` — Added 6 civic/commercial/sign materials and 25 new zero-trademark props (`81` total reusable OBJ units, `15,378` unique tris): 6 civic, 3 commercial, 11 MOTC road signs, 5 street-photo causal props.
- [x] `tools/taipei/loaders.py` — Added `civic_role: str = ""` to `BuildingFootprint` and `classify_civic_role(tags)`.
- [x] `tools/taipei/street_config.json` — Bumped to `version: 5`; updated `lamp_spacing_m.full` (`32.0 m`), added `hydrant_spacing_m`, `civic_lower_bounds`, `commercial_zoning`, and `drive_spawn_clearances`.
- [x] `tools/taipei/street_detail.py` — Art. 111 `5 m` hydrant & `10 m` bus-stop `no_park_zones`, dedicated `hydrant_step` loop, hoisted `corridor_grid`, 2-pass civic placement/backfill (`2f`), O(1) commercial zoning scorer (`2e`, `0.0370` proud fascia offset, `sy >= by0 + 0.044`), systematic 11-sign & 5-prop causal placement, and Drive Mode launch corridor clearance (`VEHICLES_IN_CORRIDOR=0`).
- [x] `tools/sample_taipei_view.py` + `make sample-taipei-view` — Zero-dep random unobstructed viewpoint sampler (`RTG1` + `districts/*.scene` LOS culling, deterministic `--seed`, stratified modes, `samples.json`).
- [x] Rebuilt `make taipei-showcase` (`19.63 MB`) and `make taipei-full` (`15.06 MB`, synced to `assets/taipei/taipei_city.rtp`).
- [x] GPU verification renders (`2` random `64 SPP` samples + `6` `official` `128 SPP` views, `460–735 KB` each, zero TDR/z-fighting) & visual inspection.
- [x] Run full `make check` + `node tools/bench_web.mjs` (final run below), bump & tag `v0.35.0`.

---

## 7. Additional Recommended Open-Data & Policy Sources

All sources below are public statutes, standards, or **OGDL v1.0** (`政府資料開放授權條款－第1版`, compatible with CC BY 4.0) datasets — strictly complying with [DATA_LICENSES.md](DATA_LICENSES.md) (no Google Maps/Earth data, no restricted 5 m/1 m LiDAR DEM, no trademarks).

| Category | Recommended Source / Dataset | What It Unlocks in Procedural Generation |
|---|---|---|
| **Land-Use Zoning Polygons** | Taipei City Urban Development Bureau (`臺北市都市計畫使用分區圖`, `data.taipei`, OGDL v1.0) | Replace heuristic CBD rings with exact `R1–R4`, `C1–C4`, `I`, and public-facility (`機關/學校/公園`) polygons for legal placement & building massing. |
| **Building Usage Permits & Age / Material** | Taipei Construction Management Office (`建築物使用執照`, `data.taipei`, OGDL v1.0) | Ground-truth building year, structural material (RC / brick / steel curtain wall), `建蔽率` / `容積率`, and exact commercial vs. residential use per parcel. |
| **Street Tree Species GIS (`90,000+` trees)** | Taipei Parks & Street Lights Office (`臺北市行道樹資料`, `data.taipei`, OGDL v1.0) | Exact species (Ficus/banyan, camphor, royal palm, blackboard tree), DBH, crown height, and coordinates instead of hashed arterial spacing. |
| **Streetlights, Hydrants & YouBike GIS** | Taipei Public Works / Fire Dept. + TDX (`data.taipei`, `tdx.transportdata.tw`, OGDL v1.0) | Exact real-world streetlight poles, fire hydrant coordinates (for exact `5 m` Art. 111 red curb masks), and live/static YouBike 2.0 station capacities. |
| **MRT Ridership & 250 m Demographic Grid** | TRTC Monthly Ridership (`data.taipei`) + MOI SEGIS `250 m` Population Grid (`segis.moi.gov.tw`, OGDL v1.0) | Replace uniform building-count density with real foot-traffic weights for storefronts, cafes, convenience stores, and statutory `一國中學區一日照` / school demand cells. |
| **Business / Tax Industry Code Registry** | Ministry of Finance (`財政部全國營業(稅籍)登記資料集`, `data.gov.tw`, OGDL v1.0) | Real district-level industry code counts (F&B `56`, retail `47`, pharmacy `4751`, bank `641`, auto/scooter repair `951`) to calibrate `commercial_zoning` shares per district instead of city-wide constants. |
| **Taiwan Accessible Design Code** | MOI 《建築物無障礙設施設計規範》 | Exact `1:12` (`8.33%`) curb ramps (`>= 1.2 m` wide), tactile guideway paths (`導盲磚`), accessible parking stall dimensions, and dual-height handrails (`0.65 m` / `0.85 m`). |
| **Advertising Signage Ordinance** | 《臺北市廣告物管理自治條例》 | Maximum projecting sign protrusion (`<= 1.5 m`), minimum sidewalk clearance (`>= 3.0 m` over pedestrian path, `>= 4.6 m` over carriageway), and vertical fascia height caps. |
| **Urban Design Review Rules** | 《臺北市都市設計及土地使用開發許可審議規則》 | Setback plazas (`退縮開放空間`), tower-on-podium massing, rooftop greenery ratios, and skybridge pedestrian linkage criteria in Xinyi / Nangang / Dazhi. |
| **Cultural Heritage Registry** | Bureau of Cultural Heritage (`文化部國家文化資產網`, OGDL v1.0) | Protect designated historic sites & Dadaocheng/Bopiliao heritage districts from modern glass curtain-wall/neon overrides and preserve low-rise brick/arcade character. |
| **Official 3D Buildings (LOD1/LOD2)** | Taipei City 3D Building Models (`data.taipei`, OGDL v1.0) | Cross-check missing OSM building heights, podium steps, and rooftop shapes across all 12 districts. |
| **Microclimate & Solar Reference** | Central Weather Administration (`中央氣象署開放資料`, OGDL v1.0) | Realistic sun angles, seasonal haze/PM2.5 turbidity, prevailing river-valley wind corridors, and wet-asphalt roughness presets for rain/post-typhoon scenes. |

### 7.2 Micro-Infrastructure & Street-Furniture Open-Data Availability

| Item | Availability Tier | Dataset / Source | Procedural / Ingestion Strategy |
|---|---|---|---|
| **Trees (`行道樹 / 公園樹木`)** | **Official OGDL v1.0** | `data.taipei`: `臺北市行道樹及公園樹木分布圖` (CSV/JSON/XML, TWD97 coords, species, DBH, tree height, road segment) | Direct species/height/coordinate replacement for hashed street-tree spacing. |
| **Drain covers / Manholes (`人孔蓋 / 污水人手孔`)** | **Official OGDL v1.0** | `data.taipei`: `臺北市水利處雨水下水道人孔資料` (CSV/API: coords, cover type, depth, elevation), `臺北市公共管線圖資_污水系統人手孔及清除孔`, `臺北市雨水下水道管線資料` (KML/XML) | Optional real-point placement for `manhole_cover_unit.obj` on arterial corridors. |
| **Drainage holes / Curb grates (`側溝 / 排水溝蓋`)** | **Partial → Procedural** | `data.taipei` stormwater / sidewalk maintenance GIS (incomplete per-grate geometry) | Keep procedural placement along road gutters & intersection approaches (`drain_grate_unit.obj`). |
| **Parking lots & bays (`停車場 / 路邊停車格`)** | **Official OGDL v1.0** | `data.taipei` / `data.gov.tw`: `臺北市停車場資訊` (off-street lots, capacity, live API) + `路邊停車格位` + OSM `amenity=parking` | Seed lot entrances, striped bays, and `parking_gate_kiosk.obj` props at real coordinates. |
| **Parks, Playgrounds & Fitness (`公園 / 兒童遊戲場 / 體健設施`)** | **Official OGDL v1.0** | `data.taipei`: `臺北市公園基本資料` (JSON: `pm_sports`, `pm_recreation`, `pm_service`), `臺北市公園設施資料` (`兒童遊戲場`, `體健設施_機械式/固定式`), `臺北市共融式遊戲場資訊` (CSV/API w/ WGS84 coords) | Drive real playground/fitness pads & equipment clusters inside `taipei_parks.json` polygons. |
| **Gates / Floodgates & Pumping Stations (`水門 / 疏散門 / 抽水站`)** | **Official OGDL v1.0** | `data.taipei` / Taipei Disaster Prevention Portal floodgate & pumping-station GIS + OSM `barrier=gate` | Anchor `floodgate_portal.obj` & `pumping_station_unit.obj` along levee/floodwall openings. |
| **Trash bins (`行人專用清潔箱`)** | **Partial / Historical + OSM** | DEP street-bin dataset largely consolidated/removed (`臺北市垃圾車點位路線資訊` is live instead) + OSM `amenity=waste_basket` | Keep procedural placement at intersections & transit hubs (`trash_bin_taipei.obj`). |
| **Benches, Fences & Small Gazebos (`座椅 / 圍牆圍籬 / 涼亭`)** | **Summary / OSM only** | `臺北市公園基本資料` (`pm_service` counts per park) + partial OSM `amenity=bench`, `barrier=fence/wall`; construction hoardings are dynamic per project | Keep procedural with park-level inventory counts guiding bench/gazebo density. |
| **Mechanical & Electrical Equipment (`變電箱 / 配電箱`)** | **Restricted → Procedural** | Taipower/telecom cabinets & multi-utility underground pipes (`地下管線`) are restricted for grid/public safety (sparse OSM `power=transformer`) | Continue procedural `utility_box_taipei.obj` & `rooftop_hvac_unit.obj` obeying `solid_grid` clearances. |
| **Antennas & Cell Base Stations (`基地台 / 天線`)** | **Restricted → Procedural** | NCC restricts exact RF/cell-tower coordinates (sparse OSM `man_made=mast/communications_tower`) | Add procedural rooftop mast props (`rooftop_antenna_mast.obj`) on tall commercial/mid-rise roofs in a future pass. |
| **Exhaust Ports & MRT Ventilation Shafts (`排氣口 / 捷運通風井`)** | **Restricted / Internal → Procedural** | Building MEP exhaust vents & exact MRT shaft blueprints are non-public (sparse OSM `man_made=ventilation_shaft`) | Continue procedural `ac_unit_taipei.obj`, `rooftop_hvac_unit.obj`, and place generic vent shafts near underground MRT station exits. |

---

## 8. Known Real-World Violations, Rule-vs-Reality Gaps & Anti-Patterns

Synthesized from Taiwanese news reporting, PTT (`Road`, `Gossiping`, `StoreGossip`), Control Yuan (`監察院`) corrections, and Taipei City Council oversight so future AI sessions understand where **actual Taipei diverges from written statutes** — and avoid blindly assuming 100% legal perfection or accidentally copying real-world defects into procedural generators.

| # | Known Real-World Violation / Gap | Evidence & Context | Guidance for Future AI Generators |
|---|---|---|---|
| 1 | **Illegal structures (`違建` — `頂樓加蓋`, `陽台外推`, `鐵窗`)** | **`80,000+`** tracked cases in Taipei (`700,000+` nationwide). Pre-1995 `既存違建` are photographed/deferred; post-1995 `新違建` are demolish-on-report. Four priority public-safety targets (`1,600–3,000` cases/yr): 2nd+ stacked roof level (`頂二層`), `>= 3` roof rental units, roof commercial kitchens, and fire-lane blockage. Post-2015 builds require `無違建證明` upon sale. | Only older pre-1995 low-rise walkups (`<= 20 m`) plausibly carry weathered single-level rooftop sheds or iron cages — **never** add roof add-ons to modern towers or stack 2-story `頂二層` additions. |
| 2 | **Occupied & uneven `騎樓` arcades (`騎樓佔用 / 高低不平`)** | Old-district and night-market arcades routinely suffer vendor spillover, parked scooters, and discontinuous step-ups/downs between parcels (`騎樓整平` remains ongoing due to private ownership). | Keep generated `shopfront_arcade_unit.obj` bays **flush and walkably clear**; place `scooter_row_taipei.obj` curbside outside arcades, never inside pedestrian arcade walkways. |
| 3 | **Sidewalk utility boxes (`變電箱`), poles & dead-end scooter bays (`斷頭式人行道`)** | A top PTT / Reddit `UrbanHell` complaint: green Taipower transformers choke `< 90 cm` sidewalks and painted scooter bays abruptly sever walkways, pushing pedestrians into traffic. | Enforce `solid_grid` + `in_any_carriageway` clearance so `utility_box_taipei.obj` hugs curb/wall edges and never blocks narrow alleys or crosswalk approaches. |
| 4 | **Painted green walkways (`標線型人行道`) fragmentation & illegal parking** | Lacking physical curbs, green walkways suffer frequent illegal parking, mid-path poles/boxes/grates, and abrupt gaps caused by neighborhood-chief consent politics (`里長同意權`). | Keep procedural green walkways **continuous** on eligible lanes (`cls == 1 && half_w_m >= 3.0`) and clear of parked scooters and utility boxes. |
| 5 | **Crosswalk setback, refuge islands (`庇護島`) & squeezed hook-turn boxes (`待撞區`)** | Retrofitting tight junctions can squeeze hook-turn boxes into turning-radius paths (`待撞區`) and expose protruding refuge islands to driver clipping (`登島`). | Restrict refuge islands to **wide divided arterials** (`max_c >= 4 && !oneway && hw_m >= 9.0`) and keep hook-turn boxes cleanly offset `0.60 m` ahead of crosswalks (`hw_m >= 6.0`). |
| 6 | **Art. 111 fire hydrant (`5 m` each side = `10 m` span) & red-line stopping (`消防栓違停`)** | Even with driver onboard/engine running, stopping within `5 m` of either side of a hydrant is illegal — yet chronic in narrow alleys, schools, and day-care pickup zones. | Strictly preserve `no_park_zones` (`5 m` hydrant / `10 m` bus stop) for all static parked `scooter_row_taipei.obj` and alley `scooter_taipei.obj` instances. |
| 7 | **Illegal commercial signboards (`違規招牌`) & residential light-pollution bans** | Citizen-report enforcement (`檢舉制`) targets blocked 2F+ escape windows, `> 50 cm` flush thickness, `< 3.0 m` ground clearance, **flashing neon in residential zones** (`住宅區禁用閃爍燈光`), and R1/R2 signs above 3F / `9 m`. | Enforce `sy >= by0 + 0.044` (`>= 3.07 m` clear height), keep residential emissives **non-flashing**, and cap R1/R2 signs `<= 9 m` in future zoning passes. |
| 8 | **Residential-commercial encroachment (`住商混合違規`)** | Iconic corridors like **Shida Night Market (`師大夜市`)** sit mostly inside **`住三` (Residential-3)** with `6–8 m` road-width and floor-area caps; restaurants and alley scooter shops spark ongoing noise, exhaust, and oil-smoke disputes. | Justifies allowing eateries/cafes on `>= 6 m` mixed streets while keeping `scooter_svc` on `>= 8 m` mid-ring streets away from CBD cores and `>= 100 m` from schools. |
| 9 | **Industrial & commercial illegal residences (`工業宅` / `商業宅`)** | High-profile cases include **Neihu Phase 5 (`內湖五期`)** industrial-zone residences and **Dawan North (`大彎北段`)** commercial/entertainment-zone housing (plus Nangang/Xinyi/Shilin). Subject to Urban Planning Act Art. 79 fines (`NT$60k–300k`); Taipei refuses legalization for `工業宅`. | **Crucial for future `使用分區圖` ingestion:** do NOT assume industrial/commercial zoning polygons visually look 100% factory/office — Neihu Phase 5 and Dawan North read as residential high-rises! |
| 10 | **Civic lower-bound real-world gaps (`一國中學區一日照` & accessibility backlog)** | Taipei achieved **`~84.7%`** (not `100%`) of its `一國中學區一日照` target due to high rents, NIMBY opposition (`鄰避效應`), old-building egress codes, and geography (Yangmingshan, Shezidao, Songshan Airport perimeter). Schools/public buildings also carry thousands of pending accessibility defects. | Keep **`min_cell_buildings`** gating so mountain, airport, and floodplain zones never spawn fake facilities; keep placed civic props compliant (`0.65/0.85 m` dual handrails, tactile strips). |

---

## 9. Typical Facilities in Seemingly Empty / Unmapped Lands ("Lostlands")

Many Taipei zones look blank in raw OSM building extracts because permanent enclosed buildings are prohibited, restricted by flood/slope/aviation law, or simply unmapped. The table below catalogs the real statutory facilities that belong in each "lostland" zone — plus concrete procedural hooks (`props/` & `RTG1`) for future passes.

| Zone Type | Governing Rule / Agency | Real-World Facilities & Stats | Future Procedural Hooks (`props/` & `RTG1`) |
|---|---|---|---|
| **1. Riverside Parks & Active Floodways (`河濱公園 / 行水區`)** | `臺北市水利處`, 《水利法》, 《河川管理辦法》 — permanent buildings banned in active floodways | **`~190+`** mobile toilets (`流動廁所`); **`~130+`** crane-removable scenic container restrooms (`景觀廁所`, **`~300`** gender-neutral stalls; only single-digit fixed restrooms); open-air courts (basketball, tennis, baseball/softball diamonds, soccer, volleyball, badminton, roller-skating, gateball, dog parks); `4.0 m` bikeways + bike rental stations (`河濱自行車租借站`); Blue Highway wharves & container markets (`碼頭 / 貨櫃市集`); steel floodgates (`水門 / 疏散門`); levee-edge stormwater pumping stations (`雨水抽水站`); levee-top paths & over-levee ramps (`越堤坡道`). | Paint crisp sports-court markings (terracotta/green/blue) in `RTG1` riverside polygons; add reusable `riverside_scenic_toilet.obj`, `riverside_hoop.obj`, `floodgate_portal.obj`, `pumping_station_unit.obj`, and `bike_rental_kiosk.obj`. |
| **2. Under-Viaduct & Under-Bridge Spaces (`高架橋下空間`)** | 《臺北市高架道路下層空間分配使用及搭設構造物與景觀美化管理維護要點》, 《都市計畫公共設施用地多目標使用辦法》 | Primarily linear surface parking lots (`橋下停車場`), plus sanitation/storage depots, weekend flower/jade markets (`建國花市/玉市`), half-outdoor courts, skate parks (`新生高架滑板場`), and MRT linear parks (`捷運線形公園`). **Key limits:** `>= 1.0 m` clearance from deck structure; `1.5 m` pedestrian setback or `1.2 m` planted strip from deck shadow edge; **medium-low chroma/value (`中低彩度、中低明度`)** colors; zero protrusion past deck shadow; **no cladding/murals/vines on bare concrete piers** (biennial 2-year structural crack inspection). | Stripe under-viaduct asphalt bays in `RTG1` (`box_deck` footprints); keep `GenerateProcPillar` shafts bare concrete; place low-chroma parking kiosks/bollards & linear-park benches `>= 1.5 m` clear of pier faces. |
| **3. Urban Vacant Lots & Construction Sites (`市區空地 / 施工工地`)** | 《臺北市建築物施工中妨礙交通及公共安全改善方案》, `台北好好看` series II | Active sites erect closed `>= 1.2 mm` steel hoarding fences **`>= 2.4 m` tall** (`>= 3.0 m` along safety corridors) with bottom spill curbs (`防溢座`) and **`>= 50%` dense green-wall planting (`密植綠牆`)** facing `>= 10 m` roads/parks/plazas (no overhanging pots). Idle land-banking parcels typically host temporary striped surface parking lots (`平面停車場` + automated kiosk & barrier gate) or temporary turf/planter lawns (`簡易綠美化`). | For unbuilt urban gap parcels inside `infill`-eligible blocks, emit either a perimeter green-wall hoarding box (`2.4 m`–`3.0 m`), a striped surface lot + barrier gate (`parking_gate_kiosk.obj`), or a fenced `台北好好看` lawn pocket instead of bare dirt. |
| **4. Floodplain Agriculture, Shezidao & Wetlands (`關渡平原農業區 / 社子島 / 關渡濕地`)** | `洪水平原管制辦法`, `生態社子島` plan (`200-yr` levee `9.65 m`, residential fill `8.15 m` + retention basins `滯洪池`) | 1–2F farmhouses, steel/plastic greenhouses (`溫室`), irrigation ditches (`農田水圳`), unpaved farm tracks (`農路`), retention ponds (`滯洪池`), mangrove/reed marshes with wooden birdwatching boardwalks & hides (no bikes/pets/fires in conservation core), and preserved local earth-god shrines (`土地公廟`). | Add `greenhouse_tunnel.obj`, `boardwalk_hide.obj`, and `shrine_tudigong.obj`; tint Guandu/Shezidao agricultural polygons in `RTG1` with subtle parcel-aligned crop rows and water ditches. |
| **5. Hillside & Conservation Foothills (`山坡地 / 保護區`)** | Yangmingshan, Xiangshan, Maokong, Neihu/Wenshan — 《水土保持法》, 《臺北市山坡地開發建築都市設計準則》 | Low-impact, zero-regrading rules: `親山步道` stone hiking stairs & trailhead markers, permeable timber pavilions (`涼亭`), hillside `土地公廟` shrines, concrete retaining walls (`擋土牆`), sediment check-dams/catch basins (`沉砂池 / 防砂壩`), terraced tea/vegetable gardens (`菜園/茶園`), steel lattice transmission towers (`高壓電塔`), municipal water booster tanks (`配水池`), and outer-slope cemeteries/columbaria. | Add `power_tower_lattice.obj`, `hiking_stair_unit.obj`, and `trailhead_marker.obj`; scatter low-density hillside shrines/pavilions along mapped trail ridges without adding artificial buildings. |
| **6. Airport & Special Security Buffers (`松山機場周邊 / 航高限制區`)** | Songshan Airport (TSA) aviation-height & airside security perimeter | Perimeter chain-link/steel fencing, mowed safety grass, parallel concrete taxiways, approach lighting arrays (`進場燈光`), jet blast deflectors, and flat height-restricted low-rise hangars/warehouses. | Extend `RTG1` `hw_class == 7` airfield dressing with perimeter fence sweeps, approach-light masts (`approach_light_bar.obj`), and flat grey low-rise hangar boxes outside runway safety strips. |

---

## 10. Forensic Street-Photo Object Catalog (Causal Rules)

Every recurring visual motif in real Taipei street photography exists for a concrete **physical, climatic, legal, or socioeconomic reason**. Mapping those causes directly into deterministic rules keeps procedural scenes authentic instead of random clutter.

| Real-Life Street-Photo Motif | Root Cause (Why It Exists There) | Procedural Implementation / Rule |
|---|---|---|
| **Blind-corner convex mirror (`凸面鏡`)** | Narrow pre-war alleys (`巷/弄`) with flush buildings & mixed scooter/pedestrian traffic eliminate direct sightlines | **`convex_mirror_tw.obj`** (`2.6 m`, orange hood + chrome dome) placed at `arm.hw_class <= 2` or `max_arm_cls == 2` blind corners angled `45°` (`street_detail.py`). |
| **Signal controller cabinet (`號誌控制箱`)** | MOTC Art. 225 local "brain" driving intersection signal phasing & Taipei traffic-center telemetry | **`signal_controller_box.obj`** (brushed stainless cabinet) placed `1.3 m` beside `a_idx == 0` cantilever signal mast on every `max_arm_cls >= 3` junction. |
| **Orange flexible delineators (`回復式導桿`)** | Elastic divider curbing illegal U-turns, lane cuts, & island clipping while absorbing glancing impacts | **`delineator_post_tw.obj`** (`75 cm` orange w/ reflective collars) placed in 3-post runs trailing refuge-island V-noses on divided `cls >= 4` arterials. |
| **Speed cameras (`測速照相桿`)** | Automated enforcement along wide, high-speed/accident-prone arterials (paired with advance warning signs) | **`speed_camera_tw.obj`** (`3.6 m` grey pole, dual-lens box) placed deterministically on `cls >= 4` sidewalks (`(hs % 7) == 0`). |
| **Doorstep potted plants (`門口盆栽`)** | Micro-greening in dense concrete canyons, Feng Shui, and subtle curb/driveway territory markers | **`potted_plants_tw.obj`** (3-pot terracotta/dark cluster) placed flush on non-arcade residential/mixed-use walls (`b.height_m <= 22 m`), clear of `no_park_zones`. |
| **Corrugated roller shutters (`鐵捲門`)** | Storm/typhoon durability, theft security, and zero swing encroachment into narrow `騎樓` walkways | Represented in ground-floor dark transom/storefront bay framing inside `shopfront_arcade_unit.obj`. |
| **Small ceramic facade tiles (`外牆磁磚`)** | Historically cheaper & more mildew/rain-resistant than paint in Taipei's humid climate (now aging → "tile rain") | Modeled in procedural warm-beige/grey/terracotta facade albedo textures (`tools/taipei/materials.py`). |
| **Window/storefront awnings (`遮雨棚`)** | Heavy year-round rain & intense subtropical summer sun protection | **`shop_awning_unit.obj`** mounted flush along narrow alleys & mid-rise shophouses. |
| **External split-AC condensers (`冷氣室外機`)** | Long humid summers + pre-code apartments lacking central MEP shafts or dedicated equipment ledges | **`ac_unit_taipei.obj`** paired alongside upper-floor `balcony_bay_unit.obj` modules (`b.height_m >= 12 m`). |
| **Twin red/green mailboxes (`紅綠郵筒`)** | Taiwan's dual-stream domestic (green) vs. prompt/airmail (red) postal system at walkable corners | **`postbox_taipei.obj`** cycled at arterial corners & civic `post_library` frontages. |
| **Projecting vertical signs (`突出招牌`)** | Intense retail visibility competition ("bigger/further out to avoid being blocked by neighbors") | **`vertical_sign_frame.obj` + `vertical_sign_unit.obj`** tinted by `commercial_zoning` archetype at `sy >= by0 + 0.044` (`>= 3.07 m` clearance). |

