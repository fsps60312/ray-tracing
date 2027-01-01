# Render Gallery

Example renders generated headlessly from the exact same `ScenePreset` definitions and ACES filmic tone-mapping pipeline used by the native app (`make render-examples`).

---

## v0.36.0 — 2027-01-02

***Taipei transit & pedestrian infrastructure, visual road-sign/marking audit, texture-first ground cleanup & right-hand/one-way vehicle fixes:** expanded `assets/props/` from 81 to **86 reusable OBJ units** (`16,984` unique tris), fetched real OSM **pedestrian underpasses** (`data/taipei/osm/taipei_underpasses.json`, `661` raw → `544` portals), added **5 official Taipei Metro line accent colors** (`brown`, `red`, `green`, `orange`, `yellow` + `blue`) across `57` elevated stations with clerestory skylights & ground-level entry visors/totems, added **varied underground MRT exits** (`mrt_exit_box_canopy`, `mrt_exit_open_stair`, `mrt_exit_elevator` + refined `mrt_entrance_canopy`), grounded **`overpass_stair_tower.obj`** at free `layer=1` skybridge ends (`1,121` full / `811` showcase), placed **`ped_underpass_entry.obj`** portals (`293` full / `349` showcase), removed **all flat ground 3D props** (`0` instances; baked anti-aliased curbside storm-drain grates & circular manhole covers directly into `RTG1`), fixed **mirrored lane arrows/yield triangles/sign `-Z` handedness (`50`, `停`, `↰`, `↑`)**, added galvanized sign back plates & fixed oncoming sign facing vectors, and fixed **`oneway` / `oneway=-1` vehicle directions & right-hand lane rules**. `assets/taipei/taipei_city.rtb` (`showcase`, **`19.67 MB`**, `54,614` inst); `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`, **`14.89 MB`**, **`333,721`** inst).*

### Nanjing Fuxing — Brown Wenhu Line Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station v0.36.0](renders/taipei_mrt_station.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=67.31 s`).
* **Showcases:** Official **brown Wenhu Line** accent band on Nanjing Fuxing elevated station, raised clerestory roof skylight, street-level glass entrance shaft & totem, `UGuideway`, `1.15 m` pier collar, terracotta urban bike lane, and oncoming raked-windshield SUV in right-hand lane.

### Ximending — Verified MOTC Markings, Texture Manhole & Right-Hand Traffic (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending v0.36.0](renders/taipei_ximending.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=49.98 s`).
* **Showcases:** Yellow tapering V-nose channelizing chevrons (`槽化線`), inverted white yield triangles (`讓路線`), corrected left-turn lane arrow curving LEFT, centered `禁行機車` stencil, **texture-baked circular manhole cover** (`zero z-fighting`), oncoming yellow taxi (`小黃`) & outer-lane scooter.

### Zhongxiao E Rd Sec. 4 — Refuge Island & Hazard Chevron Post (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East v0.36.0](renders/taipei_zhongxiao_east.png)
* **Version:** `v0.36.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=53.02 s`).
* **Showcases:** Foreground Taipei pedestrian refuge island (`行人庇護島`) topped with `sign_chevron_hazard_tw.obj` & amber reflector, zero flat ground 3D decals, and crisp crosswalk curb termination.

---

## v0.35.0 — 2027-01-02

***Official Taiwan/Taipei urban, traffic, infrastructure, civic lower-bound, commercial zoning & street-photo rules:** expanded `assets/props/` from 56 to **81 reusable OBJ units** (`15,378` unique tris, `348,835` city-wide instances across `125,952` buildings, `6,852` road signs), added **complete MOTC road markings** (Art. 159/159-1/163/165/167/168/169/170/171/172/173/174-2/177/178/185/188/190/191), **11 statutory MOTC road signs** (Warning/Regulatory/Guide/Auxiliary), **5 causal street-photo props** (convex mirrors, signal controller boxes, orange delineators, speed cameras, doorstep potted plants), **Taipei pedestrian refuge islands (`行人庇護島`)**, **`4.0 m` riverside bikeways**, **Art. 38 rooftop parapets & Art. 243 high-rise mid-tower bands**, **MRT half-height glass PSDs & `1.15 m` pier anti-collision collars**, **2-pass statutory civic lower-bound backfill**, **O(1) 9-archetype commercial zoning scorer** (`n=17,782`), **Art. 111 `5 m` hydrant / `10 m` bus-stop no-parking clearances**, and **`tools/sample_taipei_view.py` random city viewpoint sampler**. Full spec, open-data availability matrix, real-world violation gaps, lostland facilities & causal catalog live in [`TAIPEI_URBAN_RULES.md`](TAIPEI_URBAN_RULES.md).*

### Zhongxiao E Rd Sec. 4 — Refuge Island, Hazard Chevrons & Commercial Corridor (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East v0.35.0](renders/taipei_zhongxiao_east.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096` (`render=51.78 s`).
* **Showcases:** Foreground Taipei pedestrian refuge island (`行人庇護島`) topped with `sign_chevron_hazard_tw.obj` & amber reflector dividing emerald zebra crosswalk, street sign blade, balcony/AC bay, city bus clear of crosswalks, and zoned commercial vertical signs.

### Minsheng Community / Fujin St (`taipei_minsheng_fujin`, Afternoon Sun, 128 SPP)
![Taipei Minsheng Fujin v0.35.0](renders/taipei_minsheng_fujin.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `tri=1,126,730/1,850,000` (`render=36.01 s`).
* **Showcases:** Continuous green marked pedestrian walkway (`標線型人行道`) with `10 cm` white border & red curb, `>= 3.07 m` clear vertical sign above `qilou` arcade, neighborhood park gazebo (`涼亭`), dual-globe lamp, and faceted botanical trees.

### Elevated MRT Viaduct & Streetfront (`taipei_mrt_viaduct`, 128 SPP)
![Taipei MRT Viaduct v0.35.0](renders/taipei_mrt_viaduct.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `--ground-res 4096` (`render=40.80 s`).
* **Showcases:** `UGuideway` acoustic trough walls, `1.15 m` visible dark anti-collision pier collars, crisp red curb line, and commercial fascia mounted proud (`0.0370`) on `shopfront_arcade_unit.obj` with zero z-fighting.

### Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge v0.35.0](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.35.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `tri=1,418,162/1,850,000` (`render=24.63 s`).
* **Showcases:** `4.0 m` riverside bikeway widening across Keelung River park, Grand Hotel & red-cable Dazhi Bridge arch, and open floodway corridor (see `TAIPEI_URBAN_RULES.md` §9 for future lostland facilities).

---

## v0.34.0 — 2027-01-02

***4 new iconic Taipei viewpoints + 12 new reusable Taipei 3D props + 2 iterations of generic city-wide visual realism & performance fixes:** expanded `assets/props/` from 44 to **56 reusable OBJ units** (`12,610` unique tris, `326,889` city-wide instances across `125,952` buildings), added **anti-aliased `0.60 m` granite sidewalks**, **crosswalk-masked red curbs**, **Taipei scooter waiting boxes (`機車停等區`)**, **green marked residential walkways (`標線型人行道`)**, **sky-reflecting daytime architectural glass**, **flat-faceted botanical tree crowns (`_add_foliage_clump`)**, **raked-windshield sedans/taxis/SUVs (`_add_trapezoid_x`)**, **curb-aligned lean 4-scooter rows**, **metric `solid_grid` prop clearance**, **flush wall-mounted shophouse awnings**, and **tightened angular/distance TLAS culling** (`street_detail`: `42.51 s → 35.40 s`; `taipei_dome`: `62.05 s → 37.98 s`). `build/taipei/taipei_city.rtp` (**`14.76 MB`**, `43.78 MB` raw, **`326,889` instances**); `assets/taipei/taipei_city.rtb` (**`19.24 MB`**, `67.32 MB` raw, **`577,968` tris**, **`9,115` inst**); **29 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Ren'ai Rd Sec. 4 & Dunhua S Rd Grand Boulevard (`taipei_renai_roundabout`, Afternoon Sun, 128 SPP)
![Taipei Renai Roundabout](renders/taipei_renai_roundabout.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,399,934/1,850,000`, `inst=11,357/345,652` in **`43.13 s`** (`render=46.60 s`).
* **Showcases:** Wide divided grand boulevard crosswalks, scooter waiting box, emerald crosswalks with crosswalk-masked red curbs, cantilever traffic masts & bilingual signs, royal palms, banyan/camphor canopies, sky-reflecting towers, buses, SUVs, and hydrants.

### Zhongxiao E Rd Sec. 4 Commercial Shopping Corridor (`taipei_zhongxiao_east`, Afternoon Sun, 128 SPP)
![Taipei Zhongxiao East](renders/taipei_zhongxiao_east.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,351,272/1,850,000`, `inst=10,978/345,652` in **`44.03 s`** (`render=47.55 s`).
* **Showcases:** Commercial corridor lined with horizontal fascia signs, vertical backlit signboards, balconies, pedestrian sidewalk guardrails, city bus clear of crosswalks, and crisp red curb terminations.

### Minsheng Community / Fujin St Leafy Residential Street (`taipei_minsheng_fujin`, Afternoon Sun, 128 SPP)
![Taipei Minsheng Fujin](renders/taipei_minsheng_fujin.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,060,820/1,850,000`, `inst=9,169/345,652` in **`36.75 s`** (`render=39.93 s`).
* **Showcases:** Unobstructed residential street view featuring Taipei green marked pedestrian walkway (`標線型人行道`), storefront arcade & vertical signs, neighborhood park with octagonal crimson-and-terracotta gazebo (`涼亭`), dual-globe park lamp, royal palm, and faceted botanical banyan/camphor trees.

### Civic Boulevard Elevated Expressway & Viaduct Canyon (`taipei_civic_blvd`, Afternoon Sun, 128 SPP)
![Taipei Civic Blvd](renders/taipei_civic_blvd.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,487,863/1,850,000`, `inst=8,498/345,652` in **`61.60 s`** (`render=64.78 s`).
* **Showcases:** Elevated Civic Blvd concrete expressway viaduct on hammerhead piers spanning above the surface frontage road, emerald crosswalk, yellow tactile tiles, reflective bollards, cantilever traffic signals, raked-windshield SUV, and storefronts clear of street trees.

### Taipei Dome & Guangfu S Rd (`taipei_dome`, Afternoon Sun, 128 SPP)
![Taipei Dome](renders/taipei_dome.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,357,527/1,850,000`, `inst=8,071/345,652` in **`34.74 s`** (`render=37.98 s`, `-39%` after TLAS culling tuning).
* **Showcases:** Smooth titanium elliptical Taipei Dome, raked-windshield navy SUV (`suv_van_taipei.obj`), royal palm (`tree_palm_taipei.obj`), faceted camphor/banyan trees, clean anti-aliased median pavers, and no inner-median red curb stripe.

### Nanjing E & Songjiang (Zhongshan) (`taipei_zhongshan_street`, Afternoon Sun, 128 SPP)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,843,987/1,850,000`, `inst=13,703/345,652` in **`50.86 s`** (`render=54.47 s`).
* **Showcases:** Crosswalk-masked red curbs (zero L-corner overlap), striped retractable storefront awnings (`shop_awning_unit.obj`), sky-reflecting daytime glass, vertical signs, balconies, and clean faceted trees.

### Ximending Exit 6 & Hanzhong St Pedestrian Plaza (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending Plaza](renders/taipei_ximending.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,089,150/1,850,000`, `inst=12,522/345,652` in **`46.85 s`** (`render=50.16 s`).
* **Showcases:** Anti-aliased `0.60 m` granite sidewalks (zero Moiré), raked-windshield yellow taxi, scooter, storefront arcades, horizontal fascia signs, and projecting vertical signs.

### Dihua Street Sec 1 — Historic Shophouse Corridor (`taipei_dihua_street`, Afternoon Sun, 128 SPP)
![Taipei Dihua Street](renders/taipei_dihua_street.png)
* **Version:** `v0.34.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,284,298/1,850,000`, `inst=12,499/345,652` in **`35.10 s`** (`render=38.68 s`).
* **Showcases:** Curb-aligned lean 4-scooter row (`scooter_row_taipei.obj`) parked outside the driving lane with taillights facing the street, green marked pedestrian walkway (`標線型人行道`), toned urban courtyard stone, and crisp red curb line.

---

## v0.20.0 — 2027-01-01

***4 new iconic Taipei viewpoints + micro-sliver building filter + fair 2-round park canopy + smooth curved landmark shells + 2 heritage landmarks:** eliminated **2,280** tall toothpick/micro-sliver OSM buildings city-wide (`128,358 → 126,078`), distributed **24,000** shade trees across **all 1,584** real OSM parks (fair Round-1 seed + Round-2 mega-park top-up), added exact per-vertex outward normals to **TPAC**'s cantilevered silver orb and a **32×4 smooth titanium elliptical Taipei Dome**, and added **Sun Yat-sen Memorial Hall** + **Bangka Longshan Temple**. `build/taipei/taipei_city.rtp` (**`13.43 MB`**, **`126,078` buildings**, **`230,577` instances**); `assets/taipei/taipei_city.rtb` (**`16.42 MB`**, **`506,637` tris**); **25 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Sun Yat-sen Memorial Hall Plaza Toward Taipei 101 (`taipei_sys_memorial`, Afternoon Sun, 128 SPP)
![Taipei Sun Yat-sen Memorial Hall](renders/taipei_sys_memorial.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,188,426/1,850,000`, `inst=9,646/248,724` in **`26.08 s`** (`total=28.37 s`).
* **Showcases:** Wang Da-hong modernist granite plinth, white concrete colonnade, sweeping golden-yellow upturned palace roof, NW reflecting pool, Chungshan Cultural Park shade trees, Xinyi towers & Taipei 101 behind — **zero** toothpick sliver pillars.

### Taipei Dome & Guangfu S Rd (`taipei_dome`, Afternoon Sun, 128 SPP)
![Taipei Dome](renders/taipei_dome.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,159,324/1,850,000`, `inst=9,851/248,724` in **`4.90 s`** (`total=7.03 s`).
* **Showcases:** Silky-smooth **32-segment × 4-ring titanium-silver elliptical Taipei Dome** with exact ellipsoidal vertex normals (zero polygonal faceting!), brick-red bike lane, red curb lines, banyan street trees, and Xinyi skyline.

### Bihu Park Lake & Neihu Hillside Residences (`taipei_bihu_park`, Afternoon Sun, 128 SPP)
![Taipei Bihu Park](renders/taipei_bihu_park.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=500,859/1,850,000`, `inst=3,539/248,724` in **`4.14 s`** (`total=5.41 s`).
* **Showcases:** Inland lake (`~15.5 m`) reflecting lush Round-1/Round-2 park trees along the far shoreline against Neihu foothills with zero flooded buildings.

### Bangka Park & Longshan Temple (`taipei_longshan_temple`, Afternoon Sun, 128 SPP)
![Taipei Longshan Temple](renders/taipei_longshan_temple.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,422,502/1,850,000`, `inst=12,973/248,724` in **`5.86 s`** (`total=7.86 s`).
* **Showcases:** Vermilion & golden-terracotta Bangka Longshan Temple rising cleanly across tree-shaded Bangka Park in historic Wanhua.

### Jiantan MRT & Taipei Performing Arts Center — Smooth Chrome Orb (`taipei_jiantan_shilin`, Afternoon Sun, 128 SPP)
![Taipei Jiantan Shilin](renders/taipei_jiantan_shilin.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=635,570/1,850,000`, `inst=7,124/248,724` in **`22.81 s`** (`total=26.26 s`).
* **Showcases:** Upgraded **mirror-smooth** radial-normal cantilevered TPAC silver sphere cleanly reflecting sky and plaza beside Jiantan MRT Station.

### Daan Forest Park — Regression Check (`taipei_daan_park`, Afternoon Sun, 128 SPP)
![Taipei Daan Forest Park](renders/taipei_daan_park.png)
* **Version:** `v0.20.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,756,715/1,850,000`, `inst=11,418/248,724` in **`5.65 s`** (`total=8.09 s`).

---

## v0.19.0 — 2027-01-01

***4 new iconic Taipei viewpoints + cross-district building dedup + cross-slope grounding + ICAO runways + startup speedup:** eliminated **63,512** duplicate/flooded buildings (`191,870 → 128,358`) via nearest-center `_district_owns_point()` and `_building_in_water()`, corrected the **Xindian River** 9-point centerline, populated ALL `tertiary` (`hw_class == 2`) boulevards (**220,577** prop instances), added generic **ICAO airport runway & airfield turf** (`hw_class == 7`), fixed cross-slope prop/vehicle grounding (`mesh_y` at exact `(x, z)` synced to `taipei_ground.rtg` `255×255` DEM), moved **TPAC** to exact real-life coordinates `(25.08500, 121.52417)` with cantilevered smooth silver sphere (`segs=24, rings=14`), and achieved **5.7× faster `.rtp` load** (`build_initial_lod=false`) + **3.8× faster local detail rasterization**. `build/taipei/taipei_city.rtp` (**`13.32 MB`**, **`128,358` buildings**, **`220,577` instances**); `assets/taipei/taipei_city.rtb` (**`16.28 MB`**, **`501,371` tris**); **21 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Jiantan MRT & Taipei Performing Arts Center — Shilin (`taipei_jiantan_shilin`, Afternoon Sun, 128 SPP)
![Taipei Jiantan Shilin](renders/taipei_jiantan_shilin.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=635,748/1,850,000`, `inst=6,229/238,724` in **`18.50 s`** (`total=20.49 s`).
* **Showcases:** Unobstructed Red Line MRT viaduct & Jiantan Station sweeping beside the frosted-glass **TPAC** cube with its protruding cantilevered silver sphere, Shilin storefronts, glowing vertical signs, red curb lines, smooth sidewalk pavers, and Yangmingshan foothills.

### Songshan Airport Runway 10/28 — Airplane Alley (`taipei_airplane_alley`, Afternoon Sun, 128 SPP)
![Taipei Airplane Alley](renders/taipei_airplane_alley.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=5.18 s`** (`render=2.02 s`).
* **Showcases:** Generic ICAO `hw_class == 7` airport runway with green airfield safety turf, parallel concrete taxiway, crisp square-ended asphalt threshold, 8-bar piano keys, white edge lines, and twin aiming-point blocks.

### Guting Riverside Park & Xindian River Waterfront (`taipei_guting_xindian`, Afternoon Sun, 128 SPP)
![Taipei Guting Xindian](renders/taipei_guting_xindian.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=12.08 s`** (`render=7.73 s`).
* **Showcases:** Corrected 9-point Xindian River centerline restoring lush green Yonghe/Zhonghe riverside park lawns, with zero stray river-encroaching buildings after `_building_in_water()`.

### Dazhi Jingye 3rd Rd & Wenhu Line MRT (`taipei_miramar_dazhi`, Afternoon Sun, 128 SPP)
![Taipei Miramar Dazhi](renders/taipei_miramar_dazhi.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=13.36 s`** (`render=7.94 s`).
* **Showcases:** City-wide `tertiary` (`hw_class == 2`) boulevard population lining Jingye 3rd Rd with banyan trees, street lamps, bus stops, and yellow taxi toward Jiannan Mountain & Miramar Ferris Wheel.

### Dahu Park Lake & Neihu Foothills (`taipei_dahu_park`, Afternoon Sun, 128 SPP)
![Taipei Dahu Park Lake](renders/taipei_dahu_park.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`total=6.56 s`** (`render=4.33 s`).
* **Showcases:** Flooded shoreline buildings removed by `_building_in_water()`, preserving the clean reflective Dahu Lake basin, Wenhu Line MRT viaduct, and Neihu foothills.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.19.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=2.922`, `tri=1,844,077/1,850,000`, `inst=13,361/238,724` in **`6.89 s`** (`total=9.28 s`).
* **Showcases:** Clean deduplicated 12-district Taipei basin (`128,358` buildings), crisp Songshan Airport Runway 10/28 green corridor across mid-frame, Taipei Dome, Taipei 101, Xinyi skyline, and winding Tamsui/Keelung rivers.

---

## v0.18.0 — 2027-01-01

***4 new iconic real-life Taipei viewpoints + 6 generic city-wide realism & performance fixes:** un-buried all inland lakes/ponds above 14 m (conforming smoothly to terrain with tucked 60 cm stone collars), replaced blocky ground/turf hash noise with bilinear `smooth_noise2()`, added a `street_mode` road-overlap ownership mask, extended sidewalk pavers & red curbs to residential streets (`hw_class == 1`), fixed bright green rooftop parapet rims (`b.wall_mat` spandrel band), added universal carriageway clearance (`in_any_carriageway()`) + area-weighted mega-park canopy (**14,000** park trees; Daan Park `79 → 641`) + 3-tier retail/shophouse corridors (**10,000** facades), and sculpted a lean single-crown 11-tuft banyan BLAS (**`9,877` unique prop tris**) — cutting `taipei_street_view` to **`9.14 s`** @ 128 SPP (**44× faster** than unpruned nested clusters!). `build/taipei/taipei_city.rtp` (**`15.40 MB`**, **`191,870` buildings**, **`169,194` instances**); `assets/taipei/taipei_city.rtb` (**`14.54 MB`**, **`547,834` tris**); **17 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Daan Forest Park — Eco-Pond & Canopy Toward Taipei 101 (`taipei_daan_park`, Afternoon Sun, 128 SPP)
![Taipei Daan Forest Park](renders/taipei_daan_park.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.940`, `tri=1,840,046/1,850,000`, `inst=4,740/187,422` in **`16.94 s`**.
* **Showcases:** Flush eco-pond seated naturally in smooth emerald turf (zero floating shadow gap or tall pool wall), **641** smooth rounded banyan canopies across the park, elevated MRT viaduct, twin residential towers, and Taipei 101 framed between them.

### Dahu Park Lake & Neihu Foothills (`taipei_dahu_park`, Afternoon Sun, 128 SPP)
![Taipei Dahu Park Lake](renders/taipei_dahu_park.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=442,443/1,850,000`, `inst=2,168/187,422` in **`3.39 s`**.
* **Showcases:** Previously buried inland lake (`~19.7 m` elevation) restored cleanly across the entire basin reflecting the Wenhu Line MRT viaduct and lush Neihu foothills beside the lakeside path & red curb line.

### Ximending Exit 6 & Hanzhong St Pedestrian Plaza (`taipei_ximending`, Afternoon Sun, 128 SPP)
![Taipei Ximending Plaza](renders/taipei_ximending.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,216,370/1,850,000`, `inst=9,983/187,422` in **`8.87 s`**.
* **Showcases:** Overlap-masked red curb & white shoulder lines (zero jagged V-seam across merging roads), carriageway-cleared street trees (zero trees inside asphalt), pure spandrel rooftop parapets (zero green waterproof rim bleed), emerald crosswalk, and smooth single-crown banyan foliage.

### Dihua Street Sec 1 — Historic Shophouse Corridor (`taipei_dihua_street`, Afternoon Sun, 128 SPP)
![Taipei Dihua Street](renders/taipei_dihua_street.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,525,236/1,850,000`, `inst=9,785/187,422` in **`11.61 s`**.
* **Showcases:** Smooth bilinear `smooth_noise2()` concrete ground (zero blocky 50 cm grid), narrow residential/historic street (`hw_class == 1`) with crisp red no-parking curb lines and running-bond sidewalk pavers, and clean matching stone rooftop parapets.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,388,927/1,850,000`, `inst=5,927/187,422` in **`9.14 s`**.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.18.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.362`, `tri=1,833,746/1,850,000`, `inst=140/174,952` in **`8.37 s`**.

---

## v0.17.0 — 2027-01-01

***4 new iconic Taipei views + heritage landmarks + 5 generic city-wide realism upgrades:** added **Liberty Square Paifang + National Concert Hall + National Theater + upgraded CKS Memorial Hall**, **Beimen (North Gate)**, **rose-granite pyramid Shin Kong Life Tower**, **Dadaocheng Wharf PIER5**, global layered RTG road rendering + intersection clearing, LOD 0 architectural rooftop parapets + OBB-aligned crowns, generic indirect-bounce emission clamping (`5.5`) + streetlight pools, upgraded 8 major river bridges (`2,046 tri`), **7,500** organic trees across all **1,584** real OSM parks, and curb-inset residential alley lamps/scooters. `build/taipei/taipei_city.rtp` (**`14.70 MB`**, **`191,870` buildings**, **`160,588` instances**); **13 official Taipei views** at **128 SPP** (`final` preserves 512 SPP).*

### Liberty Square & Chiang Kai-shek Memorial Hall (`taipei_cks_memorial`, Afternoon Sun, 128 SPP)
![Taipei CKS Memorial](renders/taipei_cks_memorial.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Slender 5-bay white marble Liberty Square Paifang with glazed sapphire-blue roofs, twin crimson/gold-roof National Concert Hall & National Theater, sapphire octagonal CKS Memorial Hall rising center-frame on warm light-grey granite plaza, with Taipei 101 peeking over the distant skyline.

### Beimen (North Gate) & Shin Kong Life Tower (`taipei_beimen`, Afternoon Sun, 128 SPP)
![Taipei Beimen North Gate](renders/taipei_beimen.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `12.55 s`.
* **Showcases:** 1884 Qing Dynasty Beimen (andesite stone arch, weathered red-brick blockhouse, 3 symmetrical defensive windows, Minnan xieshan roof) on flush granite plaza framing rose-granite pyramid **Shin Kong Life Tower** and **Taipei Main Station** terracotta palace roof.

### Songren Rd Lane 253 — Iconic Alley View of Taipei 101 (`taipei_101_lane`, Blue-Hour Alley, 128 SPP)
![Taipei 101 Lane 253](renders/taipei_101_lane.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `blue_hour_alley` (`exposure 1.95`), `--ground-res 4096`, **`11.32 s`**.
* **Showcases:** Narrow residential lane framing glowing Taipei 101 dead-center under indigo twilight with curb-inset alley streetlamps and parked scooters.

### Dadaocheng Wharf & Tamsui River Sunset (`taipei_dadaocheng_sunset`, Dusk, 128 SPP)
![Taipei Dadaocheng Sunset](renders/taipei_dadaocheng_sunset.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`4.46 s`**.
* **Showcases:** Sleek PIER5 timber boardwalk with warm glowing shipping containers, upgraded **Zhongxiao Bridge** (asphalt deck, parapets, evenly spaced piers, dusk streetlights), gleaming Tamsui River sunset reflection, and zero stray riverbank buildings.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`6.34 s`**.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Afternoon Sun, 128 SPP)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Global layered RTG road rendering, concrete rooftop parapet coping rims, brick-red urban bike lanes, and emerald crosswalk.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Afternoon Sun, 128 SPP)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`.
* **Showcases:** Rose-pink terracotta **Shin Kong Life Tower** anchoring the right skyline, **Taipei Main Station** terracotta palace roof on the left, clean crosswalks, MRT entrance, buses, and bollards.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue Hour, 128 SPP)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.17.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `blue_hour_twilight`, `--ground-res 4096`, **`23.73 s`**.
* **Showcases:** Generic indirect-bounce emission clamping (`min(em, 5.5)`) paired with high-output streetlight/arcade emitters.

---

## v0.16.0 — 2027-01-01

***Real-life Taipei photo-comparison fidelity pass & street-view TLAS speedup:** upgraded Taiwanese ceramic `二丁掛` facades + true story/bay UV scale, deep urban river water with flush seamless real OSM river multipolygons (`y_offset=0.016`), opaque deterministic park turf (zero overlap/`u_detail_tex`/halo seams), brick-red urban bike lanes vs charcoal riverside paths, Taipei Main Station double-eave terracotta palace roof, smooth radial-normal 4-cluster banyan foliage, vivid crimson Dazhi Bridge stay cables (`cable_w = 0.0110`), and clamped view-cone/angular prop culling (`q_inst`). `build/taipei/taipei_city.rtp` (**`14.24 MB`**, **`193,051` buildings**); `assets/taipei/taipei_city.rtb` (**`14.20 MB`**, `522,642` tris). Fast-iteration `official` profile renders at **128 SPP** (`final` preserves 512 SPP).*

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=2.989`, `tri=1,811,926/1,850,000`, `inst=12,983/150,298` in **`4.93 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Seamless Keelung River (no diagonal ribbon seam, flush bank at `y_offset=0.016`), uninterrupted Dajia Riverside Park lawn (no overlap seams or pale halos), and vivid top-to-bottom crimson Dazhi Bridge stay cables framing the Grand Hotel.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.384`, `tri=1,836,686/1,850,000`, `inst=145/150,298` in **`5.83 s`**.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,172,175/1,850,000`, `inst=6,381/150,298` in **`17.35 s`** (down from `~580 s` with unpruned dense banyan BLASes!).

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun, 128 SPP)
![Taipei MRT Viaduct](renders/taipei_mrt_viaduct.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,754,631/1,850,000`, `inst=13,794/150,298` in **`35.78 s`**.
* **Showcases:** Smooth radial-normal organic banyan foliage, brick-red urban bike lane, realistic `二丁掛` facade UV scale, and chamfered Wenhu Line viaduct + T-piers.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station](renders/taipei_mrt_station.png)
* **Version:** `v0.16.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,773,065/1,850,000`, `inst=12,776/150,298` in **`16.31 s`**.

---

## v0.15.0 — 2027-01-01

***Real-life Dazhi Bridge (`釣竿式斜張橋`) + real OSM river/park multipolygons & cycleways + highway sound barrier texture + view-cone adaptive LOD & New Taipei rim:** `build/taipei/taipei_city.rtp` (**`14.07 MB`**, **`193,051` buildings** incl. **`7,684` New Taipei rim**, **`1,584` parks**, **`2,380` cycleways**, **`1,645` expressways w/ `taipei_sound_barrier`**, `tri_budget = 1,850,000`); `assets/taipei/taipei_city.rtb` (**`13.71 MB`**, `29,000` buildings). Fast-iteration `official` profile renders at **128 SPP** (`final` preserves 512 SPP).*

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun, 128 SPP)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=2.989`, `tri=1,817,044/1,850,000`, `inst=53,485/150,298` in **`4.72 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Real-life **white cantilevered fishing-rod pylon (`69.4 m`)** + **25 crimson-red single-plane fan stay cables**, Grand Hotel aligned behind, mown-turf Dajia Riverside Park lawn (zero buildings on grass!), and real OSM asphalt riverside bikeway beside the expressway.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour, 128 SPP)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `q=0.384`, `tri=1,841,804/1,850,000`, `bld_active=174,359` in **`8.34 s`**.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline, 128 SPP)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `q=0.384`, `tri=1,840,191/1,850,000`, `bld_active=173,770` in **`3.54 s`**.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun, 128 SPP)
![Taipei MRT Station](renders/taipei_mrt_station.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,778,183/1,850,000`, `inst=45,090/150,298` in **`18.27 s`**.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun, 128 SPP)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.15.0` | **Settings:** `800x450`, 128 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=2.989`, `tri=1,177,293/1,850,000`, `inst=27,532/150,298` in **`10.40 s`**.

---

## v0.14.0 — 2027-01-01

***Generic `SceneBlueprint` + `"RTP1"` parametric binary + multi-LOD adaptive triangle budget:** all **159,303** buildings, **8,906** sweeps, **18,167** piers, **61** elevated MRT stations, and the camera-adaptive warped DEM terrain are generated on the fly in C++23 with distance-based LODs, z-fighting 3D-vs-texture cutoff (`d <= 340 m` for low sidewalks/walls), angular-size prop culling, and binary-search `tri_budget = 1,500,000`. **`build/taipei/taipei_city.rtp` shrank `49.53 MB → 12.81 MB` (`3.87×` smaller!)**; showcase **`assets/taipei/taipei_city.rtb` is `12.22 MB` (`452,101` tris, `23,078` inst)**.*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtp` (`12.81 MB`, `q=0.740`, `tri=1,494,946/1,500,000`, `inst=6,097/149,148`) in **`32.50 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, Afternoon Sun)
![Taipei MRT Station](renders/taipei_mrt_station.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.495`, `tri=1,494,088/1,500,000`, `inst=7,263/149,148` in **`81.42 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun)
![Taipei MRT Viaduct](renders/taipei_mrt_viaduct.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.495`, `tri=1,493,615/1,500,000`, `inst=7,534/149,148` in **`124.16 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `q=0.573`, `tri=1,490,722/1,500,000`, `inst=8,391/149,148` in **`60.12 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `q=0.517`, `tri=1,482,822/1,500,000`, `inst=4,927/149,148` in **`20.62 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.14.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `q=0.651`, `tri=1,485,822/1,500,000`, `inst=4,503/149,148` in **`25.73 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.13.0 — 2027-01-01

***True 3D procedural `15 cm` raised sidewalks (granite curbs + barrier-free crosswalk ramps) + real OSM Taipei transit infrastructure:** **5,703** raised 3D arterial sidewalks, **61** elevated steel-and-glass MRT station halls (with royal-blue Metro fascia), **294** underground glass MRT entrances, **42** dedicated bus-lane median island stations, **4,012** smart E-paper solar bus stop poles, and curbside shelters (`full`: **2,345,785** packed tris, **149,148** TLAS/BLAS instances, **49.53 MB** RTB v3; `showcase`: **607,773** packed tris, **51,038** instances, **17.00 MB** RTB v3). Added **9th official 512 SPP view `taipei_mrt_station`** (Nanjing Fuxing elevated MRT station).*

### Taipei City — Nanjing Fuxing Elevated MRT Station (`taipei_mrt_station`, New 9th View)
![Taipei MRT Station](renders/taipei_mrt_station.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,345,785 packed tris**, **1,606,287 SAH BVH nodes**, **149,148 TLAS/BLAS instances**, `tlas_root=1,501,628`, **89 deduplicated materials**, `49.53 MB` RTB v3) in **`66.63 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Procedural steel-and-glass Nanjing Fuxing elevated MRT station hall with royal-blue Metro fascia band & portal ribs, Wenhu Line viaduct + octagonal T-piers, red curb stripe, lane dashes, street lamps, banyan trees, and glowing `map_Ke` windows.

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, Afternoon Sun)
![Taipei MRT Viaduct](renders/taipei_mrt_viaduct.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`86.45 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Chamfered concrete U-guideway & receding hammerhead T-piers along Fuxing N Rd looking toward Nanjing Fuxing Station (Metro-blue fascia), scooter, banyan trees, and 3D raised granite-curb sidewalk.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`62.14 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Xinyi & Keelung intersection with real OSM glass bus shelter on the left sidewalk, 3D raised curbs, emerald zebra crosswalks, city bus, red traffic signals, `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.13.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`75.58 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Nanjing E Rd lined with real OSM backlit bus shelters & smart E-paper stop poles past the intersection, emerald crosswalk, red curb line, scooter, city bus, banyan trees, and red traffic signals.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`18.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`58.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.12.0 — 2027-01-01

***Generic C++23 on-the-fly 3D procedural geometry generator (`src/io/proc_mesh.{h,cpp}`) + real OSM elevated Taipei infrastructure:** replaced static `roads_3d.obj` with parametric `elevated_structures.scene` (`sweep` + quantized BLAS-instanced `pillar`): **1,647** elevated expressways (chamfered box-girder + parapets + acoustic sound barriers), **140** dual-track MRT viaducts (U-trough + steel rails), **1,121** pedestrian overpasses & covered Xinyi glass skywalks, **75** river floodwalls/levees, **209** raised boulevard medians, and **18,344** variable-height `hammerhead`/`portal`/`column` piers (`full`: **2,309,593** packed tris, **144,554** instances, **47.95 MB** RTB v3; `showcase`: **572,121** packed tris, **49,545** instances, **15.59 MB** RTB v3). Added **8th official 512 SPP view `taipei_mrt_viaduct`** (Wenhu Line elevated MRT viaduct along Fuxing N Rd) and solid-soffit `min_height` building skybridges.*

### Taipei City — Fuxing N Rd / Wenhu Line Elevated MRT Viaduct (`taipei_mrt_viaduct`, New 8th View)
![Taipei MRT Viaduct](renders/taipei_mrt_viaduct.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,309,593 packed tris**, **1,575,377 SAH BVH nodes**, **144,554 TLAS/BLAS instances**, `tlas_root=1,473,872`, **89 deduplicated materials**, `47.95 MB` RTB v3) in **`119.45 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Procedural concrete U-trough dual-track MRT guideway with acoustic walls, receding octagonal hammerhead T-piers with flared haunches & weathering collars seated flush on Fuxing N Rd, `7.8 cm/px` terrain-texture red curb + 30 cm running-bond sidewalk pavers, parked scooter, banyan trees, and `map_Ke` glowing windows.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`18.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Upgraded chamfered box-girder expressway with concrete parapets, white acoustic sound barriers, and variable-height piers seated cleanly down into the river meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, **`58.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **159,303** real OSM Taipei buildings across all 12 districts with visible elevated expressways, MRT viaducts, Xinyi skybridges, and river floodwalls over bare-earth basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`56.57 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Unobstructed Xinyi & Keelung intersection with `7.8 cm/px` terrain-texture roads, emerald zebra crosswalks, grounded city bus & scooter, red traffic signals, `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.12.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`62.80 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Unobstructed Zhongshan intersection with emerald crosswalk, red curb line, stainless bollard, parked scooter, city bus, banyan trees, red traffic signals, and waterproof green rooftops.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.

---

## v0.11.0 — 2027-01-01

***Pure terrain-texture surface roads via a generic 2-level `RTG1` detail overlay (`u_detail_tex`, `u_detail_rect`, `u_detail_mat`, `320 m × 320 m @ 4096 px` = `7.8 cm/px`) + complete `--mode full` real OSM Taipei buildings (**159,303 buildings**, `2×` `v0.10.0`!):** zero 3D surface road/apron/sidewalk meshes (only elevated viaducts `layer >= 1` + **10,982** instanced hammerhead piers remain 3D), **136,000** TLAS/BLAS prop instances, generic OSM underground-building filtering (`location=underground` malls/MRT excluded while keeping hillside homes), `_point_in_poly_2d` sign fix, and parallelized Overpass/DEM fetching. Showcase RTB shrank `15.75 MB → 11.07 MB`.*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**159,303 buildings**, **2,171,923 packed tris**, **1,472,981 SAH BVH nodes**, **136,000 TLAS/BLAS prop instances**, `tlas_root=1,377,032`, **72 deduplicated materials**, `42.47 MB` RTB v3) in **`33.01 s`** on native Windows Intel Iris Xe GL 4.3 Compute (`1.5×` faster than `v0.10.0`!).
* **Showcases:** Ultra-dense real OSM Taipei building coverage across all 12 districts over smooth terrain-texture roads and bare-earth basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `89.83 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Cleared far-left framing at Xinyi & Keelung, crisp `7.8 cm/px` terrain-texture roads with emerald zebra crosswalks on all sides, grounded bus/scooter, red traffic signals, glowing `map_Ke` windows, and Taipei 101 centered.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, **`58.86 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Blue-hour dusk over terrain-texture Xinyi & Keelung intersection with `map_Ke` glowing windows, glowing red traffic signals, bus headlights, and Taipei 101.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`51.52 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Fully unobstructed Zhongxiao W Rd & Guanqian Rd intersection (`站前地下街` underground mall cleanly filtered out!), Taipei Main Station roof, tactile paving & bollards, emerald crosswalk, red traffic signals, Shin Kong Life Tower, and receding boulevard trees/lamps.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`67.38 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Fully unobstructed generic intersection (`捷運松江南京站` underground station filtered out!), crisp emerald crosswalk, red curb line, stainless bollard, parked scooter, city bus, banyan trees, red traffic signals, and waterproof green rooftops.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`14.59 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Elevated expressway viaduct on concrete hammerhead piers meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.11.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`19.34 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Dusk Xinyi skyline over dense real OSM Taipei buildings and smooth terrain-texture basin roads.

---

## v0.10.0 — 2027-01-01

***Texture-first full Taipei road network overhaul (`hw_class 0–6` + elevated viaducts, `3,617.8 km` non-tunnel OSM roads):** baked double-yellow, dashed-lane, shoulder, red-curb, emerald crosswalk, and stop-bar markings directly into 6 `256×256` UV-mapped asphalt textures (**0 floating paint decal tris**, down from `139,574`), added **bare-earth morphological DTM filtering** (stripping SRTM 30 m skyscraper radar spikes), removed hardcoded vertical normals on sloped road triangles (eliminating pitch-black horizon bands), added **3D elevated expressway viaducts** with **11,062 instanced hammerhead piers** (`39` reusable OBJs), and parallelized `compress_rtb.py`, `bvh.cpp`, and `obj_loader.cpp` (`9.5×` faster `pack_rtb`).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**78,608 buildings**, **1,840,539 tris**, **1,280,615 SAH BVH nodes**, **124,530 TLAS/BLAS prop instances**, `tlas_root=1,193,092`, **76 deduplicated materials**, `41.44 MB` RTB v3) in **`50.69 s`** on native Windows Intel Iris Xe GL 4.3 Compute (`2.3×` faster than `v0.9.0`!).
* **Showcases:** Complete continuous 3D road grid (`hw_class 0–6`) + elevated viaducts across all 12 districts over bare-earth filtered Taipei Basin terrain.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `63.64 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Flat realistic bare-earth grade (`15.1 m` vs old fake `34.5 m` SRTM spike!), zero black horizon walls, crisp texture-baked crosswalks/markings, grounded bus/sedan/scooter, red traffic signals, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `69.99 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Blue-hour dusk over flat Xinyi & Keelung intersection with `map_Ke` glowing windows, glowing red traffic signals, bus headlights, and Taipei 101.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, **`45.63 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Smooth terrain-conforming Zhongxiao W Rd & Guanqian Rd intersection with zero black wall or tabletop cliff, texture-baked emerald crosswalk & yellow tactile tile, Taipei Main Station eaves, red traffic signals, and receding boulevard trees/lamps.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, Zhongshan District)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `74.07 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Flat generic intersection generated automatically from OSM data with glowing emerald backlit sign + *qilou* arcade, crosswalks, scooter, city bus, and continuous boulevard.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, **`21.05 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **Elevated expressway viaduct on concrete hammerhead piers** with baked lane markings meeting Dazhi Bridge (`釣竿式斜張橋`) over rippled Keelung River, terracotta bikeway, and Grand Hotel.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.10.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, **`23.71 s`** on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Dusk Xinyi skyline over the complete 3D Taipei street network and smooth bare-earth basin foreground.

---

## v0.9.0 — 2027-01-01

*Generic **2-level TLAS/BLAS BVH instancing** (`GpuInstance` 32 B, `RTB1` v3 across C++ GPU/CPU, WebGPU & WebGL 2) unlocking **116,057 city-wide reusable street prop instances** across **908 upgraded intersections** in all 12 Taipei districts (`+1.76 MB` compressed over `v0.7.0`!). Switched to `street_config.json` v4 (**zero `focus_intersections` / zero hardcoded prop coordinates**), planar world-space UVs on 24-gon intersection discs (eliminating radial asphalt streaking), generic 20 m road/apron urban-infill exclusion, sloped `arm_road_y`/`arm_sw_y` grounding, **4 composite prop assemblies** (`38` reusable OBJs), **native Windows WGL OpenGL 4.3 Compute `render_cli.exe`**, and **Intel VTune-driven CPU/GPU/loader optimizations** (2.2–2.5× faster 512 SPP street-view renders!). Added 7th official proof view **`taipei_zhongshan_street`** (Nanjing E Rd & Songjiang Rd, Zhongshan District).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**80,821 buildings**, **1,741,681 tris**, **1,203,122 SAH BVH nodes**, **116,057 TLAS/BLAS prop instances**, `tlas_root=1,121,451`, **74 deduplicated materials**, `37.72 MB` RTB v3) in `118.06 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** City-wide 2-level TLAS/BLAS streetscapes across all 12 districts with zero misplaced infill boxes on arterial roads or upgraded intersections, pixel-exact `map_Ke` emissive windows, and sculpted Xinyi skyline crowns.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `62.07 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.5×` faster than `v0.7.0`'s `154.10 s`!).
* **Showcases:** Crisp **planar-UV weathered asphalt** (zero radial streaking), watertight 24-gon apron & CCW corner plazas, emerald crosswalk, bollards, cantilever red traffic signals, distant street lamps & organic banyan trees, `map_Ke` curtain walls, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `75.25 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.1×` faster than `v0.7.0`'s `156.81 s`!).
* **Showcases:** Deep cobalt-to-apricot analytical twilight sky, pixel-aligned `map_Ke` emissive windows across curved glass curtain walls, glowing red traffic signals, emerald crosswalks, and Taipei 101 shining down the corridor.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, Zhongzheng District)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `65.15 s` on native Windows Intel Iris Xe GL 4.3 Compute (`2.1×` faster than `v0.7.0`'s `134.72 s`!).
* **Showcases:** **Wide-open unobstructed boulevard** after generic road/apron infill exclusion removed the misplaced synthetic infill box — revealing tactile paving, stainless bollards, pedestrian countdown & cantilever red traffic signals, rows of banyan trees & street lamps, blue glass high-rises, and Shin Kong Life Tower.

### Taipei City — Nanjing E & Songjiang (`taipei_zhongshan_street`, New 7th View — Zhongshan District)
![Taipei Zhongshan Street](renders/taipei_zhongshan_street.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `61.82 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** **Third independent district with zero hardcoded prop coordinates** — identical generic city-wide quality generated automatically from OSM road data: planar-UV weathered asphalt, interlocking concrete pavers, stainless bollard, red curb line, emerald crosswalk, glowing emerald framed vertical sign + balcony + *qilou* arcade, cantilever red traffic signals, receding rows of street lamps & 18-tuft banyan trees, green low-floor Taipei city bus, and waterproof-green rooftops.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `41.06 s` on native Windows Intel Iris Xe GL 4.3 Compute.
* **Showcases:** Asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`) with 22 fan stay cables, rippled smooth-normal Keelung River, concrete floodwall levee, terracotta riverside bikeway, and two-tiered golden Grand Hotel framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.9.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `35.92 s` on native Windows Intel Iris Xe GL 4.3 Compute (`1.9×` faster than `v0.7.0`'s `67.34 s`!).
* **Showcases:** Iconic dusk skyline with pixel-aligned `map_Ke` emissive windows across Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, and Cathay Landmark over the city-wide 3D road network.

---

## v0.7.0 — 2027-01-01

*Generic PBR **`map_Ke` emissive texture maps** (`GpuMaterial` 64 B, `RTB1` v2 across C++ GPU/CPU, WebGPU & WebGL 2) replacing ALL floating window-patch quads with pixel-aligned `*_emissive.png` masks matching window mullions across all 82,025 buildings & Xinyi skyscrapers, **plus a 100% generic city-wide OSM road-network & procedural intersection engine** (`tools/taipei/road_network.py`, `2,697` merged intersections, `roads_3d.obj`, `street_config.json` v3, watertight 24-gon aprons + CCW corner sidewalk plazas, zero hardcoded prop coordinates). Added 6th official showcase view **`taipei_main_station_street`** (Zhongxiao W Rd & Guanqian Rd).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**82,025 buildings**, **1,797,667 tris**, **1,165,649 SAH BVH nodes**, **71 deduplicated materials**, `35.96 MB` RTB v2) in `112.96 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Pixel-exact `map_Ke` glowing windows across the entire 12-district basin with zero floating window patches, city-wide 3D arterial roads (`roads_3d.obj`), sculpted Xinyi skyline crowns, and Keelung River floodwalls.

### Taipei City — Xinyi & Keelung (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `154.10 s` on Intel Iris Xe EGL GPU.
* **Showcases:** True-OSM-azimuth generic 4-way intersection with watertight 24-gon asphalt apron, CCW-sorted interlocking-paver corner sidewalk plazas, emerald-green crosswalks, waiting taxi & scooter queue, cantilever red traffic signals, `map_Ke` curtain walls, and Taipei 101.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `156.81 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Deep cobalt-to-apricot twilight sky with crisp pixel-aligned `map_Ke` emissive windows across curved glass curtain walls and mid-rise facades, glowing red traffic signals, waiting taxi & scooters, emerald crosswalks, and Taipei 101 centered.

### Taipei City — Zhongxiao W & Guanqian / Taipei Main Station (`taipei_main_station_street`, New 6th View)
![Taipei Main Station Street](renders/taipei_main_station_street.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `134.72 s` on Intel Iris Xe EGL GPU.
* **Showcases:** **Zero hardcoded prop coordinates** — identical procedural intersection quality generated automatically from OSM geometry at a completely different district/angle (`Taipei Main Station` left, Shin Kong Life Tower & commercial facades right), with watertight corner sidewalk plazas, tactile paving, stainless bollards, emerald crosswalk, pedestrian countdown & red traffic signals.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `39.22 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`) with 22 fan stay cables, rippled smooth-normal Keelung River, concrete floodwall levee, terracotta riverside bikeway, and two-tiered golden Grand Hotel framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, Dusk Skyline)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.7.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `67.34 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Iconic dusk skyline showcasing **pixel-aligned `map_Ke` emissive windows** across Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, Cathay Landmark, and foreground towers — zero floating patches — plus curving city-wide `roads_3d.obj` in the basin below.

---

## v0.6.0 — 2027-01-01

*Strictly generic ray-tracer overhaul + real-photo Taipei City realism upgrade (P1–P4 + 5th Xiangshan Dusk showcase view): removed all scene-specific shader heuristics so effects live purely in portable `.obj`/`.mtl`/`.scene` data (emissive `taipei_window_lit`, `taipei_landmark_glow`, `taipei_landmark_beacon`, smooth-normal `vn` rippled river grids, rough Fresnel `Coat` asphalt). Added accurate **asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`)** with 22 fan stay cables & bridge-footprint exclusion, `RTG1` terracotta riverside bike paths & concrete floodwalls, sculpted Xinyi skyline crowns & two-tiered Grand Hotel, **34 reusable 1 cm-precision prop units** (`557` instances incl. overhead directional gantry, MRT entrance canopy, AC units, balconies, framed vertical signs, discrete 4-panel *qilou* LED ceilings, 18-tuft organic trees), and deterministic basin infill (**82,025 buildings**, **1,640,819 tris**).*

### Taipei City — Basin Panorama (`taipei_city`, Golden Hour)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `golden_hour`, `--ground-res 4096`, `build/taipei/taipei_city.rtb` (**82,025 buildings**, **1,640,819 tris**, **75 deduplicated materials**) in `90.80 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Dense basin infill filling OSM gaps, golden-hour direct sun shadows, sculpted Xinyi CBD crowns with glowing uplights & red aviation beacons, terraced Grand Hotel across Keelung River, and riverside floodwalls/bikeways.

### Taipei City — Pedestrian Red-Light View (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, `124.89 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Weathered mineral-gray `Coat` asphalt (`Pr 0.68`), realistic glass curtain walls, interlocking concrete pavers, yellow tactile ribs, emerald-green crosswalk backing strips, waiting scooter queue, yellow taxi, cantilever red traffic light + countdown timer, **overhead emerald directional gantry**, framed vertical signs, 18-tuft organic trees, and Taipei 101 to its red spire beacon.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `178.65 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Deep cobalt-to-apricot analytical twilight sky, **4 discrete recessed warm-LED ceiling light panels** inside the *qilou* (`騎樓`) arcade, **framed segmented backlit vertical signs**, Taipei 101 golden tiered lighting + red beacon, overhead directional gantry, and yellow taxi taillights shimmering across weathered asphalt.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `midday_crisp`, `--ground-res 4096`, `35.65 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Accurate **asymmetrical tilted crimson fishhook Dazhi Bridge (`釣竿式斜張橋`)** with white box-girder deck, flared main pier, 22 taut fan stay cables, zero abutment building overlap, **rippled Keelung River** via smooth `.obj` vertex normals (`vn`), **concrete floodwall levee (`堤防`)**, **terracotta riverside bike path (`河濱自行車道`)**, riverside park trees, and the **two-tiered golden Grand Hotel** framed under the arch.

### Taipei City — Xiangshan (Elephant Mountain) Dusk (`taipei_xiangshan_twilight`, New 5th View)
![Taipei Xiangshan Dusk](renders/taipei_xiangshan_twilight.png)
* **Version:** `v0.6.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `xiangshan_dusk` (`exposure 1.48`), `--ground-res 4096`, `73.68 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Iconic **Xiangshan (Elephant Mountain)** vantage framing **Taipei 101** golden tiered uplights & spire beacon, **Nan Shan Plaza** folded crystal peak, **Taipei Sky Tower**, **Fubon A25**, **Cathay Landmark**, and hundreds of pure-data `taipei_window_lit` interior windows across the dusk basin.

---

## v0.5.0 — 2027-01-01

*Real-reference Taipei streetscape overhaul: `256×256` procedural granular asphalt, interlocking `30 cm` concrete sidewalk pavers & granite curbs; **29 reusable 1 cm-precision prop units** (`5,955` unique tris, `324` instances, `69` deduplicated materials); iconic vehicles (yellow taxis, silver sedan, low-floor city bus), *qilou* (`騎樓`) arcades, backlit vertical projecting signs, YouBike 2.0 dock, emerald-green crosswalk backing strips, red curb lines, storm drains, manhole covers, lane arrows, digital countdown timer, organic 3-tone banyan trees, median hedges, and a **24-segment cable-stayed Dazhi Bridge**.*

### Taipei City — Pedestrian Red-Light View (`taipei_street_view`, Afternoon Sun)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.5.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `afternoon_sun`, `--ground-res 4096`, full **71,389-building** `build/taipei/taipei_city.rtb` (**1,352,814 tris**, **845,809 SAH BVH nodes**, **69 deduplicated materials**, `23.49 MB`) in `101.68 s` on Intel Iris Xe EGL GPU.
* **Showcases:** True `1.70 m` SW sidewalk corner view at Xinyi Rd Sec. 4 & Keelung Rd with interlocking concrete pavers, granular asphalt, emerald-green crosswalk backing strips (`綠底行穿線`), yellow taxi (`小黃`), commuter scooter, crimson hydrant, stainless bollards, tactile ribs, recycling bin, cantilever traffic light with digital countdown timer + glowing red lens + emerald street sign, *qilou* arcades & backlit vertical signs, organic 3-tone banyan trees, and Taipei 101 framed to its spire.

### Taipei City — Xinyi Boulevard Twilight (`taipei_street_twilight`, Blue-Hour Twilight)
![Taipei Boulevard Twilight](renders/taipei_street_twilight.png)
* **Version:** `v0.5.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, `blue_hour_twilight` (`exposure 1.65`), `--ground-res 4096`, `111.94 s` on Intel Iris Xe EGL GPU.
* **Showcases:** Warm glowing ***qilou* (`騎樓`) arcade ceiling** & tinted glass storefront, interlocking sidewalk pavers, yellow taxi with glowing red taillights, low-floor Taipei city bus with amber route display, backlit vertical projecting signs, curved gooseneck LED streetlamp, 3-tone banyan tree, and full Taipei 101 silhouette against blue-hour twilight.

### Taipei City — Keelung River & Dazhi Bridge (`taipei_dazhi_bridge`, Midday Sun)
![Taipei Dazhi Bridge](renders/taipei_dazhi_bridge.png)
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
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.3.0` | **Settings (official render):** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **`--ground-res 4096`** on-the-fly synthesized ground/roads, rendered from full **71,389-building** `build/taipei/taipei_city.rtb` (**1,298,619 valid triangles**, **809,141 SAH BVH nodes**, 22.73 MB compressed) in 54.15 s on Intel Iris Xe EGL GPU.
* **Showcases:** Direct Sun NEE golden-hour shadows across the entire basin, **558 KB `RTG1` vector ground map** synthesizing **19,344 detailed OSM road ways** (motorways, ramps, arterials, medians, residential streets, alleys, roundabouts, lane markings, Songshan RWY 10/28) + 1,356 parks + green riverside parks (`河濱公園`) + forested SRTM `z=12` DEM hills **on the fly at 1K/2K/4K**, Fresnel-reflective rivers & glass towers, authentic Taipei rooftops (concrete + waterproof green paint), **9 real 3D bridges** (crimson Dazhi Bridge arch), and **15 trademark-free landmarks**.
* **Live Web Demo:** GitHub Pages (`web/index.html`) ships the compact **16,580-building** showcase (`assets/taipei/taipei_city.rtb`, **7.26 MB**, 341,972 tris, embedded 558 KB `RTG1` + prebuilt SAH BVH + 290 instanced street props) fetched in one request via **Load Real OSM**, with an interactive **Ground 1K / 2K / 4K** on-the-fly HTML5 `<canvas>` road-texture synthesizer; users can also drag-and-drop any `.rtb` (including the 22.79 MB full city!). `web/blogspot-embed.html` stays 100% self-contained.
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**) · Terrain: Mapzen / Tilezen (NASA/USGS SRTM, GMTED2010, ETOPO1). See [DATA_LICENSES.md](DATA_LICENSES.md).

---

## v0.2.0 — 2027-01-01

*Open/portable 3D asset pipeline (`.obj` / `.mtl` / `.png` / `.scene`), BVH triangle acceleration, shelf-packed `RGBA8` texture atlas, and Web drag-and-drop loading.*

### Crystal Shrine (`crystal_shrine`)
![Crystal Shrine](renders/crystal_shrine.png)
* **Version:** `v0.2.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **1,276 triangles (BVH)**
* **Showcases:** 4 portable Wavefront `.obj`/`.mtl` meshes (`shrine_floor`, `shrine_arch`, `torus_knot`, `crystal_gem`), 2 decoded 256×256 PNG textures (veined marble & walnut wood grain), smooth-shaded brushed-gold torus, faceted crystal refraction (`IOR 1.52`), and emissive arch bar light.

---

## v0.1.0 — 2026-12-31

*Initial C++23 zero-dependency GPU/CPU path tracer, multi-scene registry, and WebGPU/WebGL 2 preview.*

### Studio Spheres (`showcase`)
![Studio Spheres](renders/showcase.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Open sky sun reflection, brushed gold metal, dielectric glass (`IOR 1.5`), terracotta diffuse, and dual warm/cool emissive orbs.

### Prism Atrium (`cornell_orbs`)
![Prism Atrium](renders/cornell_orbs.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Enclosed crimson/emerald Cornell-style atrium using radius-60 bounding spheres (avoiding float32 acne), diffuse color bleeding, central crystal glass refraction (`IOR 1.52`), and chrome/gold reflections.

---

<!-- Template for appending future feature renders:
## vX.Y.Z — YYYY-MM-DD

*Short summary of what new rendering feature was added.*

### Scene Title (`preset_id`)
![Scene Title](renders/preset_id.png)
* **Version:** `vX.Y.Z` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Key lighting/material/geometry features demonstrated.
-->
