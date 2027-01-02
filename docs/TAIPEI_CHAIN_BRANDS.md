# Taipei City Chained-Brand Survey & Spatial Mapping

> **Data Source:** OpenStreetMap Overpass API (`ODbL v1.0`, `data/taipei/osm/taipei_brands.json`, `17,541` raw elements → **`5,584`** deduplicated chain branches across all 12 Taipei districts, `18 m` same-brand dedup), cross-referenced against public Taiwan market benchmarks (MOEA/FSC/retail disclosures). See [DATA_LICENSES.md](DATA_LICENSES.md) and [TAIPEI_URBAN_RULES.md](TAIPEI_URBAN_RULES.md).
>
> **Zero-Trademark Policy:** Real brand names exist **only** in this survey and the exported open-data index [`assets/taipei/brand_locations.json`](../assets/taipei/brand_locations.json). All 3D props and `assets/props/prop_atlas.png` tiles use strictly generic, trademark-free Taipei color-band & geometric storefront archetypes.

---

## 1. Key Spatial & Market Findings

| Metric | Finding |
|---|---|
| Total mapped chain POIs | **`5,584`** deduplicated branches (`134` OSM MRT station refs) |
| **Convenience store clustering** | **`50.2%`** of FamilyMart branches are within `100 m` of a 7-ELEVEN (`36.7%` vice versa) |
| **Drugstore rivalry** | **`37.8%`** of Watsons branches are within `150 m` of a COSMED |
| **Coffee rivalry** | **`25.8%`** of Starbucks branches are within `150 m` of a Louisa Coffee |
| **Fast-food rivalry** | **`34.6%`** of McDonald's branches are within `200 m` of a MOS Burger |
| **Bank density** | Median nearest-neighbor distance **`67.2 m`** across Taipei (`990` OSM vs `~1,000` FSC benchmark = **`99.0%`**) |
| **Highest MRT affinity (`<= 300 m`)** | 日藥本舖 / Tomod's **`87.5%`**, 可不可 **`76.9%`**, 迷客夏 **`66.7%`**, 吉野家/すき家/爭鮮 **`64.4%`**, COSMED **`60.8%`**, Subway **`60.0%`**, Watsons **`56.1%`**, POYA **`56.0%`** |
| **Lowest MRT affinity (`<= 300 m`)** | Costco **`0.0%`**, non-CPC fuel **`11.1%`**, Simple Mart **`14.5%`**, OK Mart **`16.7%`**, 3C chains **`22.2%`**, CPC fuel **`24.2%`** |

---

## 2. Category Breakdown & Zero-Trademark 3D Mapping

| Category | Deduplicated OSM Count | Mapped 3D Prop (`assets/props/`) |
|---|---:|---|
| Convenience stores | `1,808` | `storefront_convenience.obj` (`893`), `storefront_cvs_bluegreen.obj` (`627`), `storefront_cvs_redwhite.obj` (`288`) |
| Banks | `990` | `storefront_bank_fascia.obj` |
| Chain eateries & breakfast | `650` | `storefront_eatery_chain.obj` |
| Telecom, 3C & chain retail | `475` | `storefront_telecom_3c.obj` |
| Fast food | `342` | `storefront_fastfood.obj` |
| Coffee chains | `288` | `storefront_cafe_green.obj` (`120`), `storefront_cafe_amber.obj` (`168`) |
| Supermarkets & hypermarkets | `281` | `storefront_supermarket.obj` |
| Drugstores & pharmacies | `269` | `storefront_drugstore_coral.obj` (`143`), `storefront_pharmacy.obj` (`126`) |
| Hand-shaken tea chains | `221` | `storefront_tea_shop.obj` |
| Post offices (Chunghwa Post) | `180` | `storefront_bank_fascia.obj` (+ green vertical sign & curbside `postbox_taipei.obj`) |
| Fuel stations | `80` | `fuel_canopy_tw.obj` |

---

## 3. Chain Survey Table (OSM vs. Taipei Market Benchmarks)

