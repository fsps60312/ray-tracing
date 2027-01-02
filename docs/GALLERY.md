# Render Gallery

Example renders generated headlessly from the exact same `ScenePreset` definitions and ACES filmic tone-mapping pipeline used by the native app (`make render-examples`).

---

## v0.43.0 — 2027-01-02

***High-rise standalone pylon pole signs (`高立柱招牌`) for hypermarkets, corporate HQ campuses & fuel stations:** expanded `assets/props/prop_atlas.png` to `1024×1280` with an automated overlap/bounds guard (`_validate_atlas_layout()` in `tools/taipei/prop_textures.py`) and 3 crisp TTF Traditional Chinese + English tiles (`pylon_sign_retail`, `pylon_sign_corporate`, `pylon_sign_fuel`). Added validated `PylonSignSpec` + reusable `_gen_pylon_pole_sign()` in `tools/taipei/prop_library.py` (`108` units, `17,218` unique tris): stepped concrete pedestal plinths, bolted flange collars, 8-sided steel monopoles with mid-height collars & crosshead yokes, and double-sided backlit cabinets offset `14 cm` to eliminate z-fighting. Placed city-wide via shared `_best_road_edge()` and `6.5 m` vertical-blade clearance (`tools/taipei/street_detail.py`: `full` **`391`** tall pylons — `56` retail, `260` corporate, `75` fuel; `showcase` `124` pylons — `31` retail, `80` corporate, `13` fuel; `assets/taipei/taipei_city.rtp` **`15.20 MB`** compressed).*

### High-Rise Standalone Pylon Pole Signs (`taipei_pylon_retail.png`, `taipei_pylon_corporate.png`, `taipei_pylon_fuel.png`, 96 SPP)
| View | View |
| :---: | :---: |
| ![Hypermarket & Plaza Tall Pylon Sign](../render/current-images/taipei_pylon_retail.png)<br>**Hypermarket / Big-Box Retail Pylon (`14.2 m`)**<br>`大型賣場 · 購物中心 / HYPERMARKET & PLAZA / P 免費停車 · 24H` | ![Corporate HQ & Tech Park Tall Pylon Sign](../render/current-images/taipei_pylon_corporate.png)<br>**Corporate HQ / Science-Park Pylon (`15.8 m`, Ruiguang Rd)**<br>`企業總部 / 科技園區 / CORPORATE HQ · PLAZA · PARKING` |
| ![Fuel Station LED Price Pylon Sign](../render/current-images/taipei_pylon_fuel.png)<br>**Arterial Fuel-Station LED Price Pylon (`9.6 m`)**<br>`加油站 / FUEL · 98 / 95 / 92 / 柴油 · 24H 自助加油` |  |

---

## v0.41.0 — 2027-01-02

***Embedded Traditional Chinese TrueType font & C++23 parser, connected-tree building overlap resolver, and gigantic mall signage & entrance directory boards:** embedded a zero-dep zlib-compressed TrueType subset (`src/ui/embedded_cjk_ttf.h`, `2,113` Taipei codepoints, `4,217` glyphs, `201.4 KB` zlib, Droid Sans Fallback Apache-2.0 + DejaVu Sans; excluded from `rt_core.wasm`) with a pure C++23 SFNT parser & 4×-supersampled scanline rasterizer (`src/ui/ttf_font.{h,cpp}`) driving both the dynamic `1024×1024` R8 desktop HUD (`src/ui/ui.cpp`, `src/ui/nav_overlay.cpp`) and unified cross-platform 3D street signs. Eliminated OSM `building` + `building:part` + relation z-fighting city-wide via connected-tree search (`tools/taipei/building_overlap.py`: `shared_wall_same_dir` **`44,383 → 118`**, `-99.73%`; `overlap_center` **`13,435 → 1,141`**, `-91.51%`; `same_roof_y` **`889 → 32`**, `-96.40%`). Expanded `assets/props/prop_atlas.png` to `1024×1024` (`105` props, `16,840` unique tris) with 5 crisp TTF Traditional Chinese + English commercial tiles placed city-wide (`1,395` sites, `1,327` crown signs, `1,293` vertical LED blades, `565` directory boards). `assets/taipei/taipei_city.rtp` (`full`, **`14.95 MB`**, `120,780` blds, `359,428` inst); `assets/taipei/taipei_city.rtb` (`showcase`, **`19.48 MB`**, `582,419` tri).*

### Shopping Mall Flagship Signage & Directory Totem (`taipei_mall_gold.png`, `taipei_mall_red.png`, `taipei_mall_directory.png`, 48 SPP)
| View | View |
| :---: | :---: |
| ![Taipei Mall Gold Crown Sign](../render/current-images/taipei_mall_gold.png)<br>**Flagship Mall Crown Sign + Vertical LED Blade + Totem**<br>`百貨商場 · 旗艦館 / SHOPPING MALL & PLAZA` | ![Taipei Mall Red Crown Sign](../render/current-images/taipei_mall_red.png)<br>**Department Store Multi-Tier Complex (Zero Z-Fighting)**<br>`時尚百貨廣場 / DEPARTMENT STORE · 美食 · 影城` |
| ![Taipei Mall Floor Directory Totem](../render/current-images/taipei_mall_directory.png)<br>**Backlit Floor Directory Monolith (Close-Up)**<br>`商場導覽` (`RF`–`B2` Traditional Chinese + English) | ![Embedded C++23 CJK TTF Street Sign & HUD](../render/current-images/taipei_cjk_ttf_hud.png)<br>**Embedded C++23 TrueType Parser & Rasterizer**<br>Cross-platform 3D street sign & desktop hover HUD |

---

## v0.40.0 — 2027-01-02

***Official Taipei doorplate mapping, building height & model-type calibration, churches & underground parkings, and C++/Wasm `PlaceIndex` overlay:** integrated Taipei's official doorplate dataset (`data/taipei/gov/taipei_addresses.csv`, `data.gov.tw` #155472, OGDL v1.0, **`1,159,286`** rows) and real OSM churches/underground parkings (`data/taipei/osm/taipei_civic_places.json`, `1,985` raw → `1,734` deduplicated places). Added building calibration (`tools/taipei/build_city.py`, `tools/taipei/addresses.py`, `tools/taipei/loaders.py`) filling missing/low OSM building heights from doorplate max floors and refining facades/roofs/types from OSM brands, churches, and multi-storey parkings (`full` 12 districts: **`42,206`** calibrated heights, **`1,148`** boosted levels, **`512`** commercial upgrades, **`836`** tower promotions, **`178`** residential refinements, **`256`** churches with hipped roofs/warm civic facades, **`38`** multi-storey parkings). Packed **`assets/taipei/taipei_places.bin`** (`RTPL` v1 zlib, **`1.76 MB`**, **`69,431`** records: **`66,644`** buildings with official addresses, `5,028` matched + `556` standalone OSM brands, `347` matched + `1,579` standalone churches & parkings). Added 3 zero-trademark props (`97 → 100` units, `16,674` unique tris: `underground_parking_entry.obj` `1,322`, `civic_church_facade.obj` `313`, `doorplate_taipei_green.obj` `4,000`), expanded the verification catalog (**`89 → 92` views**, all 3 new PNGs visually verified), and wired shared C++23 & Web Wasm SSOT `PlaceIndex` hover/search/teleport overlay with zero accumulation reset. `assets/taipei/taipei_city.rtb` (`showcase`, **`19.78 MB`**, `2048×2829`); `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`, **`15.19 MB`**, `356,641` prop_inst, `2048×2829`).*

---

## v0.39.0 — 2027-01-02

***Taipei chained-brand survey & zero-trademark 3D mapping + `render/` asset reorganization + dev dashboard & live preview fixes:** fetched real OSM Taipei chained-brand POIs (`data/taipei/osm/taipei_brands.json`, `17,541` raw elements → **`5,584`** deduplicated branches across 42 canonical chain groups in 11 categories, exported to [`assets/taipei/brand_locations.json`](../assets/taipei/brand_locations.json) and documented in [`TAIPEI_CHAIN_BRANDS.md`](TAIPEI_CHAIN_BRANDS.md)). Expanded `assets/props/prop_atlas.png` (`1024×512 → 1024×768`) with 11 crisp wide `256×64` zero-trademark fascia tiles and added 11 reusable props (`86 → 97` units, `16,500` unique tris, incl. `fuel_canopy_tw.obj`). Mapped real OSM branches in Pass `2d` (`showcase`: `2,600` placed, `13` fuel canopies; `full`: **`5,219`** placed / `93.5%`, **`80`** fuel canopies; `fuel_skipped=0`), raised low-rise vertical-sign clearance (`0.044 → 0.058`) so `vertical_sign_unit.obj` never bisects horizontal fascias, and expanded the baseline verification catalog from **78 → 89 views** (all **11 new `verify_brand_*.png` renders visually verified**). Reorganized active/archived media under `render/current-images/`, `render/current-videos/`, and `render/deprecated-images/` (reserving `render/deprecated-videos/`), fixed dev dashboard HTTP `Range` video streaming & `ReusableThreadingHTTPServer`, and fixed live preview (`MoveFileExW` atomic replace retries on Windows, lossless string cache keys, `.muted` CSS, and latest-PNG fallback). `assets/taipei/taipei_city.rtb` (`showcase`, **`19.74 MB`**, `2048×2829`); `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`, **`15.15 MB`**, `352,176` prop_inst, `2048×2829`).*

---

## v0.38.0 — 2027-01-02

***Texture-first flat-graphic prop atlas (`prop_atlas.png`) + reflective curved convex mirror (`convex_mirror_tw.obj`):** consolidated all 11 MOTC road signs (incl. flat diagonal-X `sign_no_parking_tw.obj` — zero protruding 3D tube shadows, crisp `停` / `讓` / `注意行人` / `50` / `⛔` / `↑` / hook-turn / hazard chevrons) and 15 flat-panel street/civic/storefront/ground props onto a single shared zero-dep `1024×512` PNG atlas (`tools/taipei/prop_textures.py` → `assets/props/prop_atlas.png`, packed atlas unchanged at `2048×2573`), cutting unique prop triangles **`17,184 → 16,024`** even after upgrading `convex_mirror_tw.obj` (`92 → 386` tris) to a smooth 20×5 spherical chrome cap dome (`prop_mirror_chrome`, `Pr 0.004`) with a seamless 180° non-emissive safety-orange rain hood. Preserved mirror-grade metals (`roughness <= 0.02`) inside `Scene::sync_material_params()` (`src/scene/scene.cpp`) and `packRoughness()` (`web/src/app.js`). Archived all 25 pre-fix renders and 9 intermediate `_retry1` renders under [`render/deprecated-images/2027-01-02/`](../render/deprecated-images/2027-01-02/). All 25 refreshed `verify_*.png` catalog images below are visually verified.*

---

## v0.37.0 — 2027-01-02

***Full Taipei City Baseline & Verification Catalog (78 unobstructed in-city views) + CJK vector-stroke stencils/signs + 3 zero-instance prop fixes:** fixed `signal_controller_box.obj` (`0 → 478`), `sign_no_entry_tw.obj` (`0 → 823`; `sign_oneway_tw.obj` `349 → 627`), and `civic_ambulance_taipei.obj` (`0 → 164`) in `tools/taipei/street_detail.py`; added original zero-dep geometric sans-serif CJK vector stencils (`src/io/cjk_stencils.h`) for **`慢`**, **`禁行機車`**, and **`公車停靠區`**; upgraded **`sign_yield_tw.obj`** (`讓`) and **`sign_stop_tw.obj`** (`停` hollow `口`); switched Win32 road-name sign GDI rasterization to `ANTIALIASED_QUALITY` (zero RGB ClearType fringes); added deterministic locator `tools/taipei/find_verify_views.py` + replayable `assets/scenes/taipei_verify_views.json`; and visually verified **78/78 PNGs** across all **71/71 placed prop types** (`67` views, incl. dedicated close-ups of `中山南路` cantilever & `襄陽路` street-lamp road-name signs) and **11 MOTC road-marking views**. `assets/taipei/taipei_city.rtb` (`showcase`, **`19.68 MB`**, `55,132` inst); `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`, **`14.92 MB`**, **`335,207`** inst).*

### Complete Taipei City Baseline & Verification Catalog (92 In-City Views)

*Deterministically located across the live 12-district Taipei City model by [`tools/taipei/find_verify_views.py`](../tools/taipei/find_verify_views.py) and replayed via [`assets/scenes/taipei_verify_views.json`](../assets/scenes/taipei_verify_views.json) (balanced visual-verification profile: props `480×270`, 32 SPP, 3 bounces, `--ground-res 2048`; road markings & road-name signs `640×360`, 48 SPP, 3 bounces). Covers **100% of placed prop types (85 `.obj` files across 81 views, incl. dedicated close-ups of both bilingual road-name sign faces, 11 zero-trademark chain-brand archetypes, underground parking ramps, Christian church frontages & Taipei green doorplates)** plus **11 MOTC road-marking & ground-detail views** (accounting for all 100 `.obj` files in `assets/props/`: 85 placed + 10 composite sub-parts + 5 RTG1 texture-first ground details).*

#### A. MOTC Traffic Signs & Traffic-Control Props (19 views)

