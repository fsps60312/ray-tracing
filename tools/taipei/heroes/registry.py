"""Canonical Taipei hero building registry (SSOT).

Why: Eliminates coordinate/radius/label duplication between `tools/taipei/landmarks.py`
     (`LANDMARK_EXCLUSIONS`) and `tools/taipei/addresses.py` (`HERO_LANDMARKS`), and
     assigns stable `hero_id` + `slug` keys for on-demand `RTH1` hero streaming.
Depends on: HeroSpec (tools/taipei/heroes/spec.py).
Used by: tools/taipei/landmarks.py, tools/taipei/addresses.py, tools/taipei/heroes/validate.py.
"""

from __future__ import annotations

from .spec import HeroSpec

HERO_REGISTRY: tuple[HeroSpec, ...] = (
    HeroSpec(
        hero_id=1, slug="taipei_101",
        en_name="Taipei 101", zh_name="台北101",
        lat=25.033964, lon=121.564468, excl_r_world=1.35,
        zh_addr="信義區信義路五段7號", en_addr="Xinyi #7 Sec 5 Xinyi Rd",
        lod0_dist=14.0, lod1_dist=32.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=2, slug="nan_shan_plaza",
        en_name="Nan Shan Plaza", zh_name="南山廣場",
        lat=25.034250, lon=121.567350, excl_r_world=0.85,
        zh_addr="信義區松仁路100號", en_addr="Xinyi #100 Songren Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=3, slug="taipei_sky_tower",
        en_name="Taipei Sky Tower", zh_name="台北天空塔",
        lat=25.035900, lon=121.565300, excl_r_world=0.80,
        zh_addr="信義區松智路/松壽路口", en_addr="Xinyi Songzhi/Songshou",
        lod0_dist=10.0, lod1_dist=22.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=4, slug="fubon_a25",
        en_name="Fubon A25", zh_name="富邦A25總部",
        lat=25.038750, lon=121.569400, excl_r_world=0.85,
        zh_addr="信義區松高路77號", en_addr="Xinyi #77 Songgao Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=5, slug="cathay_landmark",
        en_name="Cathay Landmark", zh_name="國泰置地廣場",
        lat=25.039850, lon=121.566450, excl_r_world=0.78,
        zh_addr="信義區忠孝東路五段68號", en_addr="Xinyi #68 Sec 5 Zhongxiao E Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=6, slug="shin_kong_life_tower",
        en_name="Shin Kong Life Tower", zh_name="新光人壽保險摩天大樓",
        lat=25.046170, lon=121.515290, excl_r_world=0.72,
        zh_addr="中正區忠孝西路一段66號", en_addr="Zhongzheng #66 Sec 1 Zhongxiao W Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="skyscraper",
    ),
    HeroSpec(
        hero_id=7, slug="taipei_dome",
        en_name="Taipei Dome", zh_name="臺北大巨蛋",
        lat=25.042200, lon=121.560000, excl_r_world=1.65,
        zh_addr="信義區忠孝東路四段515號", en_addr="Xinyi #515 Sec 4 Zhongxiao E Rd",
        lod0_dist=11.0, lod1_dist=24.0, category="civic",
    ),
    HeroSpec(
        hero_id=8, slug="sun_yat_sen_memorial_hall",
        en_name="Sun Yat-sen Memorial Hall", zh_name="國父紀念館",
        lat=25.040000, lon=121.560200, excl_r_world=0.72,
        zh_addr="信義區仁愛路四段505號", en_addr="Xinyi #505 Sec 4 Ren'ai Rd",
        lod0_dist=9.0, lod1_dist=20.0, category="heritage",
    ),
    HeroSpec(
        hero_id=9, slug="longshan_temple",
        en_name="Longshan Temple", zh_name="艋舺龍山寺",
        lat=25.037200, lon=121.499900, excl_r_world=0.50,
        zh_addr="萬華區廣州街211號", en_addr="Wanhua #211 Guangzhou St",
        lod0_dist=8.0, lod1_dist=18.0, category="heritage",
    ),
    HeroSpec(
        hero_id=10, slug="cks_memorial_hall",
        en_name="CKS Memorial Hall", zh_name="國立中正紀念堂",
        lat=25.034810, lon=121.521520, excl_r_world=1.30,
        zh_addr="中正區中山南路21號", en_addr="Zhongzheng #21 Zhongshan S Rd",
        lod0_dist=11.0, lod1_dist=24.0, category="heritage",
    ),
    HeroSpec(
        hero_id=11, slug="national_concert_hall",
        en_name="National Concert Hall", zh_name="國家音樂廳",
        lat=25.036990, lon=121.519260, excl_r_world=0.92,
        zh_addr="中正區中山南路21-1號", en_addr="Zhongzheng #21-1 Zhongshan S Rd",
        lod0_dist=9.0, lod1_dist=20.0, category="heritage",
    ),
    HeroSpec(
        hero_id=12, slug="national_theater",
        en_name="National Theater", zh_name="國家戲劇院",
        lat=25.035320, lon=121.518250, excl_r_world=0.92,
        zh_addr="中正區中山南路21-1號", en_addr="Zhongzheng #21-1 Zhongshan S Rd",
        lod0_dist=9.0, lod1_dist=20.0, category="heritage",
    ),
    HeroSpec(
        hero_id=13, slug="liberty_square_paifang",
        en_name="Liberty Square Paifang", zh_name="自由廣場牌樓",
        lat=25.036650, lon=121.517720, excl_r_world=0.65,
        zh_addr="中正區中山南路21號", en_addr="Zhongzheng #21 Zhongshan S Rd",
        lod0_dist=9.0, lod1_dist=20.0, category="heritage",
    ),
    HeroSpec(
        hero_id=14, slug="beimen_north_gate",
        en_name="Beimen North Gate", zh_name="臺北府城北門 (承恩門)",
        lat=25.047720, lon=121.511210, excl_r_world=0.28,
        zh_addr="中正區忠孝西路一段", en_addr="Zhongzheng Sec 1 Zhongxiao W Rd",
        lod0_dist=7.0, lod1_dist=16.0, category="heritage",
    ),
    HeroSpec(
        hero_id=15, slug="grand_hotel",
        en_name="Grand Hotel", zh_name="圓山大飯店",
        lat=25.078550, lon=121.526200, excl_r_world=1.30,
        zh_addr="中山區中山北路四段1號", en_addr="Zhongshan #1 Sec 4 Zhongshan N Rd",
        lod0_dist=12.0, lod1_dist=28.0, category="heritage",
    ),
    HeroSpec(
        hero_id=16, slug="miramar_ferris_wheel",
        en_name="Miramar Ferris Wheel", zh_name="美麗華摩天輪",
        lat=25.083600, lon=121.557200, excl_r_world=0.75,
        zh_addr="中山區敬業三路20號", en_addr="Zhongshan #20 Jingye 3rd Rd",
        lod0_dist=10.0, lod1_dist=24.0, category="landmark",
    ),
    HeroSpec(
        hero_id=17, slug="presidential_office",
        en_name="Presidential Office", zh_name="中華民國總統府",
        lat=25.040000, lon=121.511900, excl_r_world=1.05,
        zh_addr="中正區重慶南路一段122號", en_addr="Zhongzheng #122 Sec 1 Chongqing S Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="heritage",
    ),
    HeroSpec(
        hero_id=18, slug="taipei_main_station",
        en_name="Taipei Main Station", zh_name="臺北車站",
        lat=25.047800, lon=121.517000, excl_r_world=1.10,
        zh_addr="中正區北平西路3號", en_addr="Zhongzheng #3 Beiping W Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="transit",
    ),
    HeroSpec(
        hero_id=19, slug="taipei_performing_arts_center",
        en_name="Taipei Performing Arts Center", zh_name="臺北表演藝術中心",
        lat=25.085000, lon=121.524170, excl_r_world=0.72,
        zh_addr="士林區劍潭路1號", en_addr="Shilin #1 Jiantan Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="civic",
    ),
    HeroSpec(
        hero_id=20, slug="taipei_music_center",
        en_name="Taipei Music Center", zh_name="臺北流行音樂中心",
        lat=25.052600, lon=121.607900, excl_r_world=1.00,
        zh_addr="南港區市民大道八段99號", en_addr="Nangang #99 Sec 8 Civic Blvd",
        lod0_dist=10.0, lod1_dist=22.0, category="civic",
    ),
    HeroSpec(
        hero_id=21, slug="songshan_airport_terminal",
        en_name="Songshan Airport Terminal", zh_name="臺北松山機場航廈",
        lat=25.063700, lon=121.551700, excl_r_world=1.00,
        zh_addr="松山區敦化北路340-9號", en_addr="Songshan #340-9 Dunhua N Rd",
        lod0_dist=10.0, lod1_dist=22.0, category="transit",
    ),
)

_BY_ID: dict[int, HeroSpec] = {h.hero_id: h for h in HERO_REGISTRY}
_BY_SLUG: dict[str, HeroSpec] = {h.slug: h for h in HERO_REGISTRY}


def get_hero_by_id(hero_id: int) -> HeroSpec | None:
    return _BY_ID.get(hero_id)


def get_hero_by_slug(slug: str) -> HeroSpec | None:
    return _BY_SLUG.get(slug)


def landmark_exclusions() -> tuple[tuple[str, float, float, float], ...]:
    """Compatibility projection for `tools/taipei/landmarks.py`."""
    return tuple((h.en_name, h.lat, h.lon, h.excl_r_world) for h in HERO_REGISTRY)


def hero_landmarks_table() -> tuple[tuple[str, float, float, float, str, str, str], ...]:
    """Compatibility projection for `tools/taipei/addresses.py`."""
    return tuple(
        (h.zh_name, h.lat, h.lon, h.excl_r_world, h.zh_addr, h.en_name, h.en_addr)
        for h in HERO_REGISTRY
    )
