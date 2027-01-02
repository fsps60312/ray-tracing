#include "ui/ttf_font.h"
#include "io/deflate.h"
#include "ui/embedded_cjk_ttf.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rt {
namespace {

[[nodiscard]] uint16_t rd_u16_be(const uint8_t* p) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8u) |
                                 static_cast<uint16_t>(p[1]));
}

[[nodiscard]] int16_t rd_i16_be(const uint8_t* p) noexcept {
    return static_cast<int16_t>(rd_u16_be(p));
}

[[nodiscard]] uint32_t rd_u32_be(const uint8_t* p) noexcept {
    return (static_cast<uint32_t>(p[0]) << 24u) |
           (static_cast<uint32_t>(p[1]) << 16u) |
           (static_cast<uint32_t>(p[2]) << 8u) |
           static_cast<uint32_t>(p[3]);
}

[[nodiscard]] bool tag_eq(const uint8_t* p, const char t[4]) noexcept {
    return p[0] == static_cast<uint8_t>(t[0]) &&
           p[1] == static_cast<uint8_t>(t[1]) &&
           p[2] == static_cast<uint8_t>(t[2]) &&
           p[3] == static_cast<uint8_t>(t[3]);
}

} // namespace

uint32_t decode_utf8(std::string_view s, size_t& pos) noexcept {
    if (pos >= s.size()) return 0u;
    const auto b0 = static_cast<uint8_t>(s[pos]);
    if (b0 < 0x80u) {
        ++pos;
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u && pos + 1u < s.size()) {
        const auto b1 = static_cast<uint8_t>(s[pos + 1u]);
        if ((b1 & 0xC0u) == 0x80u) {
            pos += 2u;
            return ((static_cast<uint32_t>(b0 & 0x1Fu)) << 6u) |
                   static_cast<uint32_t>(b1 & 0x3Fu);
        }
    } else if ((b0 & 0xF0u) == 0xE0u && pos + 2u < s.size()) {
        const auto b1 = static_cast<uint8_t>(s[pos + 1u]);
        const auto b2 = static_cast<uint8_t>(s[pos + 2u]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            pos += 3u;
            return ((static_cast<uint32_t>(b0 & 0x0Fu)) << 12u) |
                   ((static_cast<uint32_t>(b1 & 0x3Fu)) << 6u) |
                   static_cast<uint32_t>(b2 & 0x3Fu);
        }
    } else if ((b0 & 0xF8u) == 0xF0u && pos + 3u < s.size()) {
        const auto b1 = static_cast<uint8_t>(s[pos + 1u]);
        const auto b2 = static_cast<uint8_t>(s[pos + 2u]);
        const auto b3 = static_cast<uint8_t>(s[pos + 3u]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
            pos += 4u;
            return ((static_cast<uint32_t>(b0 & 0x07u)) << 18u) |
                   ((static_cast<uint32_t>(b1 & 0x3Fu)) << 12u) |
                   ((static_cast<uint32_t>(b2 & 0x3Fu)) << 6u) |
                   static_cast<uint32_t>(b3 & 0x3Fu);
        }
    }
    ++pos;
    return 0xFFFDu;
}