| View | View |
| :---: | :---: |
| ![MOTC Regulatory STOP Sign (停車再開)](../render/current-images/verify_sign_stop.png)<br>**MOTC Regulatory STOP Sign (停車再開)**<br>`sign_stop_tw.obj` · Art. 58<br>`25.04970°N, 121.51320°E` · `(-3.84, -2.09)` | ![MOTC Regulatory YIELD Sign (讓路)](../render/current-images/verify_sign_yield.png)<br>**MOTC Regulatory YIELD Sign (讓路)**<br>`sign_yield_tw.obj` · Art. 57<br>`25.04593°N, 121.51750°E` · `(+0.51, +2.07)` |
| ![MOTC Regulatory Speed Limit 50 (速限 50)](../render/current-images/verify_sign_speed_50.png)<br>**MOTC Regulatory Speed Limit 50 (速限 50)**<br>`sign_speed_50_tw.obj` · Art. 60<br>`25.05120°N, 121.51366°E` · `(-3.38, -3.76)` | ![MOTC Regulatory NO ENTRY (禁止進入)](../render/current-images/verify_sign_no_entry.png)<br>**MOTC Regulatory NO ENTRY (禁止進入)**<br>`sign_no_entry_tw.obj` · Art. 73<br>`25.04809°N, 121.51113°E` · `(-5.93, -0.30)` |
| ![MOTC Regulatory ONE WAY (單行道)](../render/current-images/verify_sign_oneway.png)<br>**MOTC Regulatory ONE WAY (單行道)**<br>`sign_oneway_tw.obj` · Art. 75<br>`25.04818°N, 121.51007°E` · `(-6.99, -0.39)` | ![MOTC Regulatory NO STOPPING (禁止臨時停車)](../render/current-images/verify_sign_no_parking.png)<br>**MOTC Regulatory NO STOPPING (禁止臨時停車)**<br>`sign_no_parking_tw.obj` · Art. 78<br>`25.04310°N, 121.52013°E` · `(+3.18, +5.20)` |
| ![MOTC Two-Stage Hook Turn (機慢車兩段左轉)](../render/current-images/verify_sign_hook_turn.png)<br>**MOTC Two-Stage Hook Turn (機慢車兩段左轉)**<br>`sign_hook_turn_tw.obj` · Art. 65<br>`25.03930°N, 121.51762°E` · `(+0.67, +9.42)` | ![MOTC Warning Pedestrian / School (注意行人/當心兒童)](../render/current-images/verify_sign_warn_ped.png)<br>**MOTC Warning Pedestrian / School (注意行人/當心兒童)**<br>`sign_warn_ped_tw.obj` · Art. 46<br>`25.04125°N, 121.52074°E` · `(+3.80, +7.24)` |
| ![MOTC Warning Signal Ahead (注意號誌)](../render/current-images/verify_sign_warn_signal.png)<br>**MOTC Warning Signal Ahead (注意號誌)**<br>`sign_warn_signal_tw.obj` · Art. 47<br>`25.05562°N, 121.51834°E` · `(+1.31, -8.67)` | ![MOTC Guide Pedestrian Crossing (行人穿越道)](../render/current-images/verify_sign_guide_crossing.png)<br>**MOTC Guide Pedestrian Crossing (行人穿越道)**<br>`sign_guide_crossing_tw.obj` · Art. 114<br>`25.05365°N, 121.51412°E` · `(-2.93, -6.47)` |
| ![MOTC Refuge-Island Hazard Chevron & Delineators (危險標記+回復式導桿)](../render/current-images/verify_sign_chevron_delin.png)<br>**MOTC Refuge-Island Hazard Chevron & Delineators (危險標記+回復式導桿)**<br>`sign_chevron_hazard_tw.obj`, `delineator_post_tw.obj` · Art. 137<br>`25.03892°N, 121.51785°E` · `(+0.89, +9.84)` | ![Blind-Corner Orange-Hooded Convex Mirror (凸面鏡)](../render/current-images/verify_convex_mirror.png)<br>**Blind-Corner Orange-Hooded Convex Mirror (凸面鏡)**<br>`convex_mirror_tw.obj` · Street Prop<br>`25.04659°N, 121.51492°E` · `(-2.09, +1.35)` |
| ![Fixed Speed Enforcement Camera Pole (測速照相桿)](../render/current-images/verify_speed_camera.png)<br>**Fixed Speed Enforcement Camera Pole (測速照相桿)**<br>`speed_camera_tw.obj` · Enforcement<br>`25.07136°N, 121.51381°E` · `(-3.32, -26.09)` | ![MOTC Art. 225 Stainless Signal Controller Cabinet (號誌控制器箱)](../render/current-images/verify_signal_controller.png)<br>**MOTC Art. 225 Stainless Signal Controller Cabinet (號誌控制器箱)**<br>`signal_controller_box.obj` · Art. 225<br>`25.04346°N, 121.51863°E` · `(+1.66, +4.80)` |
| ![Cantilever Traffic Signal & Bilingual Street Sign (懸臂號誌+雙語路名牌)](../render/current-images/verify_prop_traffic_signal.png)<br>**Cantilever Traffic Signal & Bilingual Street Sign (懸臂號誌+雙語路名牌)**<br>`traffic_signal_assembly.obj`, `street_sign_face.obj` · Art. 194<br>`25.03726°N, 121.50655°E` · `(-10.50, +11.72)` | ![Cantilever LED Bilingual Road-Name Sign (懸臂雙語路名牌)](../render/current-images/verify_sign_road_name_cantilever.png)<br>**Cantilever LED Bilingual Road-Name Sign (懸臂雙語路名牌)**<br>`street_sign_face.obj` · Art. 103<br>`25.03890°N, 121.51765°E` · `(+0.70, +9.86)` |
| ![Street-Lamp Clamped Bilingual Road-Name Sign (路燈桿附掛路名牌)](../render/current-images/verify_sign_road_name_lamp.png)<br>**Street-Lamp Clamped Bilingual Road-Name Sign (路燈桿附掛路名牌)**<br>`street_lamp_sign_face.obj` · Taipei Policy<br>`25.04344°N, 121.51314°E` · `(-3.88, +4.85)` | ![Dual-Panel Pedestrian Signal Post (行人專用號誌)](../render/current-images/verify_prop_ped_signal.png)<br>**Dual-Panel Pedestrian Signal Post (行人專用號誌)**<br>`pedestrian_signal_post.obj` · Art. 207<br>`25.03930°N, 121.51767°E` · `(+0.71, +9.41)` |
| ![Emerald Overhead Arterial Directional Gantry (門架式方向指示標誌)](../render/current-images/verify_overhead_gantry.png)<br>**Emerald Overhead Arterial Directional Gantry (門架式方向指示標誌)**<br>`overhead_gantry_sign.obj` · Art. 103<br>`25.04770°N, 121.52055°E` · `(+3.58, +0.10)` |  |

#### B. MOTC Road Markings & Texture-First Ground Details (11 views)

| View | View |
| :---: | :---: |
| ![Major Divided Arterial Crossing (Crosswalk, Refuge Island, V-Nose, Hook-Turn, Scooter Box)](../render/current-images/verify_mark_major_intersection.png)<br>**Major Divided Arterial Crossing (Crosswalk, Refuge Island, V-Nose, Hook-Turn, Scooter Box)**<br>`crosswalk_setback`, `refuge_island`, `channelizing_chevron_v_nose` (+5) · Art. 170/171/174-2/185/191<br>`25.03484°N, 121.51648°E` · `(-0.47, +14.36)` | ![Wide Arterial Approach Markings (Arrows, 禁行機車, 慢, Speed-Reduction Bars)](../render/current-images/verify_mark_approach_lanes.png)<br>**Wide Arterial Approach Markings (Arrows, 禁行機車, 慢, Speed-Reduction Bars)**<br>`no_lane_change_line`, `lane_arrow_left`, `lane_arrow_straight_right` (+5) · Art. 159/163/167/178/188<br>`25.03923°N, 121.51690°E` · `(-0.06, +9.49)` |
| ![Three-Lane One-Way Approach (All 3 Lane Arrows & Centered 禁行機車)](../render/current-images/verify_mark_oneway_lanes.png)<br>**Three-Lane One-Way Approach (All 3 Lane Arrows & Centered 禁行機車)**<br>`lane_arrow_left`, `lane_arrow_straight`, `lane_arrow_straight_right` (+3) · Art. 163/167/178/188<br>`25.03825°N, 121.52552°E` · `(+8.64, +10.55)` | ![Inverted White Yield Triangles (讓路線) & Red Corner Curb](../render/current-images/verify_mark_yield_triangles.png)<br>**Inverted White Yield Triangles (讓路線) & Red Corner Curb**<br>`yield_triangles_inverted`, `stop_line`, `scooter_waiting_box` (+1) · Art. 168/172<br>`25.05229°N, 121.52217°E` · `(+5.20, -4.99)` |
| ![Unsignalized Minor Junction (黃色網狀線, 慢, 視覺化減速標線)](../render/current-images/verify_mark_minor_junction.png)<br>**Unsignalized Minor Junction (黃色網狀線, 慢, 視覺化減速標線)**<br>`yellow_crisscross_box`, `slow_stencil`, `optical_speed_reduction_bars` · Art. 159-1/163/173<br>`25.04232°N, 121.51335°E` · `(-3.66, +6.08)` | ![Curbside Bus Stop Bay (公車停靠區, 15×3 m) & Storm-Drain / Manhole](../render/current-images/verify_mark_bus_stop_bay.png)<br>**Curbside Bus Stop Bay (公車停靠區, 15×3 m) & Storm-Drain / Manhole**<br>`bus_stop_bay_15x3m`, `double_yellow_centerline`, `white_edge_line` (+2) · Art. 177<br>`25.01515°N, 121.47257°E` · `(-44.70, +36.33)` |
| ![Parallel Car & Scooter Parking Bays (汽車/機車停車格) & Dashed Yellow Centerline](../render/current-images/verify_mark_parking_bays.png)<br>**Parallel Car & Scooter Parking Bays (汽車/機車停車格) & Dashed Yellow Centerline**<br>`car_parking_bays_2.1x5.5m`, `scooter_parking_bays_1x2m`, `dashed_yellow_centerline` · Art. 165/190<br>`25.05656°N, 121.49868°E` · `(-18.52, -9.63)` | ![Mid-Block Yellow Loading Curb (黃線), Dashed Yellow Centerline & Drainage](../render/current-images/verify_mark_yellow_curb.png)<br>**Mid-Block Yellow Loading Curb (黃線), Dashed Yellow Centerline & Drainage**<br>`yellow_loading_curb`, `dashed_yellow_centerline`, `drain_grate_tex` (+1) · Art. 165/169<br>`25.03635°N, 121.50143°E` · `(-15.67, +12.74)` |
| ![Marked Green Pedestrian Walkway (標線型人行道) & Red Curb](../render/current-images/verify_mark_green_walkway.png)<br>**Marked Green Pedestrian Walkway (標線型人行道) & Red Curb**<br>`green_marked_walkway`, `white_border_10cm`, `red_curb_line` · Taipei Policy / Art. 168<br>`25.04350°N, 121.52345°E` · `(+6.52, +4.73)` | ![Urban Terracotta Bikeway (市區自行車道)](../render/current-images/verify_mark_bikeway_urban.png)<br>**Urban Terracotta Bikeway (市區自行車道)**<br>`bikeway_terracotta`, `white_border_and_dashes` · Taipei Bikeway<br>`25.04719°N, 121.53294°E` · `(+16.08, +0.61)` |
| ![4.0 m Riverside Asphalt Bikeway (河濱自行車道)](../render/current-images/verify_mark_bikeway_riverside.png)<br>**4.0 m Riverside Asphalt Bikeway (河濱自行車道)**<br>`bikeway_riverside_4m`, `yellow_center_dashes` · Taipei Riverside<br>`25.04333°N, 121.49993°E` · `(-17.20, +5.01)` |  |

#### C. Transit & Pedestrian Infrastructure (9 views)

| View | View |
| :---: | :---: |
| ![Taipei MRT Curved Glass Canopy Exit (拱型玻璃捷運出入口)](../render/current-images/verify_prop_mrt_canopy.png)<br>**Taipei MRT Curved Glass Canopy Exit (拱型玻璃捷運出入口)**<br>`mrt_entrance_canopy.obj` · MRT Exit<br>`25.05257°N, 121.54224°E` · `(+25.45, -5.38)` | ![Taipei MRT Cantilevered Box Pavilion Exit (方盒型捷運出入口)](../render/current-images/verify_prop_mrt_box.png)<br>**Taipei MRT Cantilevered Box Pavilion Exit (方盒型捷運出入口)**<br>`mrt_exit_box_canopy.obj` · MRT Exit<br>`25.03334°N, 121.56442°E` · `(+47.92, +15.82)` |
| ![Taipei MRT Open-Air Sunken Stairwell Exit (露天階梯捷運出入口)](../render/current-images/verify_prop_mrt_open_stair.png)<br>**Taipei MRT Open-Air Sunken Stairwell Exit (露天階梯捷運出入口)**<br>`mrt_exit_open_stair.obj` · MRT Exit<br>`25.04946°N, 121.51484°E` · `(-2.18, -1.83)` | ![Taipei MRT Accessible Glass Elevator Kiosk (捷運無障礙電梯)](../render/current-images/verify_prop_mrt_elevator.png)<br>**Taipei MRT Accessible Glass Elevator Kiosk (捷運無障礙電梯)**<br>`mrt_exit_elevator.obj` · MRT Exit<br>`25.05322°N, 121.52040°E` · `(+3.41, -6.02)` |
| ![Dedicated Bus-Lane Median Island Station (公車專用道候車亭)](../render/current-images/verify_prop_bus_island.png)<br>**Dedicated Bus-Lane Median Island Station (公車專用道候車亭)**<br>`bus_island_station.obj` · Transit<br>`24.98449°N, 121.54126°E` · `(+24.76, +70.02)` | ![Cantilevered Steel & Glass Bus Shelter (玻璃公車候車亭)](../render/current-images/verify_prop_bus_shelter.png)<br>**Cantilevered Steel & Glass Bus Shelter (玻璃公車候車亭)**<br>`bus_shelter_unit.obj` · Transit<br>`25.04333°N, 121.51459°E` · `(-2.41, +4.96)` |
| ![Smart E-Paper Solar Bus Stop Pole (智慧電子紙公車站牌)](../render/current-images/verify_prop_bus_pole.png)<br>**Smart E-Paper Solar Bus Stop Pole (智慧電子紙公車站牌)**<br>`bus_stop_pole.obj` · Transit<br>`25.05138°N, 121.51040°E` · `(-6.68, -3.94)` | ![Pedestrian Overpass Access Staircase (人行天橋階梯)](../render/current-images/verify_prop_overpass_stair.png)<br>**Pedestrian Overpass Access Staircase (人行天橋階梯)**<br>`overpass_stair_tower.obj` · Pedestrian<br>`25.03889°N, 121.51425°E` · `(-2.73, +9.88)` |
| ![Pedestrian Underpass Portal (人行地下道入口)](../render/current-images/verify_prop_ped_underpass.png)<br>**Pedestrian Underpass Portal (人行地下道入口)**<br>`ped_underpass_entry.obj` · Pedestrian<br>`25.04768°N, 121.51794°E` · `(+0.95, +0.13)` |  |

#### D. Vehicles & Micromobility (8 views)

| View | View |
| :---: | :---: |
| ![Taipei Low-Floor City Bus (低地板市區公車, 11.2 m)](../render/current-images/verify_prop_city_bus.png)<br>**Taipei Low-Floor City Bus (低地板市區公車, 11.2 m)**<br>`city_bus_taipei.obj` · Vehicle<br>`25.05288°N, 121.51767°E` · `(+0.66, -5.63)` | ![Taipei Yellow Taxi Sedan (計程車小黃)](../render/current-images/verify_prop_taxi.png)<br>**Taipei Yellow Taxi Sedan (計程車小黃)**<br>`sedan_taxi_taipei.obj` · Vehicle<br>`25.04008°N, 121.52193°E` · `(+5.01, +8.53)` |
| ![Silver Passenger Sedan (自小客車)](../render/current-images/verify_prop_sedan.png)<br>**Silver Passenger Sedan (自小客車)**<br>`sedan_car_taipei.obj` · Vehicle<br>`25.05207°N, 121.51186°E` · `(-5.20, -4.71)` | ![Compact SUV / Utility Van (休旅車/廂型車)](../render/current-images/verify_prop_suv.png)<br>**Compact SUV / Utility Van (休旅車/廂型車)**<br>`suv_van_taipei.obj` · Vehicle<br>`25.05121°N, 121.51579°E` · `(-1.23, -3.77)` |
| ![Emergency Ambulance (救護車, 5.2 m)](../render/current-images/verify_prop_ambulance.png)<br>**Emergency Ambulance (救護車, 5.2 m)**<br>`civic_ambulance_taipei.obj` · Emergency<br>`25.05049°N, 121.50967°E` · `(-7.41, -2.95)` | ![Taiwanese Commuter Scooter (機車)](../render/current-images/verify_prop_scooter.png)<br>**Taiwanese Commuter Scooter (機車)**<br>`scooter_taipei.obj` · Vehicle<br>`25.05371°N, 121.51417°E` · `(-2.88, -6.54)` |
| ![Curbside Row of 4 Parked Scooters (機車停放列)](../render/current-images/verify_prop_scooter_row.png)<br>**Curbside Row of 4 Parked Scooters (機車停放列)**<br>`scooter_row_taipei.obj` · Micromobility<br>`25.05147°N, 121.51720°E` · `(+0.18, -4.06)` | ![YouBike 2.0 Bike-Share Dock (微笑單車租賃站)](../render/current-images/verify_prop_youbike.png)<br>**YouBike 2.0 Bike-Share Dock (微笑單車租賃站)**<br>`youbike_rack_unit.obj` · Micromobility<br>`25.05194°N, 121.50968°E` · `(-7.41, -4.56)` |

#### E. Street Furniture & Lighting (11 views)

| View | View |
| :---: | :---: |
| ![Gooseneck LED Street Lamp & Clamped Road-Name Sign (路燈+路名牌)](../render/current-images/verify_prop_street_lamp.png)<br>**Gooseneck LED Street Lamp & Clamped Road-Name Sign (路燈+路名牌)**<br>`street_lamp_assembly.obj`, `street_lamp_sign_frame.obj`, `street_lamp_sign_face.obj` · Lighting<br>`25.03063°N, 121.52418°E` · `(+7.32, +19.00)` | ![Dual-Arm Median LED Street Lamp (中央分隔島雙臂路燈)](../render/current-images/verify_prop_median_lamp.png)<br>**Dual-Arm Median LED Street Lamp (中央分隔島雙臂路燈)**<br>`street_lamp_median_assembly.obj` · Lighting<br>`25.04697°N, 121.51471°E` · `(-2.30, +0.93)` |
| ![Dual-Globe Park Path Lamp (公園雙球型景觀燈)](../render/current-images/verify_prop_park_lamp.png)<br>**Dual-Globe Park Path Lamp (公園雙球型景觀燈)**<br>`park_lamp_globe.obj` · Lighting<br>`25.04741°N, 121.51456°E` · `(-2.46, +0.44)` | ![Reflective Stainless Sidewalk Bollard (反光不鏽鋼車阻)](../render/current-images/verify_prop_bollard.png)<br>**Reflective Stainless Sidewalk Bollard (反光不鏽鋼車阻)**<br>`bollard_post.obj` · Furniture<br>`25.05079°N, 121.51725°E` · `(+0.24, -3.31)` |
| ![Galvanized Sidewalk Guardrail (人行道防護欄杆)](../render/current-images/verify_prop_barrier_rail.png)<br>**Galvanized Sidewalk Guardrail (人行道防護欄杆)**<br>`street_barrier_rail.obj` · Furniture<br>`25.04816°N, 121.51006°E` · `(-7.01, -0.37)` | ![Crimson Taipei Fire Hydrant (消防栓)](../render/current-images/verify_prop_hydrant.png)<br>**Crimson Taipei Fire Hydrant (消防栓)**<br>`hydrant_taipei.obj` · Utility<br>`25.05329°N, 121.51386°E` · `(-3.19, -6.07)` |
| ![Red & Green Twin Post Mailbox (雙色郵筒)](../render/current-images/verify_prop_postbox.png)<br>**Red & Green Twin Post Mailbox (雙色郵筒)**<br>`postbox_taipei.obj` · Furniture<br>`25.04214°N, 121.50762°E` · `(-9.44, +6.31)` | ![Dual-Compartment Sidewalk Trash Bin (雙格分類垃圾桶)](../render/current-images/verify_prop_trash_bin.png)<br>**Dual-Compartment Sidewalk Trash Bin (雙格分類垃圾桶)**<br>`trash_bin_taipei.obj` · Furniture<br>`25.04200°N, 121.53294°E` · `(+16.11, +6.37)` |
| ![Sage-Green Sidewalk Transformer Cabinet (台電變電箱)](../render/current-images/verify_prop_utility_box.png)<br>**Sage-Green Sidewalk Transformer Cabinet (台電變電箱)**<br>`utility_box_taipei.obj` · Utility<br>`25.05030°N, 121.50688°E` · `(-10.22, -2.73)` | ![Wood-Slat & Cast-Iron Park Bench (公園長椅)](../render/current-images/verify_prop_park_bench.png)<br>**Wood-Slat & Cast-Iron Park Bench (公園長椅)**<br>`park_bench_taipei.obj` · Furniture<br>`25.03497°N, 121.52335°E` · `(+6.46, +14.19)` |
| ![Octagonal Taiwanese Park Gazebo (公園八角涼亭)](../render/current-images/verify_prop_park_pavilion.png)<br>**Octagonal Taiwanese Park Gazebo (公園八角涼亭)**<br>`park_pavilion_unit.obj` · Park<br>`25.04770°N, 121.51291°E` · `(-4.13, +0.13)` |  |

#### F. Civic, Religious, Parking & Address Frontages (8 views)

| View | View |
| :---: | :---: |
| ![Brick & Granite School Gate (學校校門)](../render/current-images/verify_prop_school_gate.png)<br>**Brick & Granite School Gate (學校校門)**<br>`civic_school_gate.obj` · Civic<br>`25.04124°N, 121.52078°E` · `(+3.84, +7.25)` | ![Hospital Cross Totem & Drop-Off Canopy (醫院標誌雨庇)](../render/current-images/verify_prop_hospital_sign.png)<br>**Hospital Cross Totem & Drop-Off Canopy (醫院標誌雨庇)**<br>`civic_hospital_sign.obj` · Civic<br>`25.05050°N, 121.50973°E` · `(-7.35, -2.96)` |
| ![Police Station Beacon Totem & Header (警察局標誌燈柱)](../render/current-images/verify_prop_police_totem.png)<br>**Police Station Beacon Totem & Header (警察局標誌燈柱)**<br>`civic_police_totem.obj` · Civic<br>`25.04429°N, 121.51014°E` · `(-6.90, +3.92)` | ![Crimson Fire Station Bay Portal (消防隊車庫門面)](../render/current-images/verify_prop_fire_bay.png)<br>**Crimson Fire Station Bay Portal (消防隊車庫門面)**<br>`civic_fire_bay.obj` · Civic<br>`25.06144°N, 121.51371°E` · `(-3.38, -15.09)` |
| ![Accessible Elder-Care Center Canopy (長照日照中心雨庇)](../render/current-images/verify_prop_elder_care.png)<br>**Accessible Elder-Care Center Canopy (長照日照中心雨庇)**<br>`civic_elder_care_canopy.obj` · Civic<br>`25.06066°N, 121.51153°E` · `(-5.57, -14.22)` | ![Underground Parking Ramp Portal (地下停車場入口)](../render/current-images/verify_prop_underground_parking.png)<br>**Underground Parking Ramp Portal (地下停車場入口)**<br>`underground_parking_entry.obj` · Parking<br>`25.04711°N, 121.51641°E` · `(-0.59, +0.77)` |
| ![Christian Church Entrance Frontage & Cross (教會入口立面)](../render/current-images/verify_prop_church_facade.png)<br>**Christian Church Entrance Frontage & Cross (教會入口立面)**<br>`civic_church_facade.obj` · Civic<br>`25.03872°N, 121.50544°E` · `(-11.63, +10.10)` | ![Taipei Emerald-Green Enamel Doorplate (臺北市綠底門牌)](../render/current-images/verify_prop_doorplate_tw.png)<br>**Taipei Emerald-Green Enamel Doorplate (臺北市綠底門牌)**<br>`doorplate_taipei_green.obj` · Address<br>`25.05017°N, 121.51704°E` · `(+0.03, -2.63)` |

#### G. Commercial Storefronts, Architectural & Rooftop Props (11 views)

| View | View |
| :---: | :---: |
| ![Taipei Qilou Covered Arcade Bay (騎樓店面單元)](../render/current-images/verify_prop_qilou_arcade.png)<br>**Taipei Qilou Covered Arcade Bay (騎樓店面單元)**<br>`shopfront_arcade_unit.obj` · Architecture<br>`25.04709°N, 121.52225°E` · `(+5.30, +0.76)` | ![Striped Retractable Storefront Awning (條紋遮雨棚)](../render/current-images/verify_prop_shop_awning.png)<br>**Striped Retractable Storefront Awning (條紋遮雨棚)**<br>`shop_awning_unit.obj` · Commercial<br>`25.05063°N, 121.51788°E` · `(+0.87, -3.14)` |
| ![Generic Tri-Stripe Convenience Store Fascia (超商招牌)](../render/current-images/verify_prop_store_conv.png)<br>**Generic Tri-Stripe Convenience Store Fascia (超商招牌)**<br>`storefront_convenience.obj` · Commercial<br>`25.04992°N, 121.52093°E` · `(+3.95, -2.37)` | ![Generic Pharmacy Fascia with Cross Relief (藥局招牌)](../render/current-images/verify_prop_store_pharm.png)<br>**Generic Pharmacy Fascia with Cross Relief (藥局招牌)**<br>`storefront_pharmacy.obj` · Commercial<br>`25.04472°N, 121.51723°E` · `(+0.24, +3.41)` |
| ![Architectural Navy & Gold Bank Fascia (銀行招牌)](../render/current-images/verify_prop_store_bank.png)<br>**Architectural Navy & Gold Bank Fascia (銀行招牌)**<br>`storefront_bank_fascia.obj` · Commercial<br>`25.04310°N, 121.51944°E` · `(+2.48, +5.20)` | ![Horizontal 1F Commercial Fascia Sign (橫式店面招牌)](../render/current-images/verify_prop_sign_horiz.png)<br>**Horizontal 1F Commercial Fascia Sign (橫式店面招牌)**<br>`storefront_sign_horiz.obj` · Commercial<br>`25.04423°N, 121.51962°E` · `(+2.66, +3.94)` |
| ![Projecting Vertical Backlit Signboard & Frame (直立式燈箱招牌)](../render/current-images/verify_prop_sign_vert.png)<br>**Projecting Vertical Backlit Signboard & Frame (直立式燈箱招牌)**<br>`vertical_sign_unit.obj`, `vertical_sign_frame.obj` · Commercial<br>`25.05005°N, 121.51917°E` · `(+2.18, -2.50)` | ![Apartment Balcony Bay & Split-AC Condenser (陽台+冷氣室外機)](../render/current-images/verify_prop_balcony_ac.png)<br>**Apartment Balcony Bay & Split-AC Condenser (陽台+冷氣室外機)**<br>`balcony_bay_unit.obj`, `ac_unit_taipei.obj` · Architecture<br>`25.04952°N, 121.51788°E` · `(+0.88, -1.91)` |
| ![Doorstep Potted-Plant Cluster (騎樓/門前盆栽組)](../render/current-images/verify_prop_potted_plants.png)<br>**Doorstep Potted-Plant Cluster (騎樓/門前盆栽組)**<br>`potted_plants_tw.obj` · Street Prop<br>`25.05087°N, 121.51750°E` · `(+0.49, -3.40)` | ![Stainless Rooftop Water Tank (不鏽鋼水塔)](../render/current-images/verify_prop_water_tank.png)<br>**Stainless Rooftop Water Tank (不鏽鋼水塔)**<br>`rooftop_water_tank.obj` · Rooftop<br>`25.04805°N, 121.51573°E` · `(-1.28, -0.27)` |
| ![Commercial Rooftop Chiller & Cooling Fans (屋頂冰水冷氣主機)](../render/current-images/verify_prop_rooftop_hvac.png)<br>**Commercial Rooftop Chiller & Cooling Fans (屋頂冰水冷氣主機)**<br>`rooftop_hvac_unit.obj` · Rooftop<br>`25.04947°N, 121.51944°E` · `(+2.45, -1.86)` |  |

