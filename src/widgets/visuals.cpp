// NakedUI - 样式函数实现
//
// 这些函数原本是各自控件的 paint 体，逐行搬过来只做了一件事：
// 把「读实例」换成「读参数」。视觉输出必须与迁移前逐像素一致，
// gallery 的截图对比就是验收标准。
//
// 自定义入口的调用顺序（三层，由内到外）：
//   1. shape  —— 接管底板（背景 + 边框 + 焦点环）。设了它，内置底板整段跳过
//   2. 内容   —— 文字 / 图标，永远由库里画（这样换形状不会丢掉文字排布）
//   3. decor  —— 最后追加一次，画阴影、角标、发光、进度条

#include "nakedui/core/visual.h"

#include "nakedui/core/color_util.h"
#include "nakedui/graphics/icon.h"

#include <algorithm>
#include <cmath>

namespace nui {

namespace {
// 一条 1px 描边的内收矩形（避免描边被自身右/下边界裁掉半像素）
inline Rect insetForStroke(const Rect& r) {
    return Rect::fromLTRB(r.left(), r.top(), r.right() - 1, r.bottom() - 1);
}

inline void setFontOf(Canvas& c, const Theme& t, int pt, bool bold) {
    FontSpec f;
    f.family = t.fontFamily;
    f.pointSize = pt;
    f.bold = bold;
    c.setFont(f);
}
}  // namespace

void paintButtonVisual(Canvas& c, const Rect& r, const Theme& t, const ButtonStyle& s,
                       const VisualState& st, const std::string& text, int fontPtOverride) {
    ButtonContent content;
    content.text = text;
    paintButtonVisual(c, r, t, s, st, content, fontPtOverride);
}

void paintButtonVisual(Canvas& c, const Rect& r, const Theme& t, const ButtonStyle& s,
                       const VisualState& st, const ButtonContent& content, int fontPtOverride) {
    Color bg;
    Color fg;
    Color border = s.border;

    if (!st.enabled) {
        bg = t.surfaceAlt;
        fg = t.textDisabled;
        border = t.border;
    } else if (st.pressed) {
        // 按下要立刻见效：不再等 hover 系数爬满，也不要求鼠标"同时还在悬停里"
        // （触摸或程序驱动 pressed 时 hovered 常常是 false，旧条件会让按下毫无反馈）。
        bg = s.bgPressed;
        fg = s.fg;
        // border 是固定的暗色（比 bg 亮、比 bgPressed 暗）。底色一被提亮，
        // 这一圈边框就翻过来变成深色，四边各留一条细暗线，底边最显眼。
        // 按下态让边框向底色靠拢，保住"边框存在但不扎眼"。
        if (border.a > 0) border = mixColor(border, bg, 0.7f);
    } else {
        // hover 渐变：按系数做一次颜色混合，状态表本身不重算
        bg = st.hover01 > 0.001f ? mixColor(s.bg, s.bgHover, st.hover01) : s.bg;
        fg = s.fg;
    }

    const int radius = visualDp(c, s.radius);

    // ---- 1. 底板 ----
    if (s.shape) {
        s.shape.call(c, r, st);
    } else {
        if (st.enabled && s.hasBrush && s.brush.isGradient()) {
            c.fillRoundRect(r, radius, s.brush);
        } else if (bg.a > 0) {
            c.fillRoundRect(r, radius, bg);
        }
        if (border.a > 0 && s.borderWidth > 0) {
            c.strokeRoundRect(insetForStroke(r), radius, border, visualStroke(c, s.borderWidth));
        }
        if (st.focused && st.enabled) {
            c.strokeRoundRect(insetForStroke(r), radius, s.focusRing, visualStroke(c, t.focusRingWidth));
        }
    }

    // ---- 2. 内容 ----
    setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, s.bold);