bool TtfFont::load_from_ttf(std::span<const uint8_t> ttf_bytes) {
    loaded_ = false;
    cmap_.clear();
    data_.assign(ttf_bytes.begin(), ttf_bytes.end());
    if (data_.size() < 12u) return false;

    const uint16_t num_tables = rd_u16_be(data_.data() + 4u);
    if (data_.size() < 12u + static_cast<size_t>(num_tables) * 16u) return false;

    struct TableRef {
        uint32_t off = 0u;
        uint32_t len = 0u;
    };
    TableRef t_head{}, t_hhea{}, t_maxp{}, t_hmtx{}, t_cmap{}, t_loca{}, t_glyf{};
    for (uint16_t i = 0u; i < num_tables; ++i) {
        const uint8_t* rec = data_.data() + 12u + static_cast<size_t>(i) * 16u;
        const uint32_t off = rd_u32_be(rec + 8u);
        const uint32_t len = rd_u32_be(rec + 12u);
        if (static_cast<size_t>(off) + static_cast<size_t>(len) > data_.size()) return false;
        if (tag_eq(rec, "head")) t_head = {off, len};
        else if (tag_eq(rec, "hhea")) t_hhea = {off, len};
        else if (tag_eq(rec, "maxp")) t_maxp = {off, len};
        else if (tag_eq(rec, "hmtx")) t_hmtx = {off, len};
        else if (tag_eq(rec, "cmap")) t_cmap = {off, len};
        else if (tag_eq(rec, "loca")) t_loca = {off, len};
        else if (tag_eq(rec, "glyf")) t_glyf = {off, len};
    }
    if (t_head.len < 54u || t_hhea.len < 36u || t_maxp.len < 6u ||
        t_hmtx.len < 4u || t_cmap.len < 4u || t_loca.len < 4u || t_glyf.len == 0u) {
        return false;
    }

    upem_ = rd_u16_be(data_.data() + t_head.off + 18u);
    loc_format_ = rd_i16_be(data_.data() + t_head.off + 50u);
    if (upem_ == 0u) return false;

    ascent_ = rd_i16_be(data_.data() + t_hhea.off + 4u);
    descent_ = rd_i16_be(data_.data() + t_hhea.off + 6u);
    num_hmetrics_ = rd_u16_be(data_.data() + t_hhea.off + 34u);
    num_glyphs_ = rd_u16_be(data_.data() + t_maxp.off + 4u);
    if (num_glyphs_ == 0u || num_hmetrics_ == 0u) return false;

    hmtx_off_ = t_hmtx.off;
    loca_off_ = t_loca.off;
    glyf_off_ = t_glyf.off;

    const size_t min_loca = (loc_format_ == 0)
                                ? (static_cast<size_t>(num_glyphs_ + 1u) * 2u)
                                : (static_cast<size_t>(num_glyphs_ + 1u) * 4u);
    if (t_loca.len < min_loca) return false;

    // Parse cmap subtables (prefer format 12 if present, else format 4 Unicode BMP)
    const uint16_t nsub = rd_u16_be(data_.data() + t_cmap.off + 2u);
    uint32_t fmt4_off = 0u;
    uint32_t fmt12_off = 0u;
    int fmt4_prio = 99;
    for (uint16_t i = 0u; i < nsub; ++i) {
        const size_t rec_off = static_cast<size_t>(t_cmap.off) + 4u + static_cast<size_t>(i) * 8u;
        if (rec_off + 8u > data_.size()) break;
        const uint16_t pid = rd_u16_be(data_.data() + rec_off);
        const uint16_t eid = rd_u16_be(data_.data() + rec_off + 2u);
        const uint32_t soff = t_cmap.off + rd_u32_be(data_.data() + rec_off + 4u);
        if (static_cast<size_t>(soff) + 4u > data_.size()) continue;
        const uint16_t fmt = rd_u16_be(data_.data() + soff);
        if (fmt == 12u && (pid == 0u || (pid == 3u && eid == 10u))) {
            fmt12_off = soff;
        } else if (fmt == 4u) {
            const int prio = (pid == 3u && eid == 1u) ? 0 : (pid == 0u ? 1 : 2);
            if (prio < fmt4_prio) {
                fmt4_prio = prio;
                fmt4_off = soff;
            }
        }
    }

    if (fmt4_off != 0u && static_cast<size_t>(fmt4_off) + 16u <= data_.size()) {
        const uint16_t seg_cnt = static_cast<uint16_t>(rd_u16_be(data_.data() + fmt4_off + 6u) / 2u);
        const size_t end_off = static_cast<size_t>(fmt4_off) + 14u;
        const size_t start_off = end_off + static_cast<size_t>(seg_cnt) * 2u + 2u;
        const size_t delta_off = start_off + static_cast<size_t>(seg_cnt) * 2u;
        const size_t ro_off = delta_off + static_cast<size_t>(seg_cnt) * 2u;
        if (ro_off + static_cast<size_t>(seg_cnt) * 2u <= data_.size()) {
            for (uint16_t s = 0u; s < seg_cnt; ++s) {
                const uint16_t ec = rd_u16_be(data_.data() + end_off + static_cast<size_t>(s) * 2u);
                const uint16_t sc = rd_u16_be(data_.data() + start_off + static_cast<size_t>(s) * 2u);
                const int16_t dl = rd_i16_be(data_.data() + delta_off + static_cast<size_t>(s) * 2u);
                const uint16_t ro = rd_u16_be(data_.data() + ro_off + static_cast<size_t>(s) * 2u);
                if (sc == 0xFFFFu) break;
                for (uint32_t cp = sc; cp <= ec; ++cp) {
                    uint16_t gid = 0u;
                    if (ro == 0u) {
                        gid = static_cast<uint16_t>(static_cast<int32_t>(cp) + static_cast<int32_t>(dl));
                    } else {
                        const size_t addr = ro_off + static_cast<size_t>(s) * 2u +
                                            static_cast<size_t>(ro) + (cp - sc) * 2u;
                        if (addr + 2u <= data_.size()) {
                            const uint16_t g = rd_u16_be(data_.data() + addr);
                            if (g != 0u) {
                                gid = static_cast<uint16_t>(static_cast<int32_t>(g) + static_cast<int32_t>(dl));
                            }
                        }
                    }
                    if (gid != 0u && gid < num_glyphs_) {
                        cmap_[cp] = gid;
                    }
                }
            }
        }
    }

    if (fmt12_off != 0u && static_cast<size_t>(fmt12_off) + 16u <= data_.size()) {
        const uint32_t n_groups = rd_u32_be(data_.data() + fmt12_off + 12u);
        for (uint32_t g = 0u; g < n_groups; ++g) {
            const size_t off = static_cast<size_t>(fmt12_off) + 16u + static_cast<size_t>(g) * 12u;
            if (off + 12u > data_.size()) break;
            const uint32_t sc = rd_u32_be(data_.data() + off);
            const uint32_t ec = rd_u32_be(data_.data() + off + 4u);
            const uint32_t sgid = rd_u32_be(data_.data() + off + 8u);
            if (ec < sc || (ec - sc) > 65536u) continue;
            for (uint32_t cp = sc; cp <= ec; ++cp) {
                const uint32_t gid = sgid + (cp - sc);
                if (gid != 0u && gid < num_glyphs_) {
                    cmap_[cp] = static_cast<uint16_t>(gid);
                }
            }
        }
    }

    loaded_ = !cmap_.empty();
    return loaded_;
}