#### H. Trees & Urban Greenery (4 views)

| View | View |
| :---: | :---: |
| ![Composite Taipei Banyan Boulevard Tree (榕樹行道樹)](../render/current-images/verify_prop_tree_banyan.png)<br>**Composite Taipei Banyan Boulevard Tree (榕樹行道樹)**<br>`tree_banyan_assembly.obj` · Greenery<br>`25.05074°N, 121.51368°E` · `(-3.36, -3.25)` | ![Tall Boulevard Camphor Tree (樟樹)](../render/current-images/verify_prop_tree_camphor.png)<br>**Tall Boulevard Camphor Tree (樟樹)**<br>`tree_camphor_tall.obj` · Greenery<br>`25.04756°N, 121.51368°E` · `(-3.34, +0.28)` |
| ![Taipei Royal Palm Boulevard Tree (大王椰子)](../render/current-images/verify_prop_tree_palm.png)<br>**Taipei Royal Palm Boulevard Tree (大王椰子)**<br>`tree_palm_taipei.obj` · Greenery<br>`25.05379°N, 121.51162°E` · `(-5.45, -6.61)` | ![Granite Median / Sidewalk Shrub Planter (花台綠籬)](../render/current-images/verify_prop_planter_hedge.png)<br>**Granite Median / Sidewalk Shrub Planter (花台綠籬)**<br>`planter_hedge_unit.obj` · Greenery<br>`25.04498°N, 121.51954°E` · `(+2.58, +3.11)` |

#### I. Chained-Brand Storefronts & Service Stations (Zero-Trademark) (11 views)

| View | View |
| :---: | :---: |
| ![Blue/White/Green Convenience Store Fascia (藍白綠超商招牌)](../render/current-images/verify_brand_cvs_bluegreen.png)<br>**Blue/White/Green Convenience Store Fascia (藍白綠超商招牌)**<br>`storefront_cvs_bluegreen.obj` · OSM Brand<br>`25.04977°N, 121.52664°E` · `(+9.72, -2.22)` | ![Crimson/White Convenience Store Fascia (紅白超商招牌)](../render/current-images/verify_brand_cvs_redwhite.png)<br>**Crimson/White Convenience Store Fascia (紅白超商招牌)**<br>`storefront_cvs_redwhite.obj` · OSM Brand<br>`25.04330°N, 121.52468°E` · `(+7.77, +4.96)` |
| ![Royal-Blue Supermarket Fascia (藍底超市招牌)](../render/current-images/verify_brand_supermarket.png)<br>**Royal-Blue Supermarket Fascia (藍底超市招牌)**<br>`storefront_supermarket.obj` · OSM Brand<br>`25.05690°N, 121.51303°E` · `(-4.04, -10.06)` | ![Coral/White Drugstore Fascia (珊瑚紅藥妝招牌)](../render/current-images/verify_brand_drugstore_coral.png)<br>**Coral/White Drugstore Fascia (珊瑚紅藥妝招牌)**<br>`storefront_drugstore_coral.obj` · OSM Brand<br>`25.04653°N, 121.51784°E` · `(+0.85, +1.41)` |
| ![Forest-Green Coffee Chain Fascia (森林綠咖啡招牌)](../render/current-images/verify_brand_cafe_green.png)<br>**Forest-Green Coffee Chain Fascia (森林綠咖啡招牌)**<br>`storefront_cafe_green.obj` · OSM Brand<br>`25.04606°N, 121.51412°E` · `(-2.90, +1.94)` | ![Amber/Espresso Coffee Chain Fascia (琥珀咖啡招牌)](../render/current-images/verify_brand_cafe_amber.png)<br>**Amber/Espresso Coffee Chain Fascia (琥珀咖啡招牌)**<br>`storefront_cafe_amber.obj` · OSM Brand<br>`25.05030°N, 121.51994°E` · `(+2.96, -2.78)` |
| ![Yellow/Navy Hand-Shaken Tea Fascia (黃藍手搖飲招牌)](../render/current-images/verify_brand_tea_shop.png)<br>**Yellow/Navy Hand-Shaken Tea Fascia (黃藍手搖飲招牌)**<br>`storefront_tea_shop.obj` · OSM Brand<br>`25.04213°N, 121.51178°E` · `(-5.26, +6.23)` | ![Crimson/Gold Fast-Food Fascia (紅金速食招牌)](../render/current-images/verify_brand_fastfood.png)<br>**Crimson/Gold Fast-Food Fascia (紅金速食招牌)**<br>`storefront_fastfood.obj` · OSM Brand<br>`25.04660°N, 121.51791°E` · `(+0.92, +1.33)` |
| ![Terracotta/Cream Chain Eatery Fascia (陶紅連鎖餐飲招牌)](../render/current-images/verify_brand_eatery_chain.png)<br>**Terracotta/Cream Chain Eatery Fascia (陶紅連鎖餐飲招牌)**<br>`storefront_eatery_chain.obj` · OSM Brand<br>`25.04209°N, 121.50463°E` · `(-12.49, +6.32)` | ![Blue/Orange Telecom & 3C Chain Fascia (藍橘電信3C招牌)](../render/current-images/verify_brand_telecom_3c.png)<br>**Blue/Orange Telecom & 3C Chain Fascia (藍橘電信3C招牌)**<br>`storefront_telecom_3c.obj` · OSM Brand<br>`25.04476°N, 121.51698°E` · `(-0.02, +3.36)` |
| ![Taipei Service-Station Canopy & Twin Pump Islands (加油站雨棚與油島)](../render/current-images/verify_brand_fuel_canopy.png)<br>**Taipei Service-Station Canopy & Twin Pump Islands (加油站雨棚與油島)**<br>`fuel_canopy_tw.obj` · OSM Brand<br>`25.05090°N, 121.53026°E` · `(+13.36, -3.48)` |  |

*Composite sub-parts (assembled inside placed composites): `pole_base_plinth.obj`, `signal_lens.obj`, `street_lamp_arm.obj`, `street_lamp_pole.obj`, `street_sign_blade.obj`, `traffic_mast_cantilever.obj`, `traffic_signal_housing_3.obj`, `tree_canopy_unit.obj`, `tree_trunk_unit.obj`, `viaduct_pier_unit.obj`. Texture-first `RTG1` ground details (0 3D instances, baked in `ground_gen.cpp`): `drain_grate_unit.obj`, `lane_arrow_unit.obj`, `manhole_cover_unit.obj`, `tactile_tile_unit.obj`, `zebra_stripe_unit.obj`.*

---

## v0.36.0 — 2027-01-02

***Taipei transit & pedestrian infrastructure, visual road-sign/marking audit, texture-first ground cleanup & right-hand/one-way vehicle fixes:** expanded `assets/props/` from 81 to **86 reusable OBJ units** (`16,984` unique tris), fetched real OSM **pedestrian underpasses** (`data/taipei/osm/taipei_underpasses.json`, `661` raw → `544` portals), added **5 official Taipei Metro line accent colors** (`brown`, `red`, `green`, `orange`, `yellow` + `blue`) across `57` elevated stations with clerestory skylights & ground-level entry visors/totems, added **varied underground MRT exits** (`mrt_exit_box_canopy`, `mrt_exit_open_stair`, `mrt_exit_elevator` + refined `mrt_entrance_canopy`), grounded **`overpass_stair_tower.obj`** at free `layer=1` skybridge ends (`1,121` full / `811` showcase), placed **`ped_underpass_entry.obj`** portals (`293` full / `349` showcase), removed **all flat ground 3D props** (`0` instances; baked anti-aliased curbside storm-drain grates & circular manhole covers directly into `RTG1`), fixed **mirrored lane arrows/yield triangles/sign `-Z` handedness (`50`, `停`, `↰`, `↑`)**, added galvanized sign back plates & fixed oncoming sign facing vectors, and fixed **`oneway` / `oneway=-1` vehicle directions & right-hand lane rules**. `assets/taipei/taipei_city.rtb` (`showcase`, **`19.67 MB`**, `54,614` inst); `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`, **`14.89 MB`**, **`333,721`** inst).*

### Nanjing Fuxing — Brown Wenhu Line Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station v0.36.0](../render/current-images/taipei_mrt_station.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=67.31 s`).
* **Showcases:** Official **brown Wenhu Line** accent band on Nanjing Fuxing elevated station, raised clerestory roof skylight, street-level glass entrance shaft & totem, `UGuideway`, `1.15 m` pier collar, terracotta urban bike lane, and oncoming raked-windshield SUV in right-hand lane.

### Ximending — Verified MOTC Markings, Texture Manhole & Right-Hand Traffic (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending v0.36.0](../render/current-images/taipei_ximending.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=49.98 s`).
* **Showcases:** Yellow tapering V-nose channelizing chevrons (`槽化線`), inverted white yield triangles (`讓路線`), corrected left-turn lane arrow curving LEFT, centered `禁行機車` stencil, **texture-baked circular manhole cover** (`zero z-fighting`), oncoming yellow taxi (`小黃`) & outer-lane scooter.

### Zhongxiao E Rd Sec. 4 — Refuge Island & Hazard Chevron Post (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East v0.36.0](../render/current-images/taipei_zhongxiao_east.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=53.02 s`).
* **Showcases:** Foreground Taipei pedestrian refuge island (`行人庇護島`) topped with `sign_chevron_hazard_tw.obj` & amber reflector, zero flat ground 3D decals, and crisp crosswalk curb termination.

---

## v0.35.0 — 2027-01-02

***Official Taiwan/Taipei urban, traffic, infrastructure, civic lower-bound, commercial zoning & street-photo rules:** expanded `assets/props/` from 56 to **81 reusable OBJ units** (`15,378` unique tris, `348,835` city-wide instances across `125,952` buildings, `6,852` road signs), added **complete MOTC road markings** (Art. 159/159-1/163/165/167/168/169/170/171/172/173/174-2/177/178/185/188/190/191), **11 statutory MOTC road signs** (Warning/Regulatory/Guide/Auxiliary), **5 causal street-photo props** (convex mirrors, signal controller boxes, orange delineators, speed cameras, doorstep potted plants), **Taipei pedestrian refuge islands (`行人庇護島`)**, **`4.0 m` riverside bikeways**, **Art. 38 rooftop parapets & Art. 243 high-rise mid-tower bands**, **MRT half-height glass PSDs & `1.15 m` pier anti-collision collars**, **2-pass statutory civic lower-bound backfill**, **O(1) 9-archetype commercial zoning scorer** (`n=17,782`), **Art. 111 `5 m` hydrant / `10 m` bus-stop no-parking clearances**, and **`tools/sample_taipei_view.py` random city viewpoint sampler**. Full spec, open-data availability matrix, real-world violation gaps, lostland facilities & causal catalog live in [`TAIPEI_URBAN_RULES.md`](TAIPEI_URBAN_RULES.md).*

### Zhongxiao E Rd Sec. 4 — Refuge Island, Hazard Chevrons & Commercial Corridor (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East v0.35.0](../render/current-images/taipei_zhongxiao_east.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=51.78 s`).
* **Showcases:** Foreground Taipei pedestrian refuge island (`行人庇護島`) topped with `sign_chevron_hazard_tw.obj` & amber reflector dividing emerald zebra crosswalk, street sign blade, balcony/AC bay, city bus clear of crosswalks, and zoned commercial vertical signs.

