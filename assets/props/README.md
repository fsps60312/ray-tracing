# `assets/props/`

Reusable, zero-trademark **1 cm-precision** Wavefront `.obj` units (`props.mtl`), generated once by `tools/taipei/prop_library.py` and instanced across scenes via `.scene` manifests (`ObjAssetCache` + `include` in `src/io/`).

World scale: `1.0` unit = `100.0` m (`0.0100` = `1.0` m, `0.0001` = `1` cm).

## Traffic & Lighting Sub-Units (split for deduplication)
- `pole_base_plinth.obj` — octagonal beveled concrete footing + steel flange + 4 anchor bolts (shared by traffic masts & street lamps)
- `traffic_mast_cantilever.obj` — tapered 12-sided `6.2 m` mast, collars, junction box, gusset, `7.4 m` arm along `-Z`, tension strut
- `traffic_signal_housing_3.obj` — Taiwanese horizontal 3-aspect housing (`-X`) with white-edged backplate and arched sun-hood visors
- `signal_lens.obj` — single-material domed Fresnel lens (`r = 15.5 cm`, `-X`); override with `mat emissive` for active red/yellow/green
- `pedestrian_signal_post.obj` — `3.65 m` galvanized pole, push-button box, dual housing with emissive red upper stop lens
- `street_sign_blade.obj` — emerald-green reflective Taiwanese street-name sign plate (`-X`) with clamp brackets
- `street_lamp_pole.obj` — tapered 10-sided `7.4 m` arterial pole (shared by single-arm sidewalk & double-arm median lamps)
- `street_lamp_arm.obj` — 5-segment curved gooseneck arm (`-Z`) + cobra-head LED luminaire (1× sidewalk, 2× back-to-back median)

## Sidewalk, Roadway & Urban Props
- `bollard_post.obj` — brushed stainless bollard (`0.92 m`) with yellow/white reflective bands
- `tactile_tile_unit.obj` — `2.0 × 0.6 m` yellow tactile paving module (`導盲磚`)
- `zebra_stripe_unit.obj` — `3.6 × 0.54 m` beveled white crosswalk stripe (`斑馬線`)
- `utility_box_taipei.obj` — sage-green sidewalk transformer/signal cabinet (`變電箱`)
- `bus_shelter_unit.obj` — cantilevered dark-steel & tinted-glass bus shelter (`公車候車亭`) with backlit route panel & bench
- `hydrant_taipei.obj` — glossy crimson fire hydrant (`消防栓`)
- `trash_bin_taipei.obj` — dual-compartment brushed stainless trash/recycling bin
- `scooter_taipei.obj` — commuter scooter facing `+X` with glowing red taillight facing `-X`

## Vegetation & Architectural Units
- `tree_trunk_unit.obj` — granite tree-pit curb frame, soil bed, flared trunk, branching limbs & fine twigs
- `tree_canopy_unit.obj` — organic 18-tuft broken-silhouette subtropical foliage cluster (4 natural greens), instanced 3× per tree at varied yaw/scale
- `rooftop_water_tank.obj` — stainless cylindrical rooftop water tank (`白鐵水塔`) on 4 angled legs
- `planter_hedge_unit.obj` — `4.5 m` granite median/sidewalk planter box with trimmed shrub hedge

## Vehicles, Ground-Floor Architecture & Road Details
- `sedan_taxi_taipei.obj` — iconic Taipei yellow taxi (`小黃`) with tinted windows, glowing roof sign & taillights (`+X`)
- `sedan_car_taipei.obj` — metallic silver commuter sedan (`+X`)
- `city_bus_taipei.obj` — `11.2 m` low-floor Taipei city bus with white/emerald livery & glowing amber route strip (`+X`)
- `shopfront_arcade_unit.obj` — Taipei *qilou* (`騎樓`) ground-floor arcade bay with matte ceiling, 4 discrete recessed LED panels & tinted storefront (`-Z`)
- `vertical_sign_unit.obj` — single-material backlit vertical projecting signboard panel (`直式招牌`), inset inside frame and color-overridden in `.scene`
- `vertical_sign_frame.obj` — galvanized steel perimeter frame, top rain hood, iron wall brackets & horizontal graphic divider bars
- `ac_unit_taipei.obj` — Taiwanese split-AC outdoor condenser (`冷氣室外機`, `0.85 × 0.65 × 0.35 m`) with circular fan grille & L-brackets (`-Z`)
- `balcony_bay_unit.obj` — `3.6 × 1.1 m` 3D concrete balcony slab with dark metal safety railing (`-Z`)
- `overhead_gantry_sign.obj` — `13.5 m` emerald-green Taiwanese arterial directional gantry truss spanning eastbound lanes (`-X`)
- `mrt_entrance_canopy.obj` — Taipei Metro curved steel-and-glass escalator entrance canopy with station totem pillar
- `youbike_rack_unit.obj` — YouBike 2.0 sidewalk bike-share rack with 3 stylized bicycles
- `drain_grate_unit.obj` — slotted cast-iron roadside storm-drain gutter grate (`水溝蓋`)
- `manhole_cover_unit.obj` — circular cast-iron street manhole cover
- `lane_arrow_unit.obj` — white thermoplastic straight lane-direction arrow (`+X`)