    if (content.icon == IconId::None) {
        if (!content.text.empty()) c.drawText(r, content.text, fg, AlignHCenter | AlignVCenter);
    } else {
        const int iconPx = visualDp(c, content.iconPx);
        const int gapPx = content.text.empty() ? 0 : visualDp(c, content.gap);
        const Size ts = content.text.empty() ? Size(0, 0) : c.measureText(content.text);
        const int totalW = iconPx + gapPx + ts.w;

        int x = r.x + (r.w - totalW) / 2;
        if (content.alignFlags & AlignHCenter) {
            x = r.x + (r.w - totalW) / 2;
        } else if (content.alignFlags & AlignLeft) {
            x = r.x + visualDp(c, s.padX);
        } else if (content.alignFlags & AlignRight) {
            x = r.right() - visualDp(c, s.padX) - totalW;
        }

        const int iy = r.y + (r.h - iconPx) / 2;
        if (const PathRef g = iconGeometry(content.icon, iconPx, 0.f)) {
            c.fillPath(g, Point(x, iy), fg);
        }
        if (!content.text.empty()) {
            const int tx = x + iconPx + gapPx;
            const Rect tr(tx, r.y, r.right() - tx, r.h);
            if (tr.w > 0) c.drawText(tr, content.text, fg, AlignLeft | AlignVCenter);
        }
    }

    // ---- 3. 装饰 ----
    if (s.decor) s.decor.call(c, r, st);
}

void paintLabelVisual(Canvas& c, const Rect& r, const Theme& t, const LabelStyle& s,
                      const VisualState& st, const std::string& text, int alignFlags, bool wordWrap,
                      int fontPtOverride) {
    if (text.empty()) return;
    const Color color = st.enabled ? s.color : t.textDisabled;
    setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, s.bold);
    c.drawText(r, text, color, alignFlags | (wordWrap ? TextWordWrap : 0));
}

void paintSliderVisual(Canvas& c, const Rect& r, const Theme& t, const SliderStyle& s,
                       const VisualState& st, float value01, bool useAccent, const Color& accent) {
    (void)t;
    const Color fill = useAccent ? accent : s.filled;

    const int centerY = r.y + r.h / 2;
    const int trackHeight = std::max(2, visualDp(c, s.trackHeight));

    // 旋钮半径读 Style（v1.6 之前写死 8dp，与 SliderStyle::knobRadius=9 口径不一致，已修正）
    const int kr = visualDp(c, s.knobRadius);
    const int pad = kr + visualDp(c, 2);
    const int trackLeft = r.x + pad;
    const int trackWidth = std::max(1, r.w - pad * 2);
    const Rect track(trackLeft, centerY - trackHeight / 2, trackWidth, trackHeight);
    const int radius = trackHeight / 2;

    c.fillRoundRect(track, radius, s.track);

    const float t01 = std::clamp(value01, 0.f, 1.f);
    const int knobX = trackLeft + static_cast<int>(std::lround(t01 * trackWidth));
    const int fillWidth = knobX - track.left();
    if (fillWidth > 0) {
        c.fillRoundRect(Rect(track.left(), track.top(), fillWidth, trackHeight), radius,
                        st.enabled ? fill : s.disabled);
    }

    const Rect knob(knobX - kr, centerY - kr, kr * 2, kr * 2);
    c.fillEllipse(knob, st.enabled ? s.knob : s.disabled);

    // 内圈着色，形成「白点 + 强调环」的观感
    const int ir = std::max(1, kr - visualDp(c, s.knobInset));
    const Rect inner(knobX - ir, centerY - ir, ir * 2, ir * 2);
    c.fillEllipse(inner, st.enabled ? fill : s.track);

    if (st.focused) {
        const int rr = kr + visualDp(c, 2);
        c.strokeEllipse(Rect(knobX - rr, centerY - rr, rr * 2, rr * 2), s.focusRing, visualStroke(c, s.ringWidth));
    }

    if (s.decor) s.decor.call(c, r, st);
}

