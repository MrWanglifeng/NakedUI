#include "nfont/position.h"

#include "face_data.h"
#include "gpos_data.h"

#include <mutex>
#include <shared_mutex>

namespace nfont {

namespace {

// GPOS 懒解析（双检 + 独占锁，顺序与 face.cpp 的 ensureGpos 一致）
void ensureGpos(const detail::FaceData& d) {
    if (d.gposTried.load(std::memory_order_acquire)) return;
    std::unique_lock<std::shared_mutex> lk(d.mu);
    if (d.gposTried.load(std::memory_order_acquire)) return;
    const_cast<detail::FaceData&>(d).parseGpos();
}

} // namespace

bool position(const Face& face, const std::vector<ShapedGlyph>& glyphs, const PositionOptions& opt,
              std::vector<PositionedGlyph>& out, std::string* detail) {
    out.clear();
    const detail::FaceData* dp = detail::faceDataOf(face);
    if (dp == nullptr || !face.valid()) {
        if (detail) *detail = "字体不可用";
        return false;
    }
    const detail::FaceData& d = *dp;

    out.resize(glyphs.size());
    for (size_t i = 0; i < glyphs.size(); ++i) {
        out[i].gid = glyphs[i].gid;
        out[i].cluster = glyphs[i].cluster;
        out[i].advance = int32_t(face.advanceWidth(glyphs[i].gid));
    }

    ensureGpos(d);
    std::shared_lock<std::shared_mutex> lk(d.mu);
    const detail::GposData& gpos = d.gpos;
    if (!gpos.loaded) {
        // 没有 GPOS：退回纯推进量排布，不算错
        int32_t pen = 0;
        for (auto& g : out) {
            g.x = pen;
            pen += g.advance;
        }
        if (detail) *detail = gpos.note;
        return true;
    }

    // 1) 字距：影响左字的推进量
    if (opt.kerning) {
        for (size_t i = 0; i + 1 < out.size(); ++i) {
            const int k = detail::gposKerning(gpos, out[i].gid, out[i + 1].gid);
            out[i].advance += k;
        }
    }

    // 2) 连笔：把左手字的 exit 锚点接到右手字的 entry 锚点，推进量直接取锚点差
    if (opt.cursive) {
        for (size_t i = 0; i + 1 < out.size(); ++i) {
            int32_t dx = 0;
            if (detail::gposCursive(gpos, out[i].gid, out[i + 1].gid, dx)) out[i].advance = dx;
        }
    }

    // 3) 累加原点
    int32_t pen = 0;
    for (auto& g : out) {
        g.x = pen;
        pen += g.advance;
    }

    // 4) 附标：贴到前一个基字上（前一格也是符号时走 mkmk 的第二层）
    if (opt.marks) {
        for (size_t i = 0; i < out.size(); ++i) {
            if (!detail::gposIsMark(gpos, out[i].gid)) continue;
            bool placed = false;
            int32_t dx = 0;
            int32_t dy = 0;
            if (i > 0 && detail::gposIsMark(gpos, out[i - 1].gid) &&
                detail::gposMarkAttach(gpos, out[i].gid, out[i - 1].gid, true, dx, dy)) {
                out[i].x = out[i - 1].x + dx;
                out[i].y = out[i - 1].y + dy;
                placed = true;
            }
            if (!placed) {
                // 往前找最近的基字（跳过连续符号）
                size_t j = i;
                while (j > 0) {
                    --j;
                    if (!detail::gposIsMark(gpos, out[j].gid)) break;
                }
                if (j < i && !detail::gposIsMark(gpos, out[j].gid) &&
                    detail::gposMarkAttach(gpos, out[i].gid, out[j].gid, false, dx, dy)) {
                    out[i].x = out[j].x + dx;
                    out[i].y = out[j].y + dy;
                    placed = true;
                }
            }
            if (placed) out[i].advance = 0;  // 附标不占格
        }
    }

    if (detail) *detail = gpos.note;
    return true;
}

} // namespace nfont