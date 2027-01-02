#!/usr/bin/env python3
"""Zero-dependency TrueType (.ttf) subsetter & rasterizer for Taipei Traditional Chinese.

Why:
  Desktop Linux/Windows builds previously rendered the navigation HUD and Linux 3D street signs
  with an 8x8 ASCII-only bitmap font, dropping pure-Chinese road/building names. This tool builds
  a compact, self-contained zlib-compressed TrueType subset embedded in `src/ui/embedded_cjk_ttf.h`
  (ASCII + Latin/punctuation from DejaVu Sans, Traditional Chinese / CJK / Kana / fullwidth from
  Droid Sans Fallback, both rescaled to UPEM=256), and also exposes a pure-Python scanline text
  rasterizer used to paint crisp Chinese typography onto `assets/props/prop_atlas.png`.

Depends on:
  - /usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf (Apache-2.0)
  - /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf (Bitstream Vera / DejaVu license)
  - assets/taipei/taipei_places.bin (RTPL v1)
  - assets/taipei/road_labels.json

Used by:
  - src/ui/ttf_font.cpp (via generated src/ui/embedded_cjk_ttf.h)
  - tools/taipei/prop_textures.py (via rasterize_ttf_text_rgb)
"""

from __future__ import annotations

import json
import math
import pathlib
import struct
import sys
import zlib
from dataclasses import dataclass

ROOT = pathlib.Path(__file__).resolve().parents[1]
DROID_PATH = pathlib.Path("/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf")
DEJAVU_PATH = pathlib.Path("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")
PLACES_PATH = ROOT / "assets" / "taipei" / "taipei_places.bin"
ROADS_PATH = ROOT / "assets" / "taipei" / "road_labels.json"
OUT_HEADER = ROOT / "src" / "ui" / "embedded_cjk_ttf.h"

TARGET_UPEM = 256

EXTRA_TEXT = (
    "°·×—–…’“”ⅠⅡ、。（），－．／：！？「」『』【】～"
    "臺北市市政府捷運站出口樓層百貨商場廣場購物中心大樓入口導覽指南"
    "地下室停車場餐飲服飾生活娛樂影城美食街超市銀行書店咖啡茶飲藥妝"
    "診所醫院學校公園教堂廟宇時尚旗艦企業總部顧問法律金融迎賓大廳訪客"
    "景觀電影院國際名品商業設施辦公會議停讓注意行人號誌"
    "段路街巷弄號樓室之左右前後東西南北中"
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
)


def _table_checksum(data: bytes) -> int:
    pad = (-len(data)) & 3
    if pad:
        data += b"\x00" * pad
    total = 0
    for (word,) in struct.iter_unpack(">I", data):
        total = (total + word) & 0xFFFFFFFF
    return total