void paintComboVisual(Canvas& c, const Rect& r, const Theme& t, const ComboStyle& s,
                      const VisualState& st, const std::string& text, bool hasValue, bool open,
                      int fontPtOverride) {
    const int radius = visualDp(c, s.radius);

    Color bg = st.hover01 > 0.001f ? mixColor(s.bg, s.bgHover, st.hover01) : s.bg;
    Color border = s.border;
    if (open || st.focused) border = s.borderFocus;
    if (!st.enabled) {
        bg = t.surfaceAlt;
        border = t.border;
    }

    if (s.shape) {
        s.shape.call(c, r, st);
    } else {
        if (bg.a > 0) c.fillRoundRect(r, radius, bg);
        if (border.a > 0) {
            c.strokeRoundRect(insetForStroke(r), radius, border, visualStroke(c, s.borderWidth));
        }
        if (st.focused && st.enabled) {
            c.strokeRoundRect(insetForStroke(r), radius, s.focusRing, visualStroke(c, t.focusRingWidth));
        }
    }

    setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);

    const Color fg = !st.enabled ? s.textDisabled : (hasValue ? s.text : s.placeholder);
    if (!text.empty()) {
        const Rect tr(r.x + visualDp(c, s.padX), r.y, r.w - visualDp(c, s.padX * 2 + s.arrowArea), r.h);
        c.drawText(tr, text, fg, AlignLeft | AlignVCenter);
    }

    // 右侧箭头：打开状态换成向上，给出「再点一下会收起」的反馈
    const int glyphPx = visualDp(c, 11);
    const PathRef g = iconGeometry(open ? IconId::ChevronUp : IconId::ChevronDown, glyphPx, 2.f);
    if (g) {
        const int gx = r.right() - visualDp(c, s.arrowArea / 2) - glyphPx / 2 - visualDp(c, 2);
        const int gy = r.y + (r.h - glyphPx) / 2;
        c.fillPath(g, Point(gx, gy), st.enabled ? s.arrow : s.textDisabled);
    }

    if (s.decor) s.decor.call(c, r, st);
}

void paintPanelVisual(Canvas& c, const Rect& r, const Theme& t, const PanelStyle& s,
                      const VisualState& st) {
    (void)t;
    if (s.shape) {
        s.shape.call(c, r, st);
        return;
    }
    const int radius = visualDp(c, s.radius);
    if (s.bg.a > 0) c.fillRoundRect(r, radius, s.bg);
    if (s.border.a > 0 && s.borderWidth > 0) {
        c.strokeRoundRect(insetForStroke(r), radius, s.border, visualStroke(c, s.borderWidth));
    }
}