### Minsheng Community / Fujin St (`taipei_minsheng_fujin`, Afternoon Sun, 128 SPP)
![Taipei Minsheng Fujin v0.35.0](../render/current-images/taipei_minsheng_fujin.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `tri=1,126,730/1,850,000` (`render=36.01 s`).
* **Showcases:** Continuous green marked pedestrian walkway (`標線型人行道`) with `10 cm` white border & red curb, `>= 3.07 m` clear vertical sign above `qilou` arcade, neighborhood park gazebo (`涼亭`), dual-globe lamp, and faceted botanical trees.

### Elevated MRT Viaduct & Streetfront (`taipei_mrt_viaduct`, 128 SPP)
![Taipei MRT Viaduct v0.35.0](../render/current-images/taipei_mrt_viaduct.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `--ground-res 4096` (`render=40.80 s`).
* **Showcases:** `UGuideway` acoustic trough walls, `1.15 m` visible dark anti-collision pier collars, crisp red curb line, and commercial fascia mounted proud (`0.0370`) on `shopfront_arcade_unit.obj` with zero z-fighting.

### Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge v0.35.0](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `tri=1,418,162/1,850,000` (`render=24.63 s`).
* **Showcases:** `4.0 m` riverside bikeway widening across Keelung River park, Grand Hotel & red-cable Dazhi Bridge arch, and open floodway corridor (see `TAIPEI_URBAN_RULES.md` §9 for future lostland facilities).

---

## v0.34.0 — 2027-01-02

***4 new iconic Taipei viewpoints + 12 new reusable Taipei 3D props + 2 iterations of generic city-wide visual realism & performance fixes:** expanded `assets/props/` from 44 to **56 reusable OBJ units** (`12,610` unique tris, `326,889` city-wide instances across `125,952` buildings), added **anti-aliased `0.60 m` granite sidewalks**, **crosswalk-masked red curbs**, **Taipei scooter waiting boxes (`機車停等區`)**, **green marked residential walkways (`標線型人行道`)**, **sky-reflecting daytime architectural glass**, **flat-faceted botanical tree crowns (`_add_foliage_clump`)**, **raked-windshield sedans/taxis/SUVs (`_add_trapezoid_x`)**, **curb-aligned lean 4-scooter rows**, **metric `solid_grid` prop clearance**, **flush wall-mounted shophouse awnings**, and **tightened angular/distance TLAS culling** (`street_detail`: `42.51 s → 35.40 s`; `taipei_dome`: `62.05 s → 37.98 s`). `build/taipei/taipei_city.rtp` (**`14.76 MB`**, `43.78 MB` raw, **`326,889` instances**); `assets/taipei/taipei_city.rtb` (**`19.24 MB`**, `67.32 MB` raw, **`577,968` tris**, **`9,115` inst**); **29 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Ren'ai Rd Sec. 4 & Dunhua S Rd Grand Boulevard (`taipei_renai_roundabout`, Afternoon Sun, 128 SPP)
![Taipei Renai Roundabout](../render/current-images/taipei_renai_roundabout.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,399,934/1,850,000`, `inst=11,357/345,652` in **`43.13 s`** (`render=46.60 s`).
* **Showcases:** Wide divided grand boulevard crosswalks, scooter waiting box, emerald crosswalks with crosswalk-masked red curbs, cantilever traffic masts & bilingual signs, royal palms, banyan/camphor canopies, sky-reflecting towers, buses, SUVs, and hydrants.

### Zhongxiao E Rd Sec. 4 Commercial Shopping Corridor (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East](../render/current-images/taipei_zhongxiao_east.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,351,272/1,850,000`, `inst=10,978/345,652` in **`44.03 s`** (`render=47.55 s`).
* **Showcases:** Commercial corridor lined with horizontal fascia signs, vertical backlit signboards, balconies, pedestrian sidewalk guardrails, city bus clear of crosswalks, and crisp red curb terminations.

### Minsheng Community / Fujin St Leafy Residential Street (`taipei_minsheng_fujin`, Afternoon Sun, 128 SPP)
![Taipei Minsheng Fujin](../render/current-images/taipei_minsheng_fujin.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,060,820/1,850,000`, `inst=9,169/345,652` in **`36.75 s`** (`render=39.93 s`).
* **Showcases:** Unobstructed residential street view featuring Taipei green marked pedestrian walkway (`標線型人行道`), storefront arcade & vertical signs, neighborhood park with octagonal crimson-and-terracotta gazebo (`涼亭`), dual-globe park lamp, royal palm, and faceted botanical banyan/camphor trees.

### Civic Boulevard Elevated Expressway & Viaduct Canyon (`taipei_civic_blvd`, Afternoon Sun, 128 SPP)
![Taipei Civic Blvd](../render/current-images/taipei_civic_blvd.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,487,863/1,850,000`, `inst=8,498/345,652` in **`61.60 s`** (`render=64.78 s`).
* **Showcases:** Elevated Civic Blvd concrete expressway viaduct on hammerhead piers spanning above the surface frontage road, emerald crosswalk, yellow tactile tiles, reflective bollards, cantilever traffic signals, raked-windshield SUV, and storefronts clear of street trees.

### Taipei Dome & Guangfu S Rd (`taipei_dome`, Afternoon Sun, 128 SPP)
![Taipei Dome](../render/current-images/taipei_dome.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,357,527/1,850,000`, `inst=8,071/345,652` in **`34.74 s`** (`render=37.98 s`, `-39%` after TLAS culling tuning).
* **Showcases:** Smooth titanium elliptical Taipei Dome, raked-windshield navy SUV (`suv_van_taipei.obj`), royal palm (`tree_palm_taipei.obj`), faceted camphor/banyan trees, clean anti-aliased median pavers, and no inner-median red curb stripe.

### Nanjing E & Songjiang (Zhongshan) (`taipei_zhongshan_street`, Afternoon Sun, 128 SPP)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,843,987/1,850,000`, `inst=13,703/345,652` in **`50.86 s`** (`render=54.47 s`).
* **Showcases:** Crosswalk-masked red curbs (zero L-corner overlap), striped retractable storefront awnings (`shop_awning_unit.obj`), sky-reflecting daytime glass, vertical signs, balconies, and clean faceted trees.

### Ximending Exit 6 & Hanzhong St Pedestrian Plaza (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending Plaza](../render/current-images/taipei_ximending.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,089,150/1,850,000`, `inst=12,522/345,652` in **`46.85 s`** (`render=50.16 s`).
* **Showcases:** Anti-aliased `0.60 m` granite sidewalks (zero Moiré), raked-windshield yellow taxi, scooter, storefront arcades, horizontal fascia signs, and projecting vertical signs.

### Dihua Street Sec 1 — Historic Shophouse Corridor (`taipei_dihua_street`, Afternoon Sun, 128 SPP)
![Taipei Dihua Street](../render/current-images/taipei_dihua_street.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,284,298/1,850,000`, `inst=12,499/345,652` in **`35.10 s`** (`render=38.68 s`).
* **Showcases:** Curb-aligned lean 4-scooter row (`scooter_row_taipei.obj`) parked outside the driving lane with taillights facing the street, green marked pedestrian walkway (`標線型人行道`), toned urban courtyard stone, and crisp red curb line.

---

## v0.20.0 — 2027-01-01

***4 new iconic Taipei viewpoints + micro-sliver building filter + fair 2-round park canopy + smooth curved landmark shells + 2 heritage landmarks:** eliminated **2,280** tall toothpick/micro-sliver OSM buildings city-wide (`128,358 → 126,078`), distributed **24,000** shade trees across **all 1,584** real OSM parks (fair Round-1 seed + Round-2 mega-park top-up), added exact per-vertex outward normals to **TPAC**'s cantilevered silver orb and a **32×4 smooth titanium elliptical Taipei Dome**, and added **Sun Yat-sen Memorial Hall** + **Bangka Longshan Temple**. `build/taipei/taipei_city.rtp` (**`13.43 MB`**, **`126,078` buildings**, **`230,577` instances**); `assets/taipei/taipei_city.rtb` (**`16.42 MB`**, **`506,637` tris**); **25 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Sun Yat-sen Memorial Hall Plaza Toward Taipei 101 (`taipei_sys_memorial`, Afternoon Sun, 128 SPP)
![Taipei Sun Yat-sen Memorial Hall](../render/current-images/taipei_sys_memorial.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,188,426/1,850,000`, `inst=9,646/248,724` in **`26.08 s`** (`total=28.37 s`).
* **Showcases:** Wang Da-hong modernist granite plinth, white concrete colonnade, sweeping golden-yellow upturned palace roof, NW reflecting pool, Chungshan Cultural Park shade trees, Xinyi towers & Taipei 101 behind — **zero** toothpick sliver pillars.

### Taipei Dome & Guangfu S Rd (`taipei_dome`, Afternoon Sun, 128 SPP)
![Taipei Dome](../render/current-images/taipei_dome.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,159,324/1,850,000`, `inst=9,851/248,724` in **`4.90 s`** (`total=7.03 s`).
* **Showcases:** Silky-smooth **32-segment × 4-ring titanium-silver elliptical Taipei Dome** with exact ellipsoidal vertex normals (zero polygonal faceting!), brick-red bike lane, red curb lines, banyan street trees, and Xinyi skyline.

### Bihu Park Lake & Neihu Hillside Residences (`taipei_bihu_park`, Afternoon Sun, 128 SPP)
![Taipei Bihu Park](../render/current-images/taipei_bihu_park.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=500,859/1,850,000`, `inst=3,539/248,724` in **`4.14 s`** (`total=5.41 s`).
* **Showcases:** Inland lake (`~15.5 m`) reflecting lush Round-1/Round-2 park trees along the far shoreline against Neihu foothills with zero flooded buildings.

### Bangka Park & Longshan Temple (`taipei_longshan_temple`, Afternoon Sun, 128 SPP)
![Taipei Longshan Temple](../render/current-images/taipei_longshan_temple.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,422,502/1,850,000`, `inst=12,973/248,724` in **`5.86 s`** (`total=7.86 s`).
* **Showcases:** Vermilion & golden-terracotta Bangka Longshan Temple rising cleanly across tree-shaded Bangka Park in historic Wanhua.

### Jiantan MRT & Taipei Performing Arts Center — Smooth Chrome Orb (`taipei_jiantan_shilin`, Afternoon Sun, 128 SPP)
![Taipei Jiantan Shilin](../render/current-images/taipei_jiantan_shilin.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=635,570/1,850,000`, `inst=7,124/248,724` in **`22.81 s`** (`total=26.26 s`).
* **Showcases:** Upgraded **mirror-smooth** radial-normal cantilevered TPAC silver sphere cleanly reflecting sky and plaza beside Jiantan MRT Station.

### Daan Forest Park — Regression Check (`taipei_daan_park`, Afternoon Sun, 128 SPP)
![Taipei Daan Forest Park](../render/current-images/taipei_daan_park.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,756,715/1,850,000`, `inst=11,418/248,724` in **`5.65 s`** (`total=8.09 s`).

---

## v0.19.0 — 2027-01-01

***4 new iconic Taipei viewpoints + cross-district building dedup + cross-slope grounding + ICAO runways + startup speedup:** eliminated **63,512** duplicate/flooded buildings (`191,870 → 128,358`) via nearest-center `_district_owns_point()` and `_building_in_water()`, corrected the **Xindian River** 9-point centerline, populated ALL `tertiary` (`hw_class == 2`) boulevards (**220,577** prop instances), added generic **ICAO airport runway & airfield turf** (`hw_class == 7`), fixed cross-slope prop/vehicle grounding (`mesh_y` at exact `(x, z)` synced to `taipei_ground.rtg` `255×255` DEM), moved **TPAC** to exact real-life coordinates `(25.08500, 121.52417)` with cantilevered smooth silver sphere (`segs=24, rings=14`), and achieved **5.7× faster `.rtp` load** (`build_initial_lod=false`) + **3.8× faster local detail rasterization**. `build/taipei/taipei_city.rtp` (**`13.32 MB`**, **`128,358` buildings**, **`220,577` instances**); `assets/taipei/taipei_city.rtb` (**`16.28 MB`**, **`501,371` tris**); **21 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Jiantan MRT & Taipei Performing Arts Center — Shilin (`taipei_jiantan_shilin`, Afternoon Sun, 128 SPP)
![Taipei Jiantan Shilin](../render/current-images/taipei_jiantan_shilin.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=635,748/1,850,000`, `inst=6,229/238,724` in **`18.50 s`** (`total=20.49 s`).
* **Showcases:** Unobstructed Red Line MRT viaduct & Jiantan Station sweeping beside the frosted-glass **TPAC** cube with its protruding cantilevered silver sphere, Shilin storefronts, glowing vertical signs, red curb lines, smooth sidewalk pavers, and Yangmingshan foothills.

### Songshan Airport Runway 10/28 — Airplane Alley (`taipei_airplane_alley`, Afternoon Sun, 128 SPP)
![Taipei Airplane Alley](../render/current-images/taipei_airplane_alley.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=5.18 s`** (`render=2.02 s`).
* **Showcases:** Generic ICAO `hw_class == 7` airport runway with green airfield safety turf, parallel concrete taxiway, crisp square-ended asphalt threshold, 8-bar piano keys, white edge lines, and twin aiming-point blocks.

### Guting Riverside Park & Xindian River Waterfront (`taipei_guting_xindian`, Afternoon Sun, 128 SPP)
![Taipei Guting Xindian](../render/current-images/taipei_guting_xindian.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=12.08 s`** (`render=7.73 s`).
* **Showcases:** Corrected 9-point Xindian River centerline restoring lush green Yonghe/Zhonghe riverside park lawns, with zero stray river-encroaching buildings after `_building_in_water()`.

### Dazhi Jingye 3rd Rd & Wenhu Line MRT (`taipei_miramar_dazhi`, Afternoon Sun, 128 SPP)
![Taipei Miramar Dazhi](../render/current-images/taipei_miramar_dazhi.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=13.36 s`** (`render=7.94 s`).
* **Showcases:** City-wide `tertiary` (`hw_class == 2`) boulevard population lining Jingye 3rd Rd with banyan trees, street lamps, bus stops, and yellow taxi toward Jiannan Mountain & Miramar Ferris Wheel.

### Dahu Park Lake & Neihu Foothills (`taipei_dahu_park`, Afternoon Sun, 128 SPP)
![Taipei Dahu Park Lake](../render/current-images/taipei_dahu_park.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=6.56 s`** (`render=4.33 s`).
* **Showcases:** Flooded shoreline buildings removed by `_building_in_water()`, preserving the clean reflective Dahu Lake basin, Wenhu Line MRT viaduct, and Neihu foothills.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=2.922`, `tri=1,844,077/1,850,000`, `inst=13,361/238,724` in **`6.89 s`** (`total=9.28 s`).
* **Showcases:** Clean deduplicated 12-district Taipei basin (`128,358` buildings), crisp Songshan Airport Runway 10/28 green corridor across mid-frame, Taipei Dome, Taipei 101, Xinyi skyline, and winding Tamsui/Keelung rivers.

---

## v0.18.0 — 2027-01-01

***4 new iconic real-life Taipei viewpoints + 6 generic city-wide realism & performance fixes:** un-buried all inland lakes/ponds above 14 m (conforming smoothly to terrain with tucked 60 cm stone collars), replaced blocky ground/turf hash noise with bilinear `smooth_noise2()`, added a `street_mode` road-overlap ownership mask, extended sidewalk pavers & red curbs to residential streets (`hw_class == 1`), fixed bright green rooftop parapet rims (`b.wall_mat` spandrel band), added universal carriageway clearance (`in_any_carriageway()`) + area-weighted mega-park canopy (**14,000** park trees; Daan Park `79 → 641`) + 3-tier retail/shophouse corridors (**10,000** facades), and sculpted a lean single-crown 11-tuft banyan BLAS (**`9,877` unique prop tris**) — cutting `taipei_street_view` to **`9.14 s`** @ 128 SPP (**44× faster** than unpruned nested clusters!). `build/taipei/taipei_city.rtp` (**`15.40 MB`**, **`191,870` buildings**, **`169,194` instances**); `assets/taipei/taipei_city.rtb` (**`14.54 MB`**, **`547,834` tris**); **17 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Daan Forest Park — Eco-Pond & Canopy Toward Taipei 101 (`taipei_daan_park`, Afternoon Sun, 128 SPP)
![Taipei Daan Forest Park](../render/current-images/taipei_daan_park.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.940`, `tri=1,840,046/1,850,000`, `inst=4,740/187,422` in **`16.94 s`**.
* **Showcases:** Flush eco-pond seated naturally in smooth emerald turf (zero floating shadow gap or tall pool wall), **641** smooth rounded banyan canopies across the park, elevated MRT viaduct, twin residential towers, and Taipei 101 framed between them.

### Dahu Park Lake & Neihu Foothills (`taipei_dahu_park`, Afternoon Sun, 128 SPP)
![Taipei Dahu Park Lake](../render/current-images/taipei_dahu_park.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=442,443/1,850,000`, `inst=2,168/187,422` in **`3.39 s`**.
* **Showcases:** Previously buried inland lake (`~19.7 m` elevation) restored cleanly across the entire basin reflecting the Wenhu Line MRT viaduct and lush Neihu foothills beside the lakeside path & red curb line.

### Ximending Exit 6 & Hanzhong St Pedestrian Plaza (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending Plaza](../render/current-images/taipei_ximending.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,216,370/1,850,000`, `inst=9,983/187,422` in **`8.87 s`**.
* **Showcases:** Overlap-masked red curb & white shoulder lines (zero jagged V-seam across merging roads), carriageway-cleared street trees (zero trees inside asphalt), pure spandrel rooftop parapets (zero green waterproof rim bleed), emerald crosswalk, and smooth single-crown banyan foliage.

### Dihua Street Sec 1 — Historic Shophouse Corridor (`taipei_dihua_street`, Afternoon Sun, 128 SPP)
![Taipei Dihua Street](../render/current-images/taipei_dihua_street.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,525,236/1,850,000`, `inst=9,785/187,422` in **`11.61 s`**.
* **Showcases:** Smooth bilinear `smooth_noise2()` concrete ground (zero blocky 50 cm grid), narrow residential/historic street (`hw_class == 1`) with crisp red no-parking curb lines and running-bond sidewalk pavers, and clean matching stone rooftop parapets.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,388,927/1,850,000`, `inst=5,927/187,422` in **`9.14 s`**.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.362`, `tri=1,833,746/1,850,000`, `inst=140/174,952` in **`8.37 s`**.

---

## v0.17.0 — 2027-01-01

***4 new iconic Taipei views + heritage landmarks + 5 generic city-wide realism upgrades:** added **Liberty Square Paifang + National Concert Hall + National Theater + upgraded CKS Memorial Hall**, **Beimen (North Gate)**, **rose-granite pyramid Shin Kong Life Tower**, **Dadaocheng Wharf PIER5**, global layered RTG road rendering + intersection clearing, LOD 0 architectural rooftop parapets + OBB-aligned crowns, generic indirect-bounce emission clamping (`5.5`) + streetlight pools, upgraded 8 major river bridges (`2,046 tri`), **7,500** organic trees across all **1,584** real OSM parks, and curb-inset residential alley lamps/scooters. `build/taipei/taipei_city.rtp` (**`14.70 MB`**, **`191,870` buildings**, **`160,588` instances**); **13 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Liberty Square & Chiang Kai-shek Memorial Hall (`taipei_cks_memorial`, Afternoon Sun, 128 SPP)
![Taipei CKS Memorial](../render/current-images/taipei_cks_memorial.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Slender 5-bay white marble Liberty Square Paifang with glazed sapphire-blue roofs, twin crimson/gold-roof National Concert Hall & National Theater, sapphire octagonal CKS Memorial Hall rising center-frame on warm light-grey granite plaza, with Taipei 101 peeking over the distant skyline.

### Beimen (North Gate) & Shin Kong Life Tower (`taipei_beimen`, Afternoon Sun, 128 SPP)
![Taipei Beimen North Gate](../render/current-images/taipei_beimen.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `12.55 s`.
* **Showcases:** 1884 Qing Dynasty Beimen (andesite stone arch, weathered red-brick blockhouse, 3 symmetrical defensive windows, Minnan xieshan roof) on flush granite plaza framing rose-granite pyramid **Shin Kong Life Tower** and **Taipei Main Station** terracotta palace roof.

### Songren Rd Lane 253 — Iconic Alley View of Taipei 101 (`taipei_101_lane`, Blue-Hour Alley, 128 SPP)
![Taipei 101 Lane 253](../render/current-images/taipei_101_lane.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `blue_hour_alley` (`exposure 1.95`), `--ground-res 4096`, **`11.32 s`**.
* **Showcases:** Narrow residential lane framing glowing Taipei 101 dead-center under indigo twilight with curb-inset alley streetlamps and parked scooters.

### Dadaocheng Wharf & Tamsui River Sunset (`taipei_dadaocheng_sunset`, Dusk, 128 SPP)
![Taipei Dadaocheng Sunset](../render/current-images/taipei_dadaocheng_sunset.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`4.46 s`**.
* **Showcases:** Sleek PIER5 timber boardwalk with warm glowing shipping containers, upgraded **Zhongxiao Bridge** (asphalt deck, parapets, evenly spaced piers, dusk streetlights), gleaming Tamsui River sunset reflection, and zero stray riverbank buildings.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`6.34 s`**.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Afternoon Sun, 128 SPP)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Global layered RTG road rendering, concrete rooftop parapet coping rims, brick-red urban bike lanes, and emerald crosswalk.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Afternoon Sun, 128 SPP)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Rose-pink terracotta **Shin Kong Life Tower** anchoring the right skyline, **Taipei Main Station** terracotta palace roof on the left, clean crosswalks, MRT entrance, buses, and bollards.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue Hour, 128 SPP)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `blue_hour_twilight`, `--ground-res 4096`, **`23.73 s`**.
* **Showcases:** Generic indirect-bounce emission clamping (`min(em, 5.5)`) paired with high-output streetlight/arcade emitters.

---

## v0.16.0 — 2027-01-01

***Real-life Taipei photo-comparison fidelity pass & street-view TLAS speedup:** upgraded Taiwanese ceramic `二丁掛` facades + true story/bay UV scale, deep urban river water with flush seamless real OSM river multipolygons (`y_offset=0.016`), opaque deterministic park turf (zero overlap/`u_detail_tex`/halo seams), brick-red urban bike lanes vs charcoal riverside paths, Taipei Main Station double-eave terracotta palace roof, smooth radial-normal 4-cluster banyan foliage, vivid crimson Dazhi Bridge stay cables (`cable_w = 0.0110`), and clamped view-cone/angular prop culling (`q_inst`). `build/taipei/taipei_city.rtp` (**`14.24 MB`**, **`193,051` buildings**); `assets/taipei/taipei_city.rtb` (**`14.20 MB`**, `522,642` tris). Fast-iteration `official` profile renders at **128 SPP** (`final` preserves 512 SPP).*

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=2.989`, `tri=1,811,926/1,850,000`, `inst=12,983/150,298` in **`4.93 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Seamless Keelung River (no diagonal ribbon seam, flush bank at `y_offset=0.016`), uninterrupted Dajia Riverside Park lawn (no overlap seams or pale halos), and vivid top-to-bottom crimson Dazhi Bridge stay cables framing the Grand Hotel.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.384`, `tri=1,836,686/1,850,000`, `inst=145/150,298` in **`5.83 s`**.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,172,175/1,850,000`, `inst=6,381/150,298` in **`17.35 s`** (down from `~580 s` with unpruned dense banyan BLASes!).

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun, 128 SPP)
![Taipei MRT Viaduct](../render/current-images/taipei_mrt_viaduct.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,754,631/1,850,000`, `inst=13,794/150,298` in **`35.78 s`**.
* **Showcases:** Smooth radial-normal organic banyan foliage, brick-red urban bike lane, realistic `二丁掛` facade UV scale, and chamfered Wenhu Line viaduct + T-piers.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station](../render/current-images/taipei_mrt_station.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,773,065/1,850,000`, `inst=12,776/150,298` in **`16.31 s`**.

---

## v0.15.0 — 2027-01-01

***Real-life Dazhi Bridge (`釣竿式斜張橋`) + real OSM river/park multipolygons & cycleways + highway sound barrier texture + view-cone adaptive LOD & New Taipei rim:** `build/taipei/taipei_city.rtp` (**`14.07 MB`**, **`193,051` buildings** incl. **`7,684` New Taipei rim**, **`1,584` parks**, **`2,380` cycleways**, **`1,645` expressways w/ `taipei_sound_barrier`**, `tri_budget = 1,850,000`); `assets/taipei/taipei_city.rtb` (**`13.71 MB`**, `29,000` buildings). Fast-iteration `official` profile renders at **128 SPP** (`final` preserves 512 SPP).*

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=2.989`, `tri=1,817,044/1,850,000`, `inst=53,485/150,298` in **`4.72 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Real-life **white cantilevered fishing-rod pylon (`69.4 m`)** + **25 crimson-red single-plane fan stay cables**, Grand Hotel aligned behind, mown-turf Dajia Riverside Park lawn (zero buildings on grass!), and real OSM asphalt riverside bikeway beside the expressway.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.384`, `tri=1,841,804/1,850,000`, `bld_active=174,359` in **`8.34 s`**.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline, 128 SPP)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `q=0.384`, `tri=1,840,191/1,850,000`, `bld_active=173,770` in **`3.54 s`**.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station](../render/current-images/taipei_mrt_station.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,778,183/1,850,000`, `inst=45,090/150,298` in **`18.27 s`**.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,177,293/1,850,000`, `inst=27,532/150,298` in **`10.40 s`**.

---

## v0.14.0 — 2027-01-01

***Generic `SceneBlueprint` + `"RTP1"` parametric binary + multi-LOD adaptive triangle budget:** all **159,303** buildings, **8,906** sweeps, **18,167** piers, **61** elevated MRT stations, and the camera-adaptive warped DEM terrain are generated on the fly in C++23 with distance-based LODs, z-fighting 3D-vs-texture cutoff (`d <= 340 m` for low sidewalks/walls), angular-size prop culling, and binary-search `tri_budget = 1,500,000`. **`build/taipei/taipei_city.rtp` shrank `49.53 MB → 12.81 MB` (`3.87×` smaller!)**; showcase **`assets/taipei/taipei_city.rtb` is `12.22 MB` (`452,101` tris, `23,078` inst)**.*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtp` (`12.81 MB`, `q=0.740`, `tri=1,494,946/1,500,000`, `inst=6,097/149,148`) in **`32.50 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun)
![Taipei MRT Station](../render/current-images/taipei_mrt_station.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.495`, `tri=1,494,088/1,500,000`, `inst=7,263/149,148` in **`81.42 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun)
![Taipei MRT Viaduct](../render/current-images/taipei_mrt_viaduct.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.495`, `tri=1,493,615/1,500,000`, `inst=7,534/149,148` in **`124.16 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.573`, `tri=1,490,722/1,500,000`, `inst=8,391/149,148` in **`60.12 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=0.517`, `tri=1,482,822/1,500,000`, `inst=4,927/149,148` in **`20.62 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `q=0.651`, `tri=1,485,822/1,500,000`, `inst=4,503/149,148` in **`25.73 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.13.0 — 2027-01-01

***True 3D procedural `15 cm` raised sidewalks (granite curbs + barrier-free crosswalk ramps) + real OSM Taipei transit infrastructure:** **5,703** raised 3D arterial sidewalks, **61** elevated steel-and-glass MRT station halls (with royal-blue Metro fascia), **294** underground glass MRT entrances, **42** dedicated bus-lane median island stations, **4,012** smart E-paper solar bus stop poles, and curbside shelters (`full`: **2,345,785** packed tris, **149,148** TLAS/BLAS instances, **49.53 MB** RTB v3; `showcase`: **607,773** packed tris, **51,038** instances, **17.00 MB** RTB v3). Added **9th official 512 SPP view `taipei_mrt_station`** (Nanjing Fuxing elevated MRT station).*

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, New 9th View)
![Taipei MRT Station](../render/current-images/taipei_mrt_station.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,345,785 packed tris**, **1,606,287 SAH BVH nodes**, **149,148 TLAS/BLAS instances**, `tlas_root=1,501,628`, **89 deduplicated materials**, `49.53 MB` RTB v3) in **`66.63 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Procedural steel-and-glass Nanjing Fuxing elevated MRT station hall with royal-blue Metro fascia band & portal ribs, Wenhu Line viaduct + octagonal T-piers, red curb stripe, lane dashes, street lamps, banyan trees, and glowing `map_Ke` windows.

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun)
![Taipei MRT Viaduct](../render/current-images/taipei_mrt_viaduct.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`86.45 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Chamfered concrete U-guideway & receding hammerhead T-piers along Fuxing N Rd looking toward Nanjing Fuxing Station (Metro-blue fascia), scooter, banyan trees, and 3D raised granite-curb sidewalk.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`62.14 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Xinyi & Keelung intersection with real OSM glass bus shelter on the left sidewalk, 3D raised curbs, emerald zebra crosswalks, city bus, red traffic signals, `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`75.58 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Nanjing E Rd lined with real OSM backlit bus shelters & smart E-paper stop poles past the intersection, emerald crosswalk, red curb line, scooter, city bus, banyan trees, and red traffic signals.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`18.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`58.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.12.0 — 2027-01-01

***Generic C++23 on-the-fly 3D procedural geometry generator (`src/io/proc_mesh.{h,cpp}`) + real OSM elevated Taipei infrastructure:** replaced static `roads_3d.obj` with parametric `elevated_structures.scene` (`sweep` + quantized BLAS-instanced `pillar`): **1,647** elevated expressways (chamfered box-girder + parapets + acoustic sound barriers), **140** dual-track MRT viaducts (U-trough + steel rails), **1,121** pedestrian overpasses & covered Xinyi glass skywalks, **75** river floodwalls/levees, **209** raised boulevard medians, and **18,344** variable-height `hammerhead`/`portal`/`column` piers (`full`: **2,309,593** packed tris, **144,554** instances, **47.95 MB** RTB v3; `showcase`: **572,121** packed tris, **49,545** instances, **15.59 MB** RTB v3). Added **8th official 512 SPP view `taipei_mrt_viaduct`** (Wenhu Line elevated MRT viaduct along Fuxing N Rd) and solid-soffit `min_height` building skybridges.*

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, New 8th View)
![Taipei MRT Viaduct](../render/current-images/taipei_mrt_viaduct.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,309,593 packed tris**, **1,575,377 SAH BVH nodes**, **144,554 TLAS/BLAS instances**, `tlas_root=1,473,872`, **89 deduplicated materials**, `47.95 MB` RTB v3) in **`119.45 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Procedural concrete U-trough dual-track MRT guideway with acoustic walls, receding octagonal hammerhead T-piers with flared haunches & weathering collars seated flush on Fuxing N Rd, `7.8 cm/px` terrain-texture red curb + 30 cm running-bond sidewalk pavers, parked scooter, banyan trees, and `map_Ke` glowing windows.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`18.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Upgraded chamfered box-girder expressway with concrete parapets, white acoustic sound barriers, and variable-height piers seated cleanly down into the river meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`58.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **159,303** real OSM Taipei buildings across all 12 districts with visible elevated expressways, MRT viaducts, Xinyi skybridges, and river floodwalls over bare-earth basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`56.57 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Unobstructed Xinyi & Keelung intersection with `7.8 cm/px` terrain-texture roads, emerald zebra crosswalks, grounded city bus & scooter, red traffic signals, `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`62.80 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Unobstructed Zhongshan intersection with emerald crosswalk, red curb line, stainless bollard, parked scooter, city bus, banyan trees, red traffic signals, and waterproof green rooftops.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.11.0 — 2027-01-01

***Pure terrain-texture surface roads via a generic 2-level `RTG1` detail overlay (`u_detail_tex`, `u_detail_rect`, `u_detail_mat`, `320 m × 320 m @ 4096 px` = `7.8 cm/px`) + complete `--mode full` real OSM Taipei buildings (**159,303 buildings**, `2×` `v0.10.0`!):** zero 3D surface road/apron/sidewalk meshes (only elevated viaducts `layer >= 1` + **10,982** instanced hammerhead piers remain 3D), **136,000** TLAS/BLAS prop instances, generic OSM underground-building filtering (`location=underground` malls/MRT excluded while keeping hillside homes), `_point_in_poly_2d` sign fix, and parallelized Overpass/DEM fetching. Showcase RTB shrank `15.75 MB → 11.07 MB`.*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,171,923 packed tris**, **1,472,981 SAH BVH nodes**, **136,000 TLAS/BLAS prop instances**, `tlas_root=1,377,032`, **72 deduplicated materials**, `42.47 MB` RTB v3) in **`33.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute (`1.5×` faster than `v0.10.0`!).
* **Showcases:** Ultra-dense real OSM Taipei building coverage across all 12 districts over smooth terrain-texture roads and bare-earth basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `89.83 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Cleared far-left framing at Xinyi & Keelung, crisp `7.8 cm/px` terrain-texture roads with emerald zebra crosswalks on all sides, grounded bus/scooter, red traffic signals, glowing `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Blue-hour dusk over terrain-texture Xinyi & Keelung intersection with `map_Ke` glowing windows, glowing red traffic signals, bus headlights, and Taipei 101.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Fully unobstructed Zhongxiao W Rd & Guanqian Rd intersection (`站前地下街` underground mall cleanly filtered out!), Taipei Main Station roof, tactile paving & bollards, emerald crosswalk, red traffic signals, Shin Kong Life Tower, and receding boulevard trees/lamps.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`67.38 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Fully unobstructed generic intersection (`捷運松江南京站` underground station filtered out!), crisp emerald crosswalk, red curb line, stainless bollard, parked scooter, city bus, banyan trees, red traffic signals, and waterproof green rooftops.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`14.59 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Elevated expressway viaduct on concrete hammerhead piers meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Dusk Xinyi skyline over dense real OSM Taipei buildings and smooth terrain-texture basin roads.

---

## v0.10.0 — 2027-01-01

***Texture-first full Taipei road network overhaul (`hw_class 0–6` + elevated viaducts, `3,617.8 km` non-tunnel OSM roads):** baked double-yellow, dashed-lane, shoulder, red-curb, emerald crosswalk, and stop-bar markings directly into 6 `256×256` UV-mapped asphalt textures (**0 floating paint decal tris**, down from `139,574`), added **bare-earth morphological DTM filtering** (stripping SRTM 30 m skyscraper radar spikes), removed hardcoded vertical normals on sloped road triangles (eliminating pitch-black horizon bands), added **3D elevated expressway viaducts** with **11,062 instanced hammerhead piers** (`39` reusable OBJs), and parallelized `compress_rtb.py`, `bvh.cpp`, and `obj_loader.cpp` (`9.5×` faster `pack_rtb`).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**78,608 buildings**, **1,840,539 tris**, **1,280,615 SAH BVH nodes**, **124,530 TLAS/BLAS prop instances**, `tlas_root=1,193,092`, **76 deduplicated materials**, `41.44 MB` RTB v3) in **`50.69 s`** on native Windows Intel Iris Xe GL 4.3 Compute (`2.3×` faster than `v0.9.0`!).
* **Showcases:** Complete continuous 3D road grid (`hw_class 0–6`) + elevated viaducts across all 12 districts over bare-earth filtered Taipei Basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `63.64 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Flat realistic bare-earth grade (`15.1 m` vs old fake `34.5 m` SRTM spike!), zero black horizon walls, crisp texture-baked crosswalks/markings, grounded bus/sedan/scooter, red traffic signals, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `69.99 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Blue-hour dusk over flat Xinyi & Keelung intersection with `map_Ke` glowing windows, glowing red traffic signals, bus headlights, and Taipei 101.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`45.63 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Smooth terrain-conforming Zhongxiao W Rd & Guanqian Rd intersection with zero black wall or tabletop cliff, texture-baked emerald crosswalk & yellow tactile tile, Taipei Main Station eaves, red traffic signals, and receding boulevard trees/lamps.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `74.07 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Flat generic intersection generated automatically from OSM data with glowing emerald backlit sign + *qilou* arcade, crosswalks, scooter, city bus, and continuous boulevard.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`21.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **Elevated expressway viaduct on concrete hammerhead piers** with baked lane markings meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`23.71 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Dusk Xinyi skyline over the complete 3D Taipei street network and smooth bare-earth basin foreground.

---

## v0.9.0 — 2027-01-01

*Generic **2-level TLAS/BLAS BVH instancing** (`GpuInstance` 32 B, `RTB1` v3 across C++ GPU/CPU, WebGPU & WebGL 2) unlocking **116,057 city-wide reusable street prop instances** across **908 upgraded intersections** in all 12 Taipei districts (`+1.76 MB` compressed over `v0.7.0`!). Switched to `street_config.json` v4 (**zero `focus_intersections` / zero hardcoded prop coordinates**), planar world-space UVs on 24-gon intersection discs (eliminating radial asphalt streaking), generic 20 m road/apron urban-infill exclusion, sloped `arm_road_y`/`arm_sw_y` grounding, **4 composite prop assemblies** (`38` reusable OBJs), **native Windows WGL OpenGL 4.3 Compute `render_cli.exe`**, and **Intel VTune-driven CPU/GPU/loader optimizations** (2.2–2.5× faster 512 SPP street-view renders!). Added 7th official proof view **`taipei_zhongshan_street`** (Nanjing E Rd & Songjiang Rd, Zhongshan District).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**80,821 buildings**, **1,741,681 tris**, **1,203,122 SAH BVH nodes**, **116,057 TLAS/BLAS prop instances**, `tlas_root=1,121,451`, **74 deduplicated materials**, `37.72 MB` RTB v3) in `118.06 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** City-wide 2-level TLAS/BLAS streetscapes across all 12 districts with zero misplaced infill boxes on arterial roads or upgraded intersections, pixel-exact `map_Ke` emissive windows, and sculpted Xinyi skyline crowns.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `62.07 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.5×` faster than `v0.7.0`'s `154.10 s`!).
* **Showcases:** Crisp **planar-UV weathered asphalt** (zero radial streaking), watertight 24-gon apron & CCW corner plazas, emerald crosswalk, bollards, cantilever red traffic signals, distant street lamps & organic banyan trees, `map_Ke` curtain walls, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `75.25 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.1×` faster than `v0.7.0`'s `156.81 s`!).
* **Showcases:** Deep cobalt-to-apricot analytical twilight sky, pixel-aligned `map_Ke` emissive windows across curved glass curtain walls, glowing red traffic signals, emerald crosswalks, and Taipei 101 shining down the corridor.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `65.15 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.1×` faster than `v0.7.0`'s `134.72 s`!).
* **Showcases:** **Wide-open unobstructed boulevard** after generic road/apron infill exclusion removed the misplaced synthetic infill box — revealing tactile paving, stainless bollards, pedestrian countdown & cantilever red traffic signals, rows of banyan trees & street lamps, blue glass high-rises, and Shin Kong Life Tower.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, New 7th View — Zhongshan District)
![Taipei Zhongshan Street](../render/current-images/taipei_zhongshan_street.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `61.82 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **Third independent district with zero hardcoded prop coordinates** — identical generic city-wide quality generated automatically from OSM road data: planar-UV weathered asphalt, interlocking concrete pavers, stainless bollard, red curb line, emerald crosswalk, glowing emerald framed vertical sign + balcony + *qilou* arcade, cantilever red traffic signals, receding rows of street lamps & 18-tuft banyan trees, green low-floor Taipei city bus, and waterproof-green rooftops.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `41.06 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`) with 22 fan stay cables, rippled smooth-normal Keelung River, concrete floodwall levee, terracotta riverside bikeway, and two-tiered golden Grand Hotel framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `35.92 s` on native Windows Intel Iris Xe GL 4.3 Compute (`1.9×` faster than `v0.7.0`'s `67.34 s`!).
* **Showcases:** Iconic dusk skyline with pixel-aligned `map_Ke` emissive windows across Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, and Cathay Landmark over the city-wide 3D road network.

---

## v0.7.0 — 2027-01-01

*Generic PBR **`map_Ke` emissive texture maps** (`GpuMaterial` 64 B, `RTB1` v2 across C++ GPU/CPU, WebGPU & WebGL 2) replacing ALL floating window-patch quads with pixel-aligned `*_emissive.png` masks matching window mullions across all 82,025 buildings & Xinyi skyscrapers, **plus a 100% generic city-wide OSM road-network & procedural intersection engine** (`tools/taipei/road_network.py`, `2,697` merged intersections, `roads_3d.obj`, `street_config.json` v3, watertight 24-gon aprons + CCW corner sidewalk plazas, zero hardcoded prop coordinates). Added 6th official showcase view **`taipei_main_station_street`** (Zhongxiao W Rd & Guanqian Rd).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**82,025 buildings**, **1,797,667 tris**, **1,165,649 SAH BVH nodes**, **71 deduplicated materials**, `35.96 MB` RTB v2) in `112.96 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Pixel-exact `map_Ke` glowing windows across the entire 12-district basin with zero floating window patches, city-wide 3D arterial roads (`roads_3d.obj`), sculpted Xinyi skyline crowns, and Keelung River floodwalls.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `154.10 s` on Intel Iris Xe EGL GPU.
* **Showcases:** True-OSM-azimuth generic 4-way intersection with watertight 24-gon asphalt apron, CCW-sorted interlocking-paver corner sidewalk plazas, emerald-green crosswalks, waiting taxi & scooter queue, cantilever red traffic signals, `map_Ke` curtain walls, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `156.81 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Deep cobalt-to-apricot twilight sky with crisp pixel-aligned `map_Ke` emissive windows across curved glass curtain walls and mid-rise facades, glowing red traffic signals, waiting taxi & scooters, emerald crosswalks, and Taipei 101 centered.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, New 6th View)
![Taipei Main Station Street](../render/current-images/taipei_main_station_street.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `134.72 s` on Intel Iris Xe EGL GPU.
* **Showcases:** **Zero hardcoded prop coordinates** — identical procedural intersection quality generated automatically from OSM geometry at a completely different district/angle (`Taipei Main Station` left, Shin Kong Life Tower & commercial facades right), with watertight corner sidewalk plazas, tactile paving, stainless bollards, emerald crosswalk, pedestrian countdown & red traffic signals.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `39.22 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`) with 22 fan stay cables, rippled smooth-normal Keelung River, concrete floodwall levee, terracotta riverside bikeway, and two-tiered golden Grand Hotel framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `67.34 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Iconic dusk skyline showcasing **pixel-aligned `map_Ke` emissive windows** across Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, Cathay Landmark, and foreground towers — zero floating patches — plus curving city-wide `roads_3d.obj` in the basin below.

---

## v0.6.0 — 2027-01-01

*Strictly generic ray-tracer overhaul + real-photo Taipei City realism upgrade (P1–P4 + 5th Xiangshan Dusk showcase view): removed all scene-specific shader heuristics so effects live purely in portable `.obj`/`.mtl`/`.scene` data (emissive `taipei_window_lit`, `taipei_landmark_glow`, `taipei_landmark_beacon`, smooth-normal `vn` rippled river grids, rough Fresnel `Coat` asphalt). Added accurate **asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`)** with 22 fan stay cables & bridge-footprint exclusion, `RTG1` terracotta riverside bike paths & concrete floodwalls, sculpted Xinyi skyline crowns & two-tiered Grand Hotel, **34 reusable 1 cm-precision prop units** (`557` instances incl. overhead directional gantry, MRT entrance canopy, AC units, balconies, framed vertical signs, discrete 4-panel *qilou* LED ceilings, 18-tuft organic trees), and deterministic basin infill (**82,025 buildings**, **1,640,819 tris**).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**82,025 buildings**, **1,640,819 tris**, **75 deduplicated materials**) in `90.80 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Dense basin infill filling OSM gaps, golden-hour direct sun shadows, sculpted Xinyi CBD crowns with glowing uplights & red aviation beacons, terraced Grand Hotel across Keelung River, and riverside floodwalls/bikeways.

### Taipei City — Pedestrian Red-Light View (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `124.89 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Weathered mineral-gray `Coat` asphalt (`Pr 0.68`), realistic glass curtain walls, interlocking concrete pavers, yellow tactile ribs, emerald-green crosswalk backing strips, waiting scooter queue, yellow taxi, cantilever red traffic light + countdown timer, **overhead emerald directional gantry**, framed vertical signs, 18-tuft organic trees, and Taipei 101 to its red spire beacon.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `178.65 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Deep cobalt-to-apricot analytical twilight sky, **4 discrete recessed warm-LED ceiling light panels** inside the *qilou* (`騎樓`) arcade, **framed segmented backlit vertical signs**, Taipei 101 golden tiered lighting + red beacon, overhead directional gantry, and yellow taxi taillights shimmering across weathered asphalt.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `35.65 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Accurate **asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`)** with white box-girder deck, flared main pier, 22 taut fan stay cables, zero abutment building overlap, **rippled Keelung River** via smooth `.obj` vertex normals (`vn`), **concrete floodwall levee (`堤防`)**, **terracotta riverside bike path (`河濱自行車道`)**, riverside park trees, and the **two-tiered golden Grand Hotel** framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, New 5th View)
![Taipei Xiangshan Dusk](../render/current-images/taipei_xiangshan_twilight.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `73.68 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Iconic **Xiangshan (Elephant Mountain)** vantage framing **Taipei 101** golden tiered uplights & spire beacon, **Nan Shan Plaza** folded crystal peak, **Taipei Sky Tower**, **Fubon A25**, **Cathay Landmark**, and hundreds of pure-data `taipei_window_lit` interior windows across the dusk basin.

---

## v0.5.0 — 2027-01-01

*Real-reference Taipei streetscape overhaul: `256×256` procedural granular asphalt, interlocking `30 cm` concrete sidewalk pavers & granite curbs; **29 reusable 1 cm-precision prop units** (`5,955` unique tris, `324` instances, `69` deduplicated materials); iconic vehicles (yellow taxis, silver sedan, low-floor city bus), *qilou* (`騎樓`) arcades, backlit vertical projecting signs, YouBike 2.0 dock, emerald-green crosswalk backing strips, red curb lines, storm drains, manhole covers, lane arrows, digital countdown timer, organic 3-tone banyan trees, median hedges, and a **24-segment cable-stayed Dazhi Bridge**.*

### Taipei City — Pedestrian Red-Light View (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](../render/current-images/taipei_street_view.png)
* **Version:** `v0.5.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, full **71,389-building** `build/taipei/taipei_city.rtb` (**1,352,814 tris**, **845,809 SAH BVH nodes**, **69 deduplicated materials**, `23.49 MB`) in `101.68 s` on Intel Iris Xe EGL GPU.
* **Showcases:** True `1.70 m` SW sidewalk corner view at Xinyi Rd Sec. 4 & Keelung Rd with interlocking concrete pavers, granular asphalt, emerald-green crosswalk backing strips (`綠底行穿線`), yellow taxi (`小黃`), commuter scooter, crimson hydrant, stainless bollards, tactile ribs, recycling bin, cantilever traffic light with digital countdown timer + glowing red lens + emerald street sign, *qilou* arcades & backlit vertical signs, organic 3-tone banyan trees, and Taipei 101 framed to its spire.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](../render/current-images/taipei_street_twilight.png)
* **Version:** `v0.5.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `111.94 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Warm glowing ***qilou* (`騎樓`) arcade ceiling** & tinted glass storefront, interlocking sidewalk pavers, yellow taxi with glowing red taillights, low-floor Taipei city bus with amber route display, backlit vertical projecting signs, curved gooseneck LED streetlamp, 3-tone banyan tree, and full Taipei 101 silhouette against blue-hour twilight.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](../render/current-images/taipei_dazhi_bridge.png)
* **Version:** `v0.5.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `26.58 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Waterfront angle across the Fresnel-reflective Keelung River framing the smooth **24-segment crimson 3D box-rib arch + 16 taut white fan stay cables (`斜張鋼索`)** of **Dazhi Bridge (`大直橋`)**, **Grand Hotel (`圓山大飯店`)** directly under the arch, forested foothills, Songshan Airport, and cross-district reused promenade props.

* **Replay all shots:** `python3 tools/render_views.py --config assets/scenes/taipei_views.json --profile official --all` (or `make render-taipei-views`).
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**) · Terrain: Mapzen / Tilezen (NASA/USGS SRTM, GMTED2010, ETOPO1). See [DATA_LICENSES.md](DATA_LICENSES.md).

---

## v0.4.0 — 2027-01-01

*Modular reusable 1 cm-precision prop library (`assets/props/`, 19 units / `2,948` unique tris instanced `290×` via `ObjAssetCache` + `.scene` `include`, cutting deduplicated materials `137 → 52`), replayable JSON configs (`assets/scenes/taipei_views.json`, `tools/taipei/street_config.json`, `tools/render_views.py`), and CLI lighting overrides (`--sun/--sky/--haze/--sun-direct`).*

---

## v0.3.0 — 2027-01-01

*City-scale 8-bin SAH BVH (`stack[64]`, near-child-first traversal), `.rtb` (`RTB1`) prebuilt-SAH-BVH binary format (zlib + embedded PNG atlas), Direct Sun NEE shadows (`u_sun_direct`), Fresnel `Coat` glass/water (`MaterialType::Coat`), golden-hour sky & exponential distance haze (`u_sun_dir_haze`), 2-tier OBB urban fabric, and modular zero-dependency `tools/taipei/` open-data pipeline.*

### Taipei City (`taipei_city`)
![Taipei City](../render/current-images/taipei_city.png)
* **Version:** `v0.3.0` | **Settings (official render):** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **`--ground-res 4096`** on-the-fly synthesized ground/roads, rendered from full **71,389-building** `build/taipei/taipei_city.rtb` (**1,298,619 valid triangles**, **809,141 SAH BVH nodes**, 22.73 MB compressed) in 54.15 s on Intel Iris Xe EGL GPU.
* **Showcases:** Direct Sun NEE golden-hour shadows across the entire basin, **558 KB `RTG1` vector ground map** synthesizing **19,344 detailed OSM road ways** (motorways, ramps, arterials, medians, residential streets, alleys, roundabouts, lane markings, Songshan RWY 10/28) + 1,356 parks + green riverside parks (`河濱公園`) + forested SRTM `z=12` DEM hills **on the fly at 1K/2K/4K**, Fresnel-reflective rivers & glass towers, authentic Taipei rooftops (concrete + waterproof green paint), **9 real 3D bridges** (crimson Dazhi Bridge arch), and **15 trademark-free landmarks**.
* **Live Web Demo:** GitHub Pages (`web/index.html`) ships the compact **16,580-building** showcase (`assets/taipei/taipei_city.rtb`, **7.26 MB**, 341,972 tris, embedded 558 KB `RTG1` + prebuilt SAH BVH + 290 instanced street props) fetched in one request via **Load Real OSM**, with an interactive **Ground 1K / 2K / 4K** on-the-fly HTML5 `<canvas>` road-texture synthesizer; users can also drag-and-drop any `.rtb` (including the 22.79 MB full city!). `web/blogspot-embed.html` stays 100% self-contained.
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**) · Terrain: Mapzen / Tilezen (NASA/USGS SRTM, GMTED2010, ETOPO1). See [DATA_LICENSES.md](DATA_LICENSES.md).

---

## v0.2.0 — 2027-01-01

*Open/portable 3D asset pipeline (`.obj` / `.mtl` / `.png` / `.scene`), BVH triangle acceleration, shelf-packed `RGBA8` texture atlas, and Web drag-and-drop loading.*

### Crystal Shrine (`crystal_shrine`)
![Crystal Shrine](../render/current-images/crystal_shrine.png)
* **Version:** `v0.2.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **1,276 triangles (BVH)**
* **Showcases:** 4 portable Wavefront `.obj`/`.mtl` meshes (`shrine_floor`, `shrine_arch`, `torus_knot`, `crystal_gem`), 2 decoded 256×256 PNG textures (veined marble & walnut wood grain), smooth-shaded brushed-gold torus, faceted crystal refraction (`IOR 1.52`), and emissive arch bar light.

---

## v0.1.0 — 2026-12-31

*Initial C++23 zero-dependency GPU/CPU path tracer, multi-scene registry, and WebGPU/WebGL 2 preview.*

### Studio Spheres (`showcase`)
![Studio Spheres](../render/current-images/showcase.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Open sky sun reflection, brushed gold metal, dielectric glass (`IOR 1.5`), terracotta diffuse, and dual warm/cool emissive orbs.

### Prism Atrium (`cornell_orbs`)
![Prism Atrium](../render/current-images/cornell_orbs.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Enclosed crimson/emerald Cornell-style atrium using radius-60 bounding spheres (avoiding float32 acne), diffuse color bleeding, central crystal glass refraction (`IOR 1.52`), and chrome/gold reflections.

---

<!-- Template for appending future feature renders:
## vX.Y.Z — YYYY-MM-DD

*Short summary of what new rendering feature was added.*

### Scene Title (`preset_id`)
![Scene Title](../render/current-images/preset_id.png)
* **Version:** `vX.Y.Z` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Key lighting/material/geometry features demonstrated.
-->