class TtfReader:
    """Minimal pure-Python TrueType SFNT reader (head/hhea/maxp/hmtx/cmap/loca/glyf)."""

    def __init__(self, data: bytes) -> None:
        self.data = data
        _, num_tables = struct.unpack_from(">IH", data, 0)
        self.tables: dict[str, tuple[int, int]] = {}
        for i in range(num_tables):
            tag, _, off, length = struct.unpack_from(">4sIII", data, 12 + i * 16)
            self.tables[tag.decode("latin1")] = (off, length)

        ho = self.tables["head"][0]
        self.upem = struct.unpack_from(">H", data, ho + 18)[0]
        self.loc_fmt = struct.unpack_from(">h", data, ho + 50)[0]

        hho = self.tables["hhea"][0]
        self.ascent, self.descent, self.line_gap = struct.unpack_from(">hhh", data, hho + 4)
        self.num_hmetrics = struct.unpack_from(">H", data, hho + 34)[0]

        self.num_glyphs = struct.unpack_from(">H", data, self.tables["maxp"][0] + 4)[0]

        hm_off = self.tables["hmtx"][0]
        self.hmtx: list[tuple[int, int]] = []
        last_adv = 0
        for g in range(self.num_glyphs):
            if g < self.num_hmetrics:
                adv, lsb = struct.unpack_from(">Hh", data, hm_off + g * 4)
                last_adv = adv
            else:
                (lsb,) = struct.unpack_from(">h", data, hm_off + self.num_hmetrics * 4 + (g - self.num_hmetrics) * 2)
                adv = last_adv
            self.hmtx.append((adv, lsb))

        lo = self.tables["loca"][0]
        if self.loc_fmt == 0:
            self.locas = [v * 2 for v in struct.unpack_from(f">{self.num_glyphs + 1}H", data, lo)]
        else:
            self.locas = list(struct.unpack_from(f">{self.num_glyphs + 1}I", data, lo))

        self.glyf_off = self.tables["glyf"][0]
        self.cmap = self._parse_cmap()

    def _parse_cmap(self) -> dict[int, int]:
        co = self.tables["cmap"][0]
        _, nsub = struct.unpack_from(">HH", self.data, co)
        out: dict[int, int] = {}
        # Prefer Unicode BMP (pid=0 or pid=3,eid=1) format 4
        candidates: list[tuple[int, int, int]] = []
        for i in range(nsub):
            pid, eid, soff = struct.unpack_from(">HHI", self.data, co + 4 + i * 8)
            so = co + soff
            fmt = struct.unpack_from(">H", self.data, so)[0]
            if fmt == 4:
                prio = 0 if (pid == 3 and eid == 1) else (1 if pid == 0 else 2)
                candidates.append((prio, so, fmt))
        candidates.sort()
        for _, so, _ in candidates:
            seg_cnt = struct.unpack_from(">H", self.data, so + 6)[0] // 2
            end_c = struct.unpack_from(f">{seg_cnt}H", self.data, so + 14)
            start_c = struct.unpack_from(f">{seg_cnt}H", self.data, so + 16 + seg_cnt * 2)
            id_delta = struct.unpack_from(f">{seg_cnt}h", self.data, so + 16 + seg_cnt * 4)
            id_ro_off = so + 16 + seg_cnt * 6
            id_ro = struct.unpack_from(f">{seg_cnt}H", self.data, id_ro_off)
            for s in range(seg_cnt):
                sc, ec, dl, ro = start_c[s], end_c[s], id_delta[s], id_ro[s]
                if sc == 0xFFFF:
                    break
                for cp in range(sc, ec + 1):
                    if ro == 0:
                        gid = (cp + dl) & 0xFFFF
                    else:
                        addr = id_ro_off + s * 2 + ro + (cp - sc) * 2
                        if addr + 2 > len(self.data):
                            gid = 0
                        else:
                            g = struct.unpack_from(">H", self.data, addr)[0]
                            gid = (g + dl) & 0xFFFF if g != 0 else 0
                    if gid and cp not in out:
                        out[cp] = gid
            if out:
                break
        return out

    def glyph_bytes(self, gid: int) -> bytes:
        s0, s1 = self.locas[gid], self.locas[gid + 1]
        if s1 <= s0:
            return b""
        return self.data[self.glyf_off + s0 : self.glyf_off + s1]

    def decode_simple_glyph(self, gid: int, scale: float = 1.0) -> tuple[list[list[tuple[float, float, bool]]], tuple[int, int, int, int]]:
        gb = self.glyph_bytes(gid)
        if len(gb) < 10:
            return [], (0, 0, 0, 0)
        nc, xmin, ymin, xmax, ymax = struct.unpack_from(">hhhhh", gb, 0)
        if nc <= 0:
            return [], (xmin, ymin, xmax, ymax)
        end_pts = struct.unpack_from(f">{nc}H", gb, 10)
        pos = 10 + nc * 2
        inst_len = struct.unpack_from(">H", gb, pos)[0]
        pos += 2 + inst_len
        n_pts = end_pts[-1] + 1
        flags: list[int] = []
        while len(flags) < n_pts:
            fl = gb[pos]
            pos += 1
            flags.append(fl)
            if fl & 0x08:
                rep = gb[pos]
                pos += 1
                flags.extend([fl] * rep)
        xs: list[int] = []
        cx = 0
        for fl in flags:
            if fl & 0x02:
                dx = gb[pos]
                pos += 1
                cx += dx if (fl & 0x10) else -dx
            elif not (fl & 0x10):
                (dx,) = struct.unpack_from(">h", gb, pos)
                pos += 2
                cx += dx
            xs.append(cx)
        ys: list[int] = []
        cy = 0
        for fl in flags:
            if fl & 0x04:
                dy = gb[pos]
                pos += 1
                cy += dy if (fl & 0x20) else -dy
            elif not (fl & 0x20):
                (dy,) = struct.unpack_from(">h", gb, pos)
                pos += 2
                cy += dy
            ys.append(cy)
        contours: list[list[tuple[float, float, bool]]] = []
        start = 0
        for ep in end_pts:
            c: list[tuple[float, float, bool]] = []
            for i in range(start, ep + 1):
                c.append((xs[i] * scale, ys[i] * scale, bool(flags[i] & 0x01)))
            contours.append(c)
            start = ep + 1
        return contours, (xmin, ymin, xmax, ymax)

    def decode_glyph_contours(self, gid: int, scale: float = 1.0, depth: int = 0) -> list[list[tuple[float, float, bool]]]:
        if depth > 8:
            return []
        gb = self.glyph_bytes(gid)
        if len(gb) < 10:
            return []
        (nc,) = struct.unpack_from(">h", gb, 0)
        if nc >= 0:
            cs, _ = self.decode_simple_glyph(gid, scale)
            return cs
        out: list[list[tuple[float, float, bool]]] = []
        pos = 10
        while pos + 4 <= len(gb):
            fl, cgid = struct.unpack_from(">HH", gb, pos)
            pos += 4
            if fl & 0x0001:  # ARG_1_AND_2_ARE_WORDS
                a1, a2 = struct.unpack_from(">hh", gb, pos)
                pos += 4
            else:
                a1, a2 = struct.unpack_from(">bb", gb, pos)
                pos += 2
            m00 = m11 = 1.0
            m01 = m10 = 0.0
            if fl & 0x0008:  # WE_HAVE_A_SCALE
                (sc,) = struct.unpack_from(">h", gb, pos)
                pos += 2
                m00 = m11 = sc / 16384.0
            elif fl & 0x0040:  # WE_HAVE_AN_X_AND_Y_SCALE
                sx, sy = struct.unpack_from(">hh", gb, pos)
                pos += 4
                m00 = sx / 16384.0
                m11 = sy / 16384.0
            elif fl & 0x0080:  # WE_HAVE_A_TWO_BY_TWO
                f00, f10, f01, f11 = struct.unpack_from(">hhhh", gb, pos)
                pos += 8
                m00 = f00 / 16384.0
                m10 = f10 / 16384.0
                m01 = f01 / 16384.0
                m11 = f11 / 16384.0
            dx = a1 * scale if (fl & 0x0002) else 0.0
            dy = a2 * scale if (fl & 0x0002) else 0.0
            sub = self.decode_glyph_contours(cgid, scale, depth + 1)
            for c in sub:
                out.append([(m00 * x + m01 * y + dx, m10 * x + m11 * y + dy, on) for x, y, on in c])
            if not (fl & 0x0020):  # MORE_COMPONENTS
                break
        return out


