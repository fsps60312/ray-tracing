# `render/deprecated-images/2027-01-02/`

Preserved pre-fix verification renders moved from `render/current-images/` (formerly `docs/renders/`) on 2027-01-02 before regenerating with:

- Texture-first flat-graphic props mapped to `assets/props/prop_atlas.png` (eliminating protruding 3D tube shadows on `sign_no_parking_tw.obj` and z-fighting / stacked triangles across all 11 MOTC signs and 15 flat-panel street/civic/storefront/ground props).
- Curved spherical chrome dome (`prop_mirror_chrome`, `Pr 0.004`) with exact radial outward normals and non-emissive safety-orange rim/hood on `convex_mirror_tw.obj`.
- Minimum vertical-sign clearance raised (`0.044 → 0.058`, clearing `vertical_sign_unit.obj` `[-0.0133, +0.0133]` above `0.0315..0.0420` horizontal fascias) and clearer sunlit viewpoints for `verify_brand_cafe_amber`, `verify_brand_tea_shop`, `verify_brand_eatery_chain`, and `verify_brand_telecom_3c`.
- `v0.40.0` church & doorplate retries (`verify_prop_church_facade_retry{1,2,3}.png`, `verify_prop_doorplate_tw_retry{1,2}.png`) preserved while fixing `+20 cm` church footing offset, `1 cm` doorplate shadow-bias stippling, `is_wall_mounted` LOS filtering, shaded arcade exclusion, and 3-ray facade LOS checks.
- Concave Phases 1.5–4 gallery retries (`taipei_concave_courtyard_tdr1.png`, `taipei_concave_wind_hole_tdr1.png` WDDM TDR black frames at 64 SPP; `taipei_concave_wind_hole_retry1.png` pre-guard viewpoint whose stepped wing was rejected by the stricter inward-alignment guard).

Any failed retry renders from the same run are kept alongside with `_retryN` suffixes.