bool TtfFont::load_embedded_cjk() {
    std::vector<uint8_t> raw;
    const std::span<const uint8_t> src{kEmbeddedCjkTtfZlib, kEmbeddedCjkTtfZlibSize};
    if (!inflate_zlib(src, raw, kEmbeddedCjkTtfRawSize)) {
        return false;
    }
    return load_from_ttf(raw);
}

const TtfFont& TtfFont::shared_cjk() {
    static TtfFont s_font;
    static bool s_tried = false;
    if (!s_tried) {
        s_tried = true;
        (void)s_font.load_embedded_cjk();
    }
    return s_font;
}

uint16_t TtfFont::lookup_glyph(uint32_t codepoint) const noexcept {
    const auto it = cmap_.find(codepoint);
    return (it != cmap_.end()) ? it->second : 0u;
}

float TtfFont::glyph_advance(uint32_t codepoint, float pixel_height) const noexcept {
    if (!loaded_ || upem_ == 0u) return pixel_height * 0.55f;
    if (codepoint == 0x20u) {
        const uint16_t sp_gid = lookup_glyph(0x20u);
        if (sp_gid != 0u) {
            const uint16_t idx = std::min<uint16_t>(sp_gid, static_cast<uint16_t>(num_hmetrics_ - 1u));
            const size_t off = static_cast<size_t>(hmtx_off_) + static_cast<size_t>(idx) * 4u;
            if (off + 2u <= data_.size()) {
                return static_cast<float>(rd_u16_be(data_.data() + off)) * (pixel_height / static_cast<float>(upem_));
            }
        }
        return pixel_height * 0.30f;
    }
    const uint16_t gid = lookup_glyph(codepoint);
    const uint16_t idx = std::min<uint16_t>(gid, static_cast<uint16_t>(num_hmetrics_ - 1u));
    const size_t off = static_cast<size_t>(hmtx_off_) + static_cast<size_t>(idx) * 4u;
    if (off + 2u > data_.size()) return pixel_height * 0.55f;
    return static_cast<float>(rd_u16_be(data_.data() + off)) * (pixel_height / static_cast<float>(upem_));
}