def _encode_simple_glyph(contours: list[list[tuple[float, float, bool]]]) -> bytes:
    """Encode simple contours into a compact, instruction-free TrueType glyph record."""
    if not contours:
        return b""
    all_pts: list[tuple[int, int, bool]] = []
    end_pts: list[int] = []
    for c in contours:
        if not c:
            continue
        for x, y, on in c:
            all_pts.append((int(round(x)), int(round(y)), on))
        end_pts.append(len(all_pts) - 1)
    if not end_pts:
        return b""
    xmin = min(p[0] for p in all_pts)
    xmax = max(p[0] for p in all_pts)
    ymin = min(p[1] for p in all_pts)
    ymax = max(p[1] for p in all_pts)
    out = bytearray()
    out += struct.pack(">hhhhh", len(end_pts), xmin, ymin, xmax, ymax)
    for ep in end_pts:
        out += struct.pack(">H", ep)
    out += struct.pack(">H", 0)  # instructionLength = 0
    flags = bytearray()
    xb = bytearray()
    yb = bytearray()
    px = py = 0
    for x, y, on in all_pts:
        dx = x - px
        dy = y - py
        px, py = x, y
        fl = 0x01 if on else 0x00
        if dx == 0:
            fl |= 0x10
        elif -255 <= dx <= 255:
            fl |= 0x02 | (0x10 if dx > 0 else 0x00)
            xb.append(abs(dx))
        else:
            xb += struct.pack(">h", dx)
        if dy == 0:
            fl |= 0x20
        elif -255 <= dy <= 255:
            fl |= 0x04 | (0x20 if dy > 0 else 0x00)
            yb.append(abs(dy))
        else:
            yb += struct.pack(">h", dy)
        flags.append(fl)
    out += flags + xb + yb
    return bytes(out)