void paintGroupBoxVisual(Canvas& c, const Rect& r, const Theme& t, const GroupBoxStyle& s,
                         const VisualState& st, const std::string& title, GroupBoxLook look,
                         int bandHeight, const Rect& titleRect, bool accentVisible,
                         int highlightHeight, float highlight01, int highlightRadius) {
    if (r.isEmpty()) return;
    const int radius = visualDp(c, s.radius);
    const bool card = (look == GroupBoxLook::Card);

    Color bg = s.background;
    Color border = s.border;
    Color titleColor = s.title;
    Color accent = s.accent;
    if (!st.enabled) {
        // 禁用态不另造一套色：文字降到 textDisabled，强调条褪到和底板同调。
        titleColor = t.textDisabled;
        border = t.border;
        accent = mixColor(t.accent, t.surface, 0.65f);
    }

    // ---- 1. 底板 ----
    if (s.shape) {
        s.shape.call(c, r, st);
    } else {
        if (bg.a > 0) c.fillRoundRect(r, radius, bg);
        // 标题带只在 Card 有；圆角处必须跟卡片轮廓裁，否则带子会从圆角探出两个直角。
        if (card && bandHeight > 0 && s.bandBackground.a > 0) {
            c.save();
            c.clipRoundRect(r, radius);
            c.fillRect(Rect(r.x, r.y, r.w, bandHeight),
                       st.enabled ? s.bandBackground : t.surfaceAlt);
            c.restore();
        }
        // 行反馈：hover / 按下时把标题带（或收起态整张卡）提亮一档，同样跟着轮廓裁。
        if (card && highlightHeight > 0 && highlight01 > 0.001f) {
            const Color tint = mixColor(st.enabled ? s.bandBackground : t.surfaceAlt,
                                        t.controlHover, std::min(1.f, highlight01));
            const int h = std::min(highlightHeight, r.h);
            c.save();
            c.clipRoundRect(r, radius);
            if (highlightRadius >= 0) {
                // 行底色圆角比卡片小（手风琴的 itemCornerRadius）：卡片照旧裁外轮廓，
                // 淡底自己再裁一层并往里让开，看起来才是"带内一格底"，而不是"整张卡变色"。
                const int hr = std::max(0, visualDp(c, highlightRadius));
                const int inset = std::max(0, radius - hr);
                const Rect row(r.x + inset, r.y + inset, std::max(0, r.w - inset * 2),
                               std::max(0, h - inset));
                if (!row.isEmpty()) c.fillRoundRect(row, hr, tint);
            } else {
                c.fillRect(Rect(r.x, r.y, r.w, h), tint);
            }
            c.restore();
        }
    }

    const int lineW = visualStroke(c, 1);

    if (card && bandHeight > 0) {
        // ---- 2. 标题带下沿分隔线 ----
        // 画在带内最后一像素上，和左右边框各让开一个线宽，避免拐角处叠成双层。
        const Rect sep(r.x + lineW, r.y + bandHeight - lineW, r.w - lineW * 2, lineW);
        if (!sep.isEmpty() && border.a > 0) c.fillRect(sep, border);

        // ---- 3. 左侧强调条 ----
        // 条子只在标题带范围内，且必须跟着卡片圆角裁：贴着左上圆角时，
        // 一个 2dp 圆角的小条会从卡片轮廓外面探出去两个直角。
        if (accentVisible && accent.a > 0) {
            const int aw = std::max(1, visualDp(c, s.accentWidth));
            const int inset = visualDp(c, 1);
            const Rect bar(r.x + inset, r.y + inset, aw, std::max(0, bandHeight - inset * 2));
            if (!bar.isEmpty()) {
                c.save();
                c.clipRoundRect(r, radius);
                c.fillRoundRect(bar, std::max(1, visualDp(c, 2)), accent);
                c.restore();
            }
        }
    }

    // ---- 4. 外框（压在标题带上，保证卡片四边是同一根线）----
    if (!s.shape && border.a > 0 && s.borderWidth > 0) {
        c.strokeRoundRect(insetForStroke(r), radius, border, visualStroke(c, s.borderWidth));
    }

    // ---- 5. 标题 ----
    if (!title.empty() && titleRect.w > 0 && titleRect.h > 0) {
        setFontOf(c, t, s.fontPt, s.titleBold);
        c.drawText(titleRect, title, titleColor, AlignLeft | AlignVCenter | TextEllipsis);
    }
}