bool TtfFont::extract_simple_glyph(uint16_t gid, std::vector<std::vector<ContourPt>>& out) const {
    if (gid >= num_glyphs_) return false;
    uint32_t s0 = 0u, s1 = 0u;
    if (loc_format_ == 0) {
        s0 = static_cast<uint32_t>(rd_u16_be(data_.data() + loca_off_ + static_cast<size_t>(gid) * 2u)) * 2u;
        s1 = static_cast<uint32_t>(rd_u16_be(data_.data() + loca_off_ + static_cast<size_t>(gid + 1u) * 2u)) * 2u;
    } else {
        s0 = rd_u32_be(data_.data() + loca_off_ + static_cast<size_t>(gid) * 4u);
        s1 = rd_u32_be(data_.data() + loca_off_ + static_cast<size_t>(gid + 1u) * 4u);
    }
    if (s1 <= s0) return true;
    const size_t g_start = static_cast<size_t>(glyf_off_) + static_cast<size_t>(s0);
    const size_t g_end = static_cast<size_t>(glyf_off_) + static_cast<size_t>(s1);
    if (g_end > data_.size() || g_end - g_start < 10u) return false;

    const uint8_t* gb = data_.data() + g_start;
    const size_t gl = g_end - g_start;
    const int16_t nc = rd_i16_be(gb);
    if (nc <= 0) return true;
    if (10u + static_cast<size_t>(nc) * 2u + 2u > gl) return false;

    std::vector<uint16_t> end_pts(static_cast<size_t>(nc));
    for (int16_t i = 0; i < nc; ++i) {
        end_pts[static_cast<size_t>(i)] = rd_u16_be(gb + 10u + static_cast<size_t>(i) * 2u);
    }
    size_t pos = 10u + static_cast<size_t>(nc) * 2u;
    const uint16_t inst_len = rd_u16_be(gb + pos);
    pos += 2u + static_cast<size_t>(inst_len);
    if (pos > gl) return false;

    const size_t n_pts = static_cast<size_t>(end_pts.back()) + 1u;
    if (n_pts > 4096u) return false;

    std::vector<uint8_t> flags;
    flags.reserve(n_pts);
    while (flags.size() < n_pts && pos < gl) {
        const uint8_t fl = gb[pos++];
        flags.push_back(fl);
        if ((fl & 0x08u) != 0u && pos < gl) {
            const uint8_t rep = gb[pos++];
            for (uint8_t r = 0u; r < rep && flags.size() < n_pts; ++r) {
                flags.push_back(fl);
            }
        }
    }
    if (flags.size() != n_pts) return false;

    std::vector<int32_t> xs(n_pts, 0);
    int32_t cx = 0;
    for (size_t i = 0u; i < n_pts; ++i) {
        const uint8_t fl = flags[i];
        if ((fl & 0x02u) != 0u) {
            if (pos >= gl) return false;
            const int32_t dx = static_cast<int32_t>(gb[pos++]);
            cx += ((fl & 0x10u) != 0u) ? dx : -dx;
        } else if ((fl & 0x10u) == 0u) {
            if (pos + 2u > gl) return false;
            cx += static_cast<int32_t>(rd_i16_be(gb + pos));
            pos += 2u;
        }
        xs[i] = cx;
    }

    std::vector<int32_t> ys(n_pts, 0);
    int32_t cy = 0;
    for (size_t i = 0u; i < n_pts; ++i) {
        const uint8_t fl = flags[i];
        if ((fl & 0x04u) != 0u) {
            if (pos >= gl) return false;
            const int32_t dy = static_cast<int32_t>(gb[pos++]);
            cy += ((fl & 0x20u) != 0u) ? dy : -dy;
        } else if ((fl & 0x20u) == 0u) {
            if (pos + 2u > gl) return false;
            cy += static_cast<int32_t>(rd_i16_be(gb + pos));
            pos += 2u;
        }
        ys[i] = cy;
    }

    size_t start = 0u;
    for (const uint16_t ep : end_pts) {
        const size_t end = static_cast<size_t>(ep);
        if (end >= n_pts || end < start) return false;
        std::vector<ContourPt> c;
        c.reserve(end - start + 1u);
        for (size_t i = start; i <= end; ++i) {
            c.push_back({static_cast<float>(xs[i]), static_cast<float>(ys[i]), (flags[i] & 0x01u) != 0u});
        }
        if (c.size() >= 2u) {
            out.push_back(std::move(c));
        }
        start = end + 1u;
    }
    return true;
}