def _remap_compound_glyph(gb: bytes, remap_fn, scale: float) -> bytes:
    """Remap compound glyph component IDs (and scale coords if scale != 1.0)."""
    nc, xmin, ymin, xmax, ymax = struct.unpack_from(">hhhhh", gb, 0)
    assert nc < 0
    xmin = int(round(xmin * scale))
    ymin = int(round(ymin * scale))
    xmax = int(round(xmax * scale))
    ymax = int(round(ymax * scale))
    out = bytearray(struct.pack(">hhhhh", nc, xmin, ymin, xmax, ymax))
    pos = 10
    while pos + 4 <= len(gb):
        fl, cgid = struct.unpack_from(">HH", gb, pos)
        pos += 4
        new_cgid = remap_fn(cgid)
        if fl & 0x0001:
            a1, a2 = struct.unpack_from(">hh", gb, pos)
            pos += 4
        else:
            a1, a2 = struct.unpack_from(">bb", gb, pos)
            pos += 2
        if (fl & 0x0002) and scale != 1.0:
            a1 = int(round(a1 * scale))
            a2 = int(round(a2 * scale))
        use_words = (fl & 0x0001) != 0 or not (-128 <= a1 <= 127 and -128 <= a2 <= 127)
        new_fl = fl & ~0x0100  # drop WE_HAVE_INSTRUCTIONS
        if use_words:
            new_fl |= 0x0001
        else:
            new_fl &= ~0x0001
        out += struct.pack(">HH", new_fl, new_cgid)
        if use_words:
            out += struct.pack(">hh", a1, a2)
        else:
            out += struct.pack(">bb", a1, a2)
        if fl & 0x0008:
            out += gb[pos : pos + 2]
            pos += 2
        elif fl & 0x0040:
            out += gb[pos : pos + 4]
            pos += 4
        elif fl & 0x0080:
            out += gb[pos : pos + 8]
            pos += 8
        if not (fl & 0x0020):
            break
    return bytes(out)


def _strip_simple_instructions(gb: bytes) -> bytes:
    """Keep a Droid simple glyph verbatim minus hinting bytecode (saves bytes & zero risk)."""
    if len(gb) < 10:
        return gb
    nc = struct.unpack_from(">h", gb, 0)[0]
    if nc <= 0:
        return gb
    end_pts_end = 10 + nc * 2
    inst_len = struct.unpack_from(">H", gb, end_pts_end)[0]
    return gb[:end_pts_end] + b"\x00\x00" + gb[end_pts_end + 2 + inst_len :]


def _build_cmap_format4(cp_to_gid: dict[int, int]) -> bytes:
    cps = sorted(cp for cp in cp_to_gid if 0 <= cp <= 0xFFFF and cp_to_gid[cp] > 0)
    # Group contiguous codepoints with constant gid - cp delta
    segs: list[tuple[int, int, int]] = []
    for cp in cps:
        gid = cp_to_gid[cp]
        delta = (gid - cp) & 0xFFFF
        if segs and segs[-1][1] + 1 == cp and segs[-1][2] == delta:
            segs[-1] = (segs[-1][0], cp, delta)
        else:
            segs.append((cp, cp, delta))
    segs.append((0xFFFF, 0xFFFF, 1))
    seg_cnt = len(segs)
    seg_cnt_x2 = seg_cnt * 2
    search_range = 2 * (1 << (seg_cnt.bit_length() - 1))
    entry_selector = seg_cnt.bit_length() - 1
    range_shift = seg_cnt_x2 - search_range

    sub = bytearray()
    sub += struct.pack(">HHHHHHH", 4, 16 + seg_cnt * 8, 0, seg_cnt_x2, search_range, entry_selector, range_shift)
    for _, ec, _ in segs:
        sub += struct.pack(">H", ec)
    sub += struct.pack(">H", 0)  # reservedPad
    for sc, _, _ in segs:
        sub += struct.pack(">H", sc)
    for _, _, dl in segs:
        sub += struct.pack(">H", dl)
    for _ in segs:
        sub += struct.pack(">H", 0)  # idRangeOffset = 0 (all segments use idDelta)
    hdr = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12)
    return hdr + bytes(sub)


def _assemble_ttf(tables: dict[str, bytes]) -> bytes:
    tags = sorted(tables.keys())
    nt = len(tags)
    max_pow2 = 1 << (nt.bit_length() - 1)
    search_range = max_pow2 * 16
    entry_selector = nt.bit_length() - 1
    range_shift = nt * 16 - search_range

    header_size = 12 + nt * 16
    offset = header_size
    records: list[tuple[str, int, int, int]] = []
    body = bytearray()
    head_offset = 0
    for tag in tags:
        data = tables[tag]
        if tag == "head":
            head_offset = offset
        cksum = _table_checksum(data)
        records.append((tag, cksum, offset, len(data)))
        body += data
        pad = (-len(data)) & 3
        if pad:
            body += b"\x00" * pad
        offset += len(data) + pad

    out = bytearray()
    out += struct.pack(">IHHHH", 0x00010000, nt, search_range, entry_selector, range_shift)
    for tag, cksum, off, length in records:
        out += struct.pack(">4sIII", tag.encode("latin1"), cksum, off, length)
    out += body

    whole_sum = _table_checksum(bytes(out))
    check_adj = (0xB1B0AFBA - whole_sum) & 0xFFFFFFFF
    struct.pack_into(">I", out, head_offset + 8, check_adj)
    return bytes(out)


def collect_required_codepoints() -> set[int]:
    cps: set[int] = set(range(0x20, 0x7F))
    for ch in EXTRA_TEXT:
        cps.add(ord(ch))
    if PLACES_PATH.exists():
        raw = PLACES_PATH.read_bytes()
        _, _, cnt, flags = struct.unpack_from("<4sIII", raw, 0)
        payload = zlib.decompress(raw[16:]) if (flags & 1) else raw[16:]
        pool_sz = struct.unpack_from("<I", payload, cnt * 28)[0]
        pool = payload[cnt * 28 + 4 : cnt * 28 + 4 + pool_sz].decode("utf-8", "replace")
        for ch in pool:
            if ord(ch) >= 0x20:
                cps.add(ord(ch))
    if ROADS_PATH.exists():
        rj = json.loads(ROADS_PATH.read_text(encoding="utf-8"))
        for entry in rj.get("names", []):
            seq = entry if isinstance(entry, list) else [entry]
            for s in seq:
                for ch in str(s):
                    if ord(ch) >= 0x20:
                        cps.add(ord(ch))
    return cps


def build_subset_ttf(cps: set[int]) -> tuple[bytes, dict[str, int]]:
    droid = TtfReader(DROID_PATH.read_bytes())
    dejavu = TtfReader(DEJAVU_PATH.read_bytes())
    assert droid.upem == TARGET_UPEM, f"Unexpected Droid UPEM={droid.upem}"
    dj_scale = TARGET_UPEM / float(dejavu.upem)

    # New glyph ID 0 is .notdef (empty box or Droid's gid 0)
    new_glyf: list[bytes] = []
    new_hmtx: list[tuple[int, int]] = []
    new_cmap: dict[int, int] = {}

    droid_map: dict[int, int] = {}
    dj_map: dict[int, int] = {}

    def add_glyph(raw: bytes, adv: int, lsb: int) -> int:
        gid = len(new_glyf)
        pad = (-len(raw)) & 3
        new_glyf.append(raw + b"\x00" * pad if pad else raw)
        new_hmtx.append((max(0, min(65535, int(adv))), max(-32768, min(32767, int(lsb)))))
        return gid

    # Glyph 0: simple rectangle .notdef
    notdef_rect = [[(24, 0, True), (24, 180, True), (156, 180, True), (156, 0, True)],
                   [(42, 18, True), (138, 18, True), (138, 162, True), (42, 162, True)]]
    add_glyph(_encode_simple_glyph(notdef_rect), 180, 24)

    def ensure_droid_gid(old_gid: int) -> int:
        if old_gid in droid_map:
            return droid_map[old_gid]
        adv, lsb = droid.hmtx[old_gid]
        gb = droid.glyph_bytes(old_gid)
        # Reserve slot first so recursive compound references work cleanly
        slot = add_glyph(b"", adv, lsb)
        droid_map[old_gid] = slot
        if len(gb) >= 10:
            nc = struct.unpack_from(">h", gb, 0)[0]
            if nc < 0:
                remapped = _remap_compound_glyph(gb, ensure_droid_gid, 1.0)
            else:
                remapped = _strip_simple_instructions(gb)
            pad = (-len(remapped)) & 3
            new_glyf[slot] = remapped + b"\x00" * pad if pad else remapped
        return slot

    def ensure_dejavu_gid(old_gid: int) -> int:
        if old_gid in dj_map:
            return dj_map[old_gid]
        adv, lsb = dejavu.hmtx[old_gid]
        contours = dejavu.decode_glyph_contours(old_gid, dj_scale)
        # Flatten DejaVu compound glyphs to simple contours to keep subset tiny & uniform
        raw = _encode_simple_glyph(contours) if contours else b""
        slot = add_glyph(raw, int(round(adv * dj_scale)), int(round(lsb * dj_scale)))
        dj_map[old_gid] = slot
        return slot

    from_droid = 0
    from_dejavu = 0
    skipped = 0
    for cp in sorted(cps):
        if cp < 0x80:
            if cp in dejavu.cmap:
                new_cmap[cp] = ensure_dejavu_gid(dejavu.cmap[cp])
                from_dejavu += 1
            elif cp in droid.cmap:
                new_cmap[cp] = ensure_droid_gid(droid.cmap[cp])
                from_droid += 1
            else:
                skipped += 1
        else:
            if cp in droid.cmap:
                new_cmap[cp] = ensure_droid_gid(droid.cmap[cp])
                from_droid += 1
            elif cp in dejavu.cmap:
                new_cmap[cp] = ensure_dejavu_gid(dejavu.cmap[cp])
                from_dejavu += 1
            else:
                skipped += 1

    # Assemble glyf + 32-bit loca
    glyf_buf = bytearray()
    locas: list[int] = [0]
    xmin_g, ymin_g, xmax_g, ymax_g = 32767, 32767, -32768, -32768
    max_adv = 0
    for i, gbytes in enumerate(new_glyf):
        glyf_buf += gbytes
        locas.append(len(glyf_buf))
        if len(gbytes) >= 10:
            _, x0, y0, x1, y1 = struct.unpack_from(">hhhhh", gbytes, 0)
            xmin_g = min(xmin_g, x0)
            ymin_g = min(ymin_g, y0)
            xmax_g = max(xmax_g, x1)
            ymax_g = max(ymax_g, y1)
        max_adv = max(max_adv, new_hmtx[i][0])
    if xmin_g > xmax_g:
        xmin_g, ymin_g, xmax_g, ymax_g = 0, -64, 256, 224

    num_glyphs = len(new_glyf)
    loca_buf = struct.pack(f">{len(locas)}I", *locas)
    hmtx_buf = b"".join(struct.pack(">Hh", adv, lsb) for adv, lsb in new_hmtx)
    cmap_buf = _build_cmap_format4(new_cmap)

    ascent = int(droid.ascent)
    descent = int(droid.descent)
    line_gap = int(droid.line_gap)
    # head (54 bytes), indexToLocFormat=1 (32-bit loca)
    head_buf = struct.pack(
        ">IIIIHHQQhhhhHHhhh",
        0x00010000,  # major/minorVersion
        0x00010000,  # fontRevision
        0,           # checkSumAdjustment (patched in _assemble_ttf)
        0x5F0F3CF5,  # magicNumber
        0x000B,      # flags
        TARGET_UPEM,
        0, 0,        # created / modified
        xmin_g, ymin_g, xmax_g, ymax_g,
        0, 6,        # macStyle, lowestRecPPEM
        2, 1, 0,     # fontDirectionHint, indexToLocFormat=1, glyphDataFormat=0
    )
    hhea_buf = struct.pack(
        ">IhhhHhhhhhh",
        0x00010000,
        ascent, descent, line_gap,
        max_adv, 0, 0, xmax_g,
        1, 0, 0,
    ) + b"\x00" * 8 + struct.pack(">hH", 0, num_glyphs)
    maxp_buf = struct.pack(">IH", 0x00010000, num_glyphs) + b"\x00" * 26

    ttf = _assemble_ttf({
        "cmap": cmap_buf,
        "glyf": bytes(glyf_buf),
        "head": head_buf,
        "hhea": hhea_buf,
        "hmtx": hmtx_buf,
        "loca": loca_buf,
        "maxp": maxp_buf,
    })
    stats = {
        "codepoints": len(new_cmap),
        "glyphs": num_glyphs,
        "from_droid": from_droid,
        "from_dejavu": from_dejavu,
        "skipped": skipped,
        "raw_bytes": len(ttf),
    }
    return ttf, stats