void paintCheckVisual(Canvas& c, const Rect& box, const Theme& t, const CheckStyle& s,
                      const VisualState& st, float check01, bool indeterminate, CheckShape shape,
                      const std::string& label, const Rect& labelRect, int fontPtOverride) {
    const bool en = st.enabled;

    // 底色 / 边框：勾选后整块变成强调色，未勾选时 hover 提亮
    Color bg = st.hover01 > 0.001f ? mixColor(s.boxBg, s.boxBgHover, st.hover01) : s.boxBg;
    Color border = st.hover01 > 0.001f ? mixColor(s.boxBorder, s.boxBorderHover, st.hover01) : s.boxBorder;
    const float on = std::max(check01, indeterminate ? 1.f : 0.f);
    if (on > 0.f) {
        bg = mixColor(bg, s.boxBgChecked, on);
        border = mixColor(border, s.boxBorderChecked, on);
    }
    if (!en) {
        bg = t.surfaceAlt;
        border = t.border;
    }

    // ---- 盒子外壳 ----
    const int radius = visualDp(c, s.radius);
    const int stroke = visualStroke(c, s.borderWidth);
    if (shape == CheckShape::Circle) {
        // 单选的盒壳是正圆：box 本来就是正方形，内切椭圆即正圆。
        if (bg.a > 0) c.fillEllipse(box, bg);
        if (border.a > 0 && s.borderWidth > 0) c.strokeEllipse(box, border, stroke);
    } else {
        if (bg.a > 0) c.fillRoundRect(box, radius, bg);
        // 描边按矩形内缩 1px，避免被自身右/下边界裁掉半像素
        if (border.a > 0 && s.borderWidth > 0) {
            c.strokeRoundRect(Rect::fromLTRB(box.left(), box.top(), box.right() - 1, box.bottom() - 1), radius,
                              border, stroke);
        }
    }

    // ---- 盒子内部 ----
    if (on > 0.01f) {
        const Color markColor = en ? s.mark : s.markDisabled;
        if (indeterminate) {
            // 半选：实心方块。横杠容易被读成"减号/不可用"，方块才是"部分选中"的通用约定。
            // 尺寸取 50%：和勾选盒、圆点的留白比例对齐，三态之间不会"忽大忽小"。
            int sq = std::max(4, box.w * 50 / 100);
            sq &= ~1;
            c.fillRect(Rect(box.x + (box.w - sq) / 2, box.y + (box.h - sq) / 2, sq, sq),
                       markColor.withAlpha(static_cast<int>(235.f * on)));
        } else if (shape == CheckShape::Circle) {
            // 圆点直径取 56%，留出的环宽才够看清"选中但未满"的层次
            const int d = static_cast<int>(box.w * 0.56f * on + 0.5f);
            if (d > 0) c.fillEllipse(Rect(box.x + (box.w - d) / 2, box.y + (box.h - d) / 2, d, d), markColor);
        } else {
            // 对勾用内置图标几何：iconGeometry 已经把自己的几何在方框里居中，
            // 这里只需要"往里缩一圈再整块落位"——不能再自己补偏移。
            const int side = box.w;
            const int pad = std::max(2, side * 22 / 100);   // 占 56%：边框留白够，勾不会糊成一块白方块
            const int inner = std::max(1, side - pad * 2);
            if (const PathRef glyph = iconGeometry(IconId::Check, inner, std::max(1.8f, inner * 0.12f))) {
                c.fillPath(glyph, Point(box.x + pad, box.y + pad),
                           markColor.withAlpha(static_cast<int>(255.f * on + 0.5f)));
            }
        }
    }

    // 焦点环：勾选框/单选框不加（"被选中"本身就是强信号，再套一圈会让表单像满屏输入框）

    if (!label.empty() && !labelRect.isEmpty() && labelRect.w > 0) {
        setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);
        c.drawText(labelRect, label, en ? s.text : s.textDisabled, AlignLeft | AlignVCenter);
    }
}