bool TtfFont::extract_glyph_contours(uint16_t gid,
                                     std::vector<std::vector<ContourPt>>& out,
                                     int depth) const {
    if (depth > 8 || gid >= num_glyphs_) return false;
    uint32_t s0 = 0u, s1 = 0u;
    if (loc_format_ == 0) {
        s0 = static_cast<uint32_t>(rd_u16_be(data_.data() + loca_off_ + static_cast<size_t>(gid) * 2u)) * 2u;
        s1 = static_cast<uint32_t>(rd_u16_be(data_.data() + loca_off_ + static_cast<size_t>(gid + 1u) * 2u)) * 2u;
    } else {
        s0 = rd_u32_be(data_.data() + loca_off_ + static_cast<size_t>(gid) * 4u);
        s1 = rd_u32_be(data_.data() + loca_off_ + static_cast<size_t>(gid + 1u) * 4u);
    }
    if (s1 <= s0) return true;
    const size_t g_start = static_cast<size_t>(glyf_off_) + static_cast<size_t>(s0);
    const size_t g_end = static_cast<size_t>(glyf_off_) + static_cast<size_t>(s1);
    if (g_end > data_.size() || g_end - g_start < 10u) return false;

    const uint8_t* gb = data_.data() + g_start;
    const size_t gl = g_end - g_start;
    const int16_t nc = rd_i16_be(gb);
    if (nc >= 0) {
        return extract_simple_glyph(gid, out);
    }

    // Compound glyph: recursively transform component contours
    size_t pos = 10u;
    while (pos + 4u <= gl) {
        const uint16_t fl = rd_u16_be(gb + pos);
        const uint16_t cgid = rd_u16_be(gb + pos + 2u);
        pos += 4u;

        int32_t a1 = 0, a2 = 0;
        if ((fl & 0x0001u) != 0u) { // ARG_1_AND_2_ARE_WORDS
            if (pos + 4u > gl) return false;
            a1 = static_cast<int32_t>(rd_i16_be(gb + pos));
            a2 = static_cast<int32_t>(rd_i16_be(gb + pos + 2u));
            pos += 4u;
        } else {
            if (pos + 2u > gl) return false;
            a1 = static_cast<int32_t>(static_cast<int8_t>(gb[pos]));
            a2 = static_cast<int32_t>(static_cast<int8_t>(gb[pos + 1u]));
            pos += 2u;
        }

        float m00 = 1.0f, m01 = 0.0f, m10 = 0.0f, m11 = 1.0f;
        if ((fl & 0x0008u) != 0u) { // WE_HAVE_A_SCALE
            if (pos + 2u > gl) return false;
            const float sc = static_cast<float>(rd_i16_be(gb + pos)) / 16384.0f;
            m00 = sc;
            m11 = sc;
            pos += 2u;
        } else if ((fl & 0x0040u) != 0u) { // WE_HAVE_AN_X_AND_Y_SCALE
            if (pos + 4u > gl) return false;
            m00 = static_cast<float>(rd_i16_be(gb + pos)) / 16384.0f;
            m11 = static_cast<float>(rd_i16_be(gb + pos + 2u)) / 16384.0f;
            pos += 4u;
        } else if ((fl & 0x0080u) != 0u) { // WE_HAVE_A_TWO_BY_TWO
            if (pos + 8u > gl) return false;
            m00 = static_cast<float>(rd_i16_be(gb + pos)) / 16384.0f;
            m10 = static_cast<float>(rd_i16_be(gb + pos + 2u)) / 16384.0f;
            m01 = static_cast<float>(rd_i16_be(gb + pos + 4u)) / 16384.0f;
            m11 = static_cast<float>(rd_i16_be(gb + pos + 6u)) / 16384.0f;
            pos += 8u;
        }

        const float dx = ((fl & 0x0002u) != 0u) ? static_cast<float>(a1) : 0.0f;
        const float dy = ((fl & 0x0002u) != 0u) ? static_cast<float>(a2) : 0.0f;

        std::vector<std::vector<ContourPt>> sub;
        if (extract_glyph_contours(cgid, sub, depth + 1)) {
            for (auto& c : sub) {
                for (auto& pt : c) {
                    const float nx = m00 * pt.x + m01 * pt.y + dx;
                    const float ny = m10 * pt.x + m11 * pt.y + dy;
                    pt.x = nx;
                    pt.y = ny;
                }
                out.push_back(std::move(c));
            }
        }
        if ((fl & 0x0020u) == 0u) break; // MORE_COMPONENTS
    }
    return true;
}

bool TtfFont::rasterize_glyph(uint32_t codepoint, float pixel_height, GlyphBitmap& out) const {
    out = GlyphBitmap{};
    if (!loaded_ || pixel_height <= 1.0f) return false;
    out.advance = glyph_advance(codepoint, pixel_height);
    if (codepoint == 0x20u || codepoint == 0x3000u) {
        return true;
    }

    const uint16_t gid = lookup_glyph(codepoint);
    std::vector<std::vector<ContourPt>> contours;
    if (!extract_glyph_contours(gid, contours, 0) || contours.empty()) {
        return gid != 0u;
    }

    const float scale = pixel_height / static_cast<float>(upem_);
    std::vector<Edge> edges;
    edges.reserve(contours.size() * 8u);

    float min_fx = 1e30f, min_fy = 1e30f, max_fx = -1e30f, max_fy = -1e30f;
    std::vector<ContourPt> pts;
    for (const auto& c : contours) {
        const size_t n = c.size();
        if (n < 2u) continue;
        pts.clear();
        pts.reserve(n * 2u);
        for (size_t i = 0u; i < n; ++i) {
            const ContourPt& p0 = c[i];
            const ContourPt& p1 = c[(i + 1u) % n];
            pts.push_back(p0);
            if (!p0.on_curve && !p1.on_curve) {
                pts.push_back({0.5f * (p0.x + p1.x), 0.5f * (p0.y + p1.y), true});
            }
        }
        size_t first_on = pts.size();
        for (size_t i = 0u; i < pts.size(); ++i) {
            if (pts[i].on_curve) {
                first_on = i;
                break;
            }
        }
        if (first_on == pts.size()) continue;

        const size_t m = pts.size();
        float p0x = pts[first_on].x * scale;
        float p0y = -pts[first_on].y * scale; // Y-up TrueType -> Y-down bitmap
        auto touch_bb = [&](float x, float y) noexcept {
            if (x < min_fx) min_fx = x;
            if (x > max_fx) max_fx = x;
            if (y < min_fy) min_fy = y;
            if (y > max_fy) max_fy = y;
        };
        touch_bb(p0x, p0y);

        size_t i = 0u;
        while (i < m) {
            const ContourPt& nxt = pts[(first_on + i + 1u) % m];
            if (nxt.on_curve) {
                const float p2x = nxt.x * scale;
                const float p2y = -nxt.y * scale;
                touch_bb(p2x, p2y);
                if (std::fabs(p2y - p0y) > 1e-6f) {
                    edges.push_back({p0x, p0y, p2x, p2y});
                }
                p0x = p2x;
                p0y = p2y;
                ++i;
            } else {
                const ContourPt& end = pts[(first_on + i + 2u) % m];
                const float p1x = nxt.x * scale;
                const float p1y = -nxt.y * scale;
                const float p2x = end.x * scale;
                const float p2y = -end.y * scale;
                touch_bb(p1x, p1y);
                touch_bb(p2x, p2y);
                const float chord = std::hypot(p1x - p0x, p1y - p0y) + std::hypot(p2x - p1x, p2y - p1y);
                const int steps = std::clamp(static_cast<int>(std::ceil(chord * 0.65f)), 2, 16);
                float px = p0x, py = p0y;
                for (int s = 1; s <= steps; ++s) {
                    const float t = static_cast<float>(s) / static_cast<float>(steps);
                    const float it = 1.0f - t;
                    const float qx = it * it * p0x + 2.0f * it * t * p1x + t * t * p2x;
                    const float qy = it * it * p0y + 2.0f * it * t * p1y + t * t * p2y;
                    if (std::fabs(qy - py) > 1e-6f) {
                        edges.push_back({px, py, qx, qy});
                    }
                    px = qx;
                    py = qy;
                }
                p0x = p2x;
                p0y = p2y;
                i += 2u;
            }
        }
    }

    if (edges.empty() || max_fx <= min_fx || max_fy <= min_fy) {
        return true;
    }

    const int ix0 = static_cast<int>(std::floor(min_fx)) - 1;
    const int iy0 = static_cast<int>(std::floor(min_fy)) - 1;
    const int ix1 = static_cast<int>(std::ceil(max_fx)) + 1;
    const int iy1 = static_cast<int>(std::ceil(max_fy)) + 1;
    const int bw = std::clamp(ix1 - ix0, 1, 256);
    const int bh = std::clamp(iy1 - iy0, 1, 256);

    out.w = bw;
    out.h = bh;
    out.bearing_x = ix0;
    out.bearing_y = -iy0; // positive above baseline
    out.alpha.assign(static_cast<size_t>(bw) * static_cast<size_t>(bh), 0u);

    constexpr int kSubY = 4;
    constexpr float kSubW = 1.0f / static_cast<float>(kSubY);
    struct Cross {
        float x;
        int dir;
    };
    std::vector<Cross> crossings;
    crossings.reserve(32u);
    std::vector<float> row_cov(static_cast<size_t>(bw), 0.0f);

    for (int py = 0; py < bh; ++py) {
        std::fill(row_cov.begin(), row_cov.end(), 0.0f);
        for (int sy = 0; sy < kSubY; ++sy) {
            const float ys = static_cast<float>(iy0 + py) + (static_cast<float>(sy) + 0.5f) * kSubW;
            crossings.clear();
            for (const Edge& e : edges) {
                if ((e.y0 <= ys && ys < e.y1) || (e.y1 <= ys && ys < e.y0)) {
                    const float t = (ys - e.y0) / (e.y1 - e.y0);
                    crossings.push_back({e.x0 + t * (e.x1 - e.x0), (e.y1 > e.y0) ? 1 : -1});
                }
            }
            if (crossings.empty()) continue;
            std::sort(crossings.begin(), crossings.end(), [](const Cross& a, const Cross& b) {
                return a.x < b.x;
            });
            int wind = 0;
            size_t idx = 0u;
            const size_t ncx = crossings.size();
            for (int px = 0; px < bw; ++px) {
                const float x_samp = static_cast<float>(ix0 + px) + 0.5f;
                while (idx < ncx && crossings[idx].x <= x_samp) {
                    wind += crossings[idx].dir;
                    ++idx;
                }
                if (wind != 0) {
                    row_cov[static_cast<size_t>(px)] += kSubW;
                }
            }
        }
        uint8_t* dst_row = out.alpha.data() + static_cast<size_t>(py) * static_cast<size_t>(bw);
        for (int px = 0; px < bw; ++px) {
            const float c = std::clamp(row_cov[static_cast<size_t>(px)], 0.0f, 1.0f);
            dst_row[px] = static_cast<uint8_t>(std::lround(c * 255.0f));
        }
    }
    return true;
}