# ---------------------------------------------------------------------------
# Pure-Python TTF rasterizer (shared with tools/taipei/prop_textures.py)
# ---------------------------------------------------------------------------
_CACHED_READER: TtfReader | None = None
_CACHED_DJ: TtfReader | None = None


def _get_readers() -> tuple[TtfReader, TtfReader]:
    global _CACHED_READER, _CACHED_DJ
    if _CACHED_READER is None:
        _CACHED_READER = TtfReader(DROID_PATH.read_bytes())
    if _CACHED_DJ is None:
        _CACHED_DJ = TtfReader(DEJAVU_PATH.read_bytes())
    return _CACHED_READER, _CACHED_DJ


def _flatten_contour_edges(contour: list[tuple[float, float, bool]], scale_x: float, scale_y: float, oy: float) -> list[tuple[float, float, float, float]]:
    n = len(contour)
    if n < 2:
        return []
    # Expand implied on-curve midpoints and start on an on-curve point
    pts: list[tuple[float, float, bool]] = []
    for i in range(n):
        x0, y0, on0 = contour[i]
        x1, y1, on1 = contour[(i + 1) % n]
        pts.append((x0, y0, on0))
        if not on0 and not on1:
            pts.append((0.5 * (x0 + x1), 0.5 * (y0 + y1), True))
    first_on = next((i for i, p in enumerate(pts) if p[2]), -1)
    if first_on < 0:
        return []
    ordered = pts[first_on:] + pts[:first_on]
    m = len(ordered)
    edges: list[tuple[float, float, float, float]] = []
    i = 0
    sx, sy, _ = ordered[0]
    p0x, p0y = sx * scale_x, oy - sy * scale_y
    while i < m:
        nxt = ordered[(i + 1) % m]
        if nxt[2]:
            p2x, p2y = nxt[0] * scale_x, oy - nxt[1] * scale_y
            edges.append((p0x, p0y, p2x, p2y))
            p0x, p0y = p2x, p2y
            i += 1
        else:
            ctrl = nxt
            end = ordered[(i + 2) % m]
            p1x, p1y = ctrl[0] * scale_x, oy - ctrl[1] * scale_y
            p2x, p2y = end[0] * scale_x, oy - end[1] * scale_y
            chord = math.hypot(p1x - p0x, p1y - p0y) + math.hypot(p2x - p1x, p2y - p1y)
            steps = max(2, min(14, int(math.ceil(chord * 0.6))))
            px, py = p0x, p0y
            for s in range(1, steps + 1):
                t = s / steps
                it = 1.0 - t
                qx = it * it * p0x + 2.0 * it * t * p1x + t * t * p2x
                qy = it * it * p0y + 2.0 * it * t * p1y + t * t * p2y
                edges.append((px, py, qx, qy))
                px, py = qx, qy
            p0x, p0y = p2x, p2y
            i += 2
    return edges