void paintProgressVisual(Canvas& c, const Rect& trackRect, const Theme& t, const ProgressStyle& s,
                         const VisualState& st, float progress01, bool indeterminate, float phase01,
                         const std::string& label, const Rect& labelRect, int fontPtOverride) {
    const bool en = st.enabled;
    if (trackRect.isEmpty()) return;

    const int radius = visualDp(c, std::max(0, s.radius));
    const int rr = std::min(radius, std::min(trackRect.w, trackRect.h) / 2);

    // ---- 轨道 ----
    const Color trackColor = en ? s.track : t.surfaceAlt;
    if (trackColor.a > 0) {
        if (rr > 0) {
            c.fillRoundRect(trackRect, rr, trackColor);
        } else {
            c.fillRect(trackRect, trackColor);
        }
    }

    // ---- 已完成段 / 不确定态条纹 ----
    // 两段都用"先裁到轨道圆角里再铺矩形"：填充段很窄时不必自己算末端圆角，
    // 而条纹带本来就会伸出轨道两端，裁剪才是唯一的正确做法。
    const bool wantFill = indeterminate || progress01 > 0.0009f;
    if (wantFill) {
        c.save();
        if (rr > 0) {
            c.clipRoundRect(trackRect, rr);
        } else {
            c.clipRect(trackRect);
        }
        if (!indeterminate) {
            const float k = std::min(1.f, std::max(0.f, progress01));
            const int fw = static_cast<int>(trackRect.w * k + 0.5f);
            if (fw > 0) c.fillRect(Rect(trackRect.x, trackRect.y, fw, trackRect.h), en ? s.fill : t.textDisabled);
        } else {
            // 斜向条纹，45°：宽度取条高，视觉上不会因为高度变化而"变斜"
            const int sw = visualDp(c, std::max(1, s.stripeWidth));
            const int sg = visualDp(c, std::max(0, s.stripeGap));
            const int period = std::max(1, sw + sg);
            const int skew = trackRect.h;
            const int span = trackRect.w + period + skew * 2;
            const float ph = phase01 - std::floor(phase01);
            const int start = -period - skew + static_cast<int>(ph * period);
            const Color stripe = en ? s.stripe : t.textDisabled.withAlpha(90);
            for (int x = start; x < span; x += period) {
                PathData band;
                band.beginContour();
                band.addPoint(trackRect.x + x + skew, trackRect.y);
                band.addPoint(trackRect.x + x + skew + sw, trackRect.y);
                band.addPoint(trackRect.x + x + sw, trackRect.bottom());
                band.addPoint(trackRect.x + x, trackRect.bottom());
                band.computeBounds(1);
                c.fillPath(std::make_shared<PathData>(std::move(band)), Point(0, 0), stripe);
            }
        }
        c.restore();
    }

    // ---- 轨道描边（默认透明；要"空腔"观感的主题自己打开）----
    const int bw = visualStroke(c, s.borderWidth);
    if (s.borderWidth > 0 && s.border.a > 0 && bw > 0) {
        c.strokeRoundRect(insetForStroke(trackRect), rr, s.border, bw);
    }

    if (s.decor) s.decor.call(c, trackRect, st);

    if (!label.empty() && !labelRect.isEmpty() && labelRect.w > 0) {
        setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);
        c.drawText(labelRect, label, en ? s.text : s.textDisabled,
                   AlignLeft | AlignVCenter | TextEllipsis | TextClip);
    }
}

void paintSwitchVisual(Canvas& c, const Rect& trackRect, const Theme& t, const SwitchStyle& s,
                       const VisualState& st, float knob01, const std::string& label, const Rect& labelRect,
                       int fontPtOverride) {
    const bool en = st.enabled;
    if (trackRect.isEmpty()) return;

    const float on = std::min(1.f, std::max(0.f, knob01));
    const int rr = std::min(trackRect.w, trackRect.h) / 2;

    // 轨道色 = 关态 → 开态插值；hover 再往文字色提一点点（只是"能点"的暗示，不改状态语义）
    Color track = mixColor(s.trackOff, s.trackOn, on);
    if (!en) {
        track = s.trackDisabled;
    } else if (st.hover01 > 0.001f) {
        track = mixColor(track, t.textPrimary, 0.10f * st.hover01);
    }
    if (st.pressed) track = mixColor(track, t.textPrimary, 0.06f);
    c.fillRoundRect(trackRect, rr, track);

    // 滑块：正方形内切圆，直径 = 高度 - 2×留白；x 在"关位 ↔ 开位"之间插值
    const int inset = visualDp(c, std::max(0, s.knobInset));
    const int d = std::max(2, trackRect.h - inset * 2);
    const int xOff = static_cast<int>((trackRect.w - inset * 2 - d) * on + 0.5f);
    const Rect knob(trackRect.x + inset + xOff, trackRect.y + inset, d, d);
    c.fillEllipse(knob, en ? s.knob : s.knobDisabled);

    // 焦点环只框轨道（连同它的圆角外扩 2dp），不框文字——否则标签一长，环就是一条横贯的框
    if (en && st.focused) {
        const int pad = visualDp(c, 2);
        c.strokeRoundRect(trackRect.adjusted(-pad, -pad, -pad, -pad), rr + pad, s.focusRing,
                          visualStroke(c, 1));
    }

    if (s.decor) s.decor.call(c, trackRect, st);

    if (!label.empty() && !labelRect.isEmpty() && labelRect.w > 0) {
        setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);
        c.drawText(labelRect, label, en ? s.text : s.textDisabled, AlignLeft | AlignVCenter);
    }
}

}  // namespace nui