float TtfFont::measure_text_width(std::string_view utf8, float pixel_height) const noexcept {
    float w = 0.0f;
    size_t pos = 0u;
    while (pos < utf8.size()) {
        const uint32_t cp = decode_utf8(utf8, pos);
        if (cp == '\n') break;
        w += glyph_advance(cp, pixel_height);
    }
    return w;
}

std::string TtfFont::truncate_utf8_width(std::string_view utf8, float pixel_height, float max_px) const {
    if (measure_text_width(utf8, pixel_height) <= max_px) {
        return std::string(utf8);
    }
    const float ell_w = measure_text_width("...", pixel_height);
    const float budget = std::max(0.0f, max_px - ell_w);
    float acc = 0.0f;
    size_t pos = 0u;
    size_t keep_end = 0u;
    while (pos < utf8.size()) {
        const size_t prev = pos;
        const uint32_t cp = decode_utf8(utf8, pos);
        const float adv = glyph_advance(cp, pixel_height);
        if (acc + adv > budget) {
            keep_end = prev;
            break;
        }
        acc += adv;
        keep_end = pos;
    }
    std::string out(utf8.substr(0u, keep_end));
    out += "...";
    return out;
}

void TtfFont::blit_text_rgba(const TtfBlitTarget& target,
                             std::string_view utf8,
                             const TtfBlitStyle& style) const {
    if (target.width <= 0 || target.height <= 0 || !loaded_ || utf8.empty()) return;
    const size_t needed = static_cast<size_t>(target.width) * static_cast<size_t>(target.height) * 4u;
    if (target.rgba.size() < needed) return;
    uint8_t* const rgba = target.rgba.data();
    const int buf_w = target.width;
    const int buf_h = target.height;
    float pen_x = style.x;
    const float a_scale = static_cast<float>(style.a) / 255.0f;
    GlyphBitmap bmp;
    size_t pos = 0u;
    while (pos < utf8.size()) {
        const uint32_t cp = decode_utf8(utf8, pos);
        if (rasterize_glyph(cp, style.pixel_height, bmp) && bmp.w > 0 && bmp.h > 0) {
            const int dst_x0 = static_cast<int>(std::lround(pen_x)) + bmp.bearing_x;
            const int dst_y0 = static_cast<int>(std::lround(style.baseline_y)) - bmp.bearing_y;
            for (int sy = 0; sy < bmp.h; ++sy) {
                const int dy = dst_y0 + sy;
                if (dy < 0 || dy >= buf_h) continue;
                for (int sx = 0; sx < bmp.w; ++sx) {
                    const int dx = dst_x0 + sx;
                    if (dx < 0 || dx >= buf_w) continue;
                    const uint8_t av = bmp.alpha[static_cast<size_t>(sy) * static_cast<size_t>(bmp.w) + static_cast<size_t>(sx)];
                    if (av == 0u) continue;
                    const float sa = (static_cast<float>(av) / 255.0f) * a_scale;
                    const float ia = 1.0f - sa;
                    uint8_t* p = rgba + (static_cast<size_t>(dy) * static_cast<size_t>(buf_w) + static_cast<size_t>(dx)) * 4u;
                    p[0] = static_cast<uint8_t>(std::clamp(static_cast<float>(p[0]) * ia + static_cast<float>(style.r) * sa, 0.0f, 255.0f));
                    p[1] = static_cast<uint8_t>(std::clamp(static_cast<float>(p[1]) * ia + static_cast<float>(style.g) * sa, 0.0f, 255.0f));
                    p[2] = static_cast<uint8_t>(std::clamp(static_cast<float>(p[2]) * ia + static_cast<float>(style.b) * sa, 0.0f, 255.0f));
                    p[3] = static_cast<uint8_t>(std::clamp(static_cast<float>(p[3]) * ia + 255.0f * sa, 0.0f, 255.0f));
                }
            }
        }
        pen_x += bmp.advance;
    }
}

} // namespace rt