def measure_ttf_text_width(text: str, pixel_height: float) -> float:
    droid, dj = _get_readers()
    w = 0.0
    for ch in text:
        cp = ord(ch)
        if cp < 0x80 and cp in dj.cmap:
            adv = dj.hmtx[dj.cmap[cp]][0] * (pixel_height / dj.upem)
        elif cp in droid.cmap:
            adv = droid.hmtx[droid.cmap[cp]][0] * (pixel_height / droid.upem)
        elif cp in dj.cmap:
            adv = dj.hmtx[dj.cmap[cp]][0] * (pixel_height / dj.upem)
        else:
            adv = pixel_height * 0.55
        w += adv
    return w


def rasterize_ttf_text_rgb(
    buf: bytearray,
    buf_w: int,
    buf_h: int,
    text: str,
    x: float,
    baseline_y: float,
    pixel_height: float,
    rgb: tuple[int, int, int],
    align: str = "left",
    alpha: float = 1.0,
) -> float:
    """Anti-aliased 4x-supersampled scanline TTF text blit into RGB bytearray."""
    droid, dj = _get_readers()
    tw = measure_ttf_text_width(text, pixel_height)
    pen_x = x - tw * 0.5 if align == "center" else (x - tw if align == "right" else x)
    cr, cg, cb = rgb
    sub_n = 4
    for ch in text:
        cp = ord(ch)
        if cp < 0x80 and cp in dj.cmap:
            rd, gid = dj, dj.cmap[cp]
        elif cp in droid.cmap:
            rd, gid = droid, droid.cmap[cp]
        elif cp in dj.cmap:
            rd, gid = dj, dj.cmap[cp]
        else:
            pen_x += pixel_height * 0.55
            continue
        sc = pixel_height / float(rd.upem)
        adv = rd.hmtx[gid][0] * sc
        contours = rd.decode_glyph_contours(gid, 1.0)
        if contours:
            edges: list[tuple[float, float, float, float]] = []
            for c in contours:
                edges.extend(_flatten_contour_edges(c, sc, sc, baseline_y))
            edges = [(pen_x + x0, y0, pen_x + x1, y1) for (x0, y0, x1, y1) in edges if abs(y1 - y0) > 1e-6]
            if edges:
                min_x = max(0, int(math.floor(min(min(e[0], e[2]) for e in edges))) - 1)
                max_x = min(buf_w - 1, int(math.ceil(max(max(e[0], e[2]) for e in edges))) + 1)
                min_y = max(0, int(math.floor(min(min(e[1], e[3]) for e in edges))) - 1)
                max_y = min(buf_h - 1, int(math.ceil(max(max(e[1], e[3]) for e in edges))) + 1)
                w_span = max_x - min_x + 1
                if w_span > 0 and max_y >= min_y:
                    cov = [0.0] * w_span
                    for py in range(min_y, max_y + 1):
                        for i in range(w_span):
                            cov[i] = 0.0
                        for sy in range(sub_n):
                            ys = py + (sy + 0.5) / sub_n
                            crossings: list[tuple[float, int]] = []
                            for x0, y0, x1, y1 in edges:
                                if (y0 <= ys < y1) or (y1 <= ys < y0):
                                    t = (ys - y0) / (y1 - y0)
                                    xc = x0 + t * (x1 - x0)
                                    crossings.append((xc, 1 if y1 > y0 else -1))
                            if not crossings:
                                continue
                            crossings.sort(key=lambda it: it[0])
                            wind = 0
                            idx = 0
                            nc_x = len(crossings)
                            for i in range(w_span):
                                px = min_x + i + 0.5
                                while idx < nc_x and crossings[idx][0] <= px:
                                    wind += crossings[idx][1]
                                    idx += 1
                                if wind != 0:
                                    cov[i] += 1.0 / sub_n
                        row_off = py * buf_w * 3
                        for i in range(w_span):
                            a = cov[i] * alpha
                            if a <= 0.004:
                                continue
                            o = row_off + (min_x + i) * 3
                            ia = 1.0 - a
                            buf[o + 0] = int(min(255, max(0, round(buf[o + 0] * ia + cr * a))))
                            buf[o + 1] = int(min(255, max(0, round(buf[o + 1] * ia + cg * a))))
                            buf[o + 2] = int(min(255, max(0, round(buf[o + 2] * ia + cb * a))))
        pen_x += adv
    return tw