| Brand / Group | OSM | Taipei Bench | Coverage | Median NN | MRT ≤ 300 m | 3D Prop |
|---|---:|---:|---:|---:|---:|---|
| 連鎖銀行分行 (華南/富邦/國泰/合庫/中信/一銀等) | `990` | `~1,000` | `99.0%` | `67.2 m` | `37.1%` | `storefront_bank_fascia.obj` |
| 7-ELEVEN (統一超商) | `893` | `~1,530` | `58.4%` | `164.2 m` | `34.2%` | `storefront_convenience.obj` |
| 全家 (FamilyMart) | `627` | `~550` | `114.0%*` | `183.2 m` | `34.8%` | `storefront_cvs_bluegreen.obj` |
| 連鎖零售 (寶島眼鏡/NET/蝦皮店到店/小北/義美) | `336` | — | — | `207.0 m` | `40.2%` | `storefront_telecom_3c.obj` |
| 連鎖早餐 (麥味登/呷尚寶/拉亞/美而美) | `237` | — | — | `225.5 m` | `30.0%` | `storefront_eatery_chain.obj` |
| 萊爾富 (Hi-Life) | `210` | `~185` | `113.5%*` | `336.1 m` | `25.7%` | `storefront_cvs_redwhite.obj` |
| 中華郵政 (郵局) | `180` | `~100+` | `180.0%*` | `554.4 m` | `28.9%` | `storefront_bank_fascia.obj` |
| 三商巧福/鬍鬚張/四海遊龍/梁社漢等 | `173` | — | — | `216.5 m` | `38.2%` | `storefront_eatery_chain.obj` |
| 八方雲集 | `153` | `~120` | `127.5%*` | `539.1 m` | `28.1%` | `storefront_eatery_chain.obj` |
| 全聯福利中心 (PX Mart) | `138` | `~140` | `98.6%` | `441.9 m` | `29.0%` | `storefront_supermarket.obj` |
| 星巴克 (Starbucks) | `120` | `~130` | `92.3%` | `429.1 m` | `47.5%` | `storefront_cafe_green.obj` |
| 康是美 (COSMED) | `102` | `~100` | `102.0%` | `398.5 m` | `60.8%` | `storefront_drugstore_coral.obj` |
| 屈臣氏 (Watsons) | `98` | `~110` | `89.1%` | `425.9 m` | `56.1%` | `storefront_pharmacy.obj` |
| 路易莎咖啡 (Louisa) | `96` | `~105` | `91.4%` | `420.2 m` | `46.9%` | `storefront_cafe_amber.obj` |
| 摩斯漢堡 (MOS Burger) | `93` | `~95` | `97.9%` | `493.5 m` | `45.2%` | `storefront_fastfood.obj` |
| 吉野家 / すき家 / 爭鮮 | `87` | — | — | `447.7 m` | `64.4%` | `storefront_eatery_chain.obj` |
| 三大電信 (台灣大哥大/遠傳/中華電信) | `85` | — | — | `183.4 m` | `49.4%` | `storefront_telecom_3c.obj` |
| 麥當勞 (McDonald's) | `81` | `~95` | `85.3%` | `776.5 m` | `48.1%` | `storefront_fastfood.obj` |
| OK超商 (OK Mart) | `78` | `~75` | `104.0%*` | `533.5 m` | `16.7%` | `storefront_cvs_redwhite.obj` |
| 茶湯會/大苑子/麻古/五桐號/得正 | `76` | — | — | `270.3 m` | `57.9%` | `storefront_tea_shop.obj` |
| 家樂福 / 萬家福 / 樂家康 | `70` | `~55` | `127.3%*` | `715.0 m` | `24.3%` | `storefront_supermarket.obj` |
| 美廉社 (Simple Mart) | `69` | `~90` | `76.7%` | `595.7 m` | `14.5%` | `storefront_supermarket.obj` |
| 漢堡王 / 頂呱呱 / 胖老爹 | `62` | — | — | `805.9 m` | `46.8%` | `storefront_fastfood.obj` |
| 台灣中油 (CPC) | `62` | `~65` | `95.4%` | `921.1 m` | `24.2%` | `fuel_canopy_tw.obj` |
| 50嵐 | `56` | `~65` | `86.2%` | `787.6 m` | `39.3%` | `storefront_tea_shop.obj` |
| 3C連鎖 (燦坤 / 全國電子) | `54` | `~20+` | — | `632.8 m` | `22.2%` | `storefront_telecom_3c.obj` |
| Subway | `45` | — | — | `832.2 m` | `60.0%` | `storefront_fastfood.obj` |
| 西雅圖 / 丹堤 / 怡客 | `41` | — | — | `626.7 m` | `34.1%` | `storefront_cafe_amber.obj` |
| 清心福全 | `39` | `~70` | `55.7%` | `1,034.8 m` | `35.9%` | `storefront_tea_shop.obj` |
| 必勝客 / 達美樂 | `36` | — | — | `1,106.3 m` | `47.2%` | `storefront_fastfood.obj` |
| 寶雅 (POYA) | `25` | `~35` | `71.4%` | `980.5 m` | `56.0%` | `storefront_drugstore_coral.obj` |
| 肯德基 (KFC) | `25` | `~28` | `89.3%` | `1,277.1 m` | `48.0%` | `storefront_fastfood.obj` |
| 85度C | `22` | — | — | `1,584.6 m` | `36.4%` | `storefront_cafe_amber.obj` |
| 丁丁 / 杏一藥局 | `20` | — | — | `1,220.2 m` | `25.0%` | `storefront_pharmacy.obj` |
| CoCo都可 | `19` | `~50` | `38.0%` | `735.4 m` | `42.1%` | `storefront_tea_shop.obj` |
| 迷客夏 (Milksha) | `18` | — | — | `1,070.3 m` | `66.7%` | `storefront_tea_shop.obj` |
| 台亞 / 全國 / 速邁樂加油站 | `18` | `~15` | `120.0%*` | `1,985.3 m` | `11.1%` | `fuel_canopy_tw.obj` |
| 日藥本舖 / Tomod's | `16` | — | — | `1,302.9 m` | `87.5%` | `storefront_drugstore_coral.obj` |
| 可不可熟成紅茶 | `13` | `~30` | `43.3%` | `981.3 m` | `76.9%` | `storefront_tea_shop.obj` |
| cama café | `9` | `~42` | `21.4%` | `789.8 m` | `33.3%` | `storefront_cafe_amber.obj` |
| 大樹藥局 | `8` | — | — | `1,916.8 m` | `50.0%` | `storefront_pharmacy.obj` |
| 好市多 (Costco) | `4` | `2` | `200.0%*` | `2,954.4 m` | `0.0%` | `storefront_supermarket.obj` |

*\*Coverage > 100% reflects rectangular district bounding boxes slightly overlapping adjacent New Taipei border strips (e.g., Xindian/Yonghe/Sanchong/Xizhi) and multi-entrance/postal sub-branches.*

---

## 4. 12-District Distribution (`assets/taipei/brand_locations.json`)

| District | Total | CVS | Bank | Coffee | Tea | Drugstore | Fast Food | Fuel |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 中山區 (Zhongshan) | `699` | `215` | `160` | `33` | `27` | `41` | `41` | `10` |
| 文山區 (Wenshan) | `684` | `206` | `74` | `27` | `40` | `33` | `41` | `19` |
| 大安區 (Da'an) | `626` | `188` | `143` | `43` | `23` | `37` | `38` | `9` |
| 中正區 (Zhongzheng) | `611` | `183` | `113` | `45` | `39` | `28` | `43` | `3` |
| 松山區 (Songshan) | `424` | `139` | `100` | `24` | `8` | `21` | `32` | `9` |
| 信義區 (Xinyi) | `413` | `130` | `82` | `16` | `16` | `18` | `26` | `1` |
| 大同區 (Datong) | `407` | `132` | `96` | `17` | `19` | `19` | `21` | `2` |
| 士林區 (Shilin) | `395` | `139` | `58` | `19` | `11` | `14` | `24` | `6` |
| 內湖區 (Neihu) | `391` | `144` | `58` | `21` | `5` | `18` | `19` | `6` |
| 南港區 (Nangang) | `353` | `118` | `50` | `18` | `12` | `11` | `26` | `7` |
| 萬華區 (Wanhua) | `331` | `112` | `39` | `16` | `15` | `20` | `14` | `2` |
| 北投區 (Beitou) | `250` | `102` | `17` | `9` | `6` | `9` | `17` | `6` |

---

## 5. How Locations Map into the 3D City Model

1. **Fetch:** `python3 tools/taipei/fetch_open_data.py --brands-only` downloads `data/taipei/osm/taipei_brands.json` (gitignored, ODbL v1.0).
2. **Analyze & Export:** `python3 tools/taipei/brands.py --summary --export assets/taipei/brand_locations.json` canonicalizes and deduplicates branches (`18 m` same-brand dedup).
3. **3D Placement (Pass `2d` in `tools/taipei/street_detail.py`):** Runs **before** procedural commercial zoning (Pass `2e`):
   - **Storefront chains:** Snap to the nearest eligible building edge within `42 m` (preferring road-facing edges via `corridor_grid`), mount the zero-trademark `prop_atlas.png` fascia proud (`0.0370` with arcade / `0.0045` flush), tint the projecting vertical sign (`vertical_sign_unit.obj`), and add a curbside `postbox_taipei.obj` at `中華郵政` branches.
   - **Fuel stations (`fuel_canopy_tw.obj`):** Orient parallel to the nearest road segment, skip active carriageways, and search a `0–16 m` forecourt ring when the OSM node sits under a roof polygon.
   - **Quota sync:** Claimed edges are added to `brand_building_edges` and counted in `arch_counts`/`arch_grid` so Pass `2e` balances procedural infill around real OSM branches instead of duplicating them.
4. **Refresh:** Re-run `make taipei-showcase && make taipei-full` (see [GALLERY.md](GALLERY.md) for all 11 visually verified `verify_brand_*.png` renders).

### Realized 3D Placement Counts

| Profile | Artifact | Atlas | Total Placed | Fuel Skipped |
|---|---|---:|---:|---:|
| `showcase` | `assets/taipei/taipei_city.rtb` (`19.74 MB`) | `2048×2829` | **`2,600`** | `0` (`13` fuel canopies) |
| `full` | `build/taipei/taipei_city.rtp` (`15.15 MB`, `352,176` inst) | `2048×2829` | **`5,219`** (`93.5%` of `5,584`) | `0` (`80` fuel canopies) |

*Full-profile per-prop counts:* `storefront_bank_fascia.obj` `1,118`, `storefront_convenience.obj` `824`, `storefront_eatery_chain.obj` `598`, `storefront_cvs_bluegreen.obj` `585`, `storefront_telecom_3c.obj` `442`, `storefront_fastfood.obj` `322`, `storefront_supermarket.obj` `259`, `storefront_cvs_redwhite.obj` `254`, `storefront_tea_shop.obj` `213`, `storefront_cafe_amber.obj` `159`, `storefront_drugstore_coral.obj` `131`, `storefront_pharmacy.obj` `119`, `storefront_cafe_green.obj` `115`, `fuel_canopy_tw.obj` `80`.