def write_cpp_header(out_path: pathlib.Path, ttf_bytes: bytes, stats: dict[str, int]) -> int:
    comp = zlib.compress(ttf_bytes, 9)
    lines = [
        "#pragma once",
        "",
        "#ifdef __wasm__",
        '#error "Desktop-only CJK TTF font must never be compiled into rt_core.wasm"',
        "#endif",
        "",
        "// Auto-generated by tools/build_cjk_font.py — DO NOT HAND-EDIT.",
        "// Why: Embedded zero-dependency Traditional Chinese + ASCII TrueType subset for desktop",
        "//      HUD labels and cross-platform 3D street signs (never compiled into rt_core.wasm).",
        "// Fonts: Droid Sans Fallback (Apache-2.0) + DejaVu Sans (Bitstream Vera / DejaVu).",
        "// Used by: src/ui/ttf_font.cpp.",
        f"// Coverage: {stats['codepoints']} codepoints, {stats['glyphs']} glyphs "
        f"(raw={len(ttf_bytes)} B, zlib={len(comp)} B).",
        "",
        "#include <cstdint>",
        "",
        "namespace rt {",
        "",
        f"inline constexpr uint32_t kEmbeddedCjkTtfRawSize = {len(ttf_bytes)}u;",
        f"inline constexpr uint32_t kEmbeddedCjkTtfZlibSize = {len(comp)}u;",
        "inline constexpr uint8_t kEmbeddedCjkTtfZlib[] = {",
    ]
    for i in range(0, len(comp), 20):
        chunk = ", ".join(f"0x{b:02x}" for b in comp[i : i + 20])
        lines.append(f"    {chunk},")
    lines += [
        "};",
        "",
        "} // namespace rt",
        "",
    ]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")
    return len(comp)


def self_test_ttf(ttf_bytes: bytes) -> None:
    rd = TtfReader(ttf_bytes)
    assert rd.upem == TARGET_UPEM
    for ch in ("A", "1", "臺", "北", "忠", "孝", "東", "路", "站", "·"):
        cp = ord(ch)
        assert cp in rd.cmap, f"Missing '{ch}' (U+{cp:04X}) in subset cmap"
        gid = rd.cmap[cp]
        contours = rd.decode_glyph_contours(gid)
        assert contours and any(len(c) >= 3 for c in contours), f"Empty contours for '{ch}' gid={gid}"


def main() -> int:
    if not DROID_PATH.exists() or not DEJAVU_PATH.exists():
        print(f"ERROR: Missing system fonts: {DROID_PATH} or {DEJAVU_PATH}", file=sys.stderr)
        return 1
    cps = collect_required_codepoints()
    ttf_bytes, stats = build_subset_ttf(cps)
    self_test_ttf(ttf_bytes)
    comp_len = write_cpp_header(OUT_HEADER, ttf_bytes, stats)
    print(
        f"[cjk_font] Wrote {OUT_HEADER.relative_to(ROOT)}: "
        f"cps={stats['codepoints']} (droid={stats['from_droid']}, dejavu={stats['from_dejavu']}, skip={stats['skipped']}), "
        f"glyphs={stats['glyphs']}, raw={len(ttf_bytes)/1024:.1f} KB, zlib={comp_len/1024:.1f} KB"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
