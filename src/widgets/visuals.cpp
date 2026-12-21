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
        // 按下反馈：从当前底色过渡到按下色（press01 默认 1 时为即时按下态）。
        const Color base = st.hover01 > 0.001f ? mixColor(s.bg, s.bgHover, st.hover01) : s.bg;
        const float pt = st.press01 < 0.f ? 0.f : (st.press01 > 1.f ? 1.f : st.press01);
        bg = mixColor(base, s.bgPressed, pt);
        fg = s.fg;
        // border 是固定的暗色（比 bg 亮、比 bgPressed 暗）。底色一被提亮，
        // 这一圈边框就翻过来变成深色，四边各留一条细暗线，底边最显眼。
        // 按下态让边框向底色靠拢，保住"边框存在但不扎眼"。
        if (border.a > 0) border = mixColor(border, mixColor(border, s.bgPressed, 0.7f), pt);
    } else {
        // hover 渐变：按系数做一次颜色混合，状态表本身不重算
        bg = st.hover01 > 0.001f ? mixColor(s.bg, s.bgHover, st.hover01) : s.bg;
        fg = s.fg;
    }

    // ---- 1. 底板（底色 / 边框 / 焦点环共用统一几何） ----
    if (s.shape) {
        s.shape.call(c, r, st);
    } else {
        const SurfaceGeometry g = makeSurfaceGeometry(
            r, s.radius, s.borderWidth, s.borderWidth > 0 && border.a > 0, c.scaleFactor());
        if (st.enabled && s.hasBrush && s.brush.isGradient()) {
            c.fillRoundRect(g.fill, g.fillRadius, s.brush);
        } else if (bg.a > 0) {
            // 只有按钮底板表面填充参与派生透明度；边框、文字、图标保持原样。
            c.fillRoundRect(g.fill, g.fillRadius, c.deriveSurfaceFill(bg));
        }
        // 顶边受光边已按用户反馈撤掉（观感不好）：底板之上直接画边框。
        // 边框恢复绘制：外沿就是 outer（与光晕同矩形/同圆角），底色四边各收 1px，
        // 因此边框始终比 hover 底色每边大 1px，不再出现"边框比底色小一圈"。
        paintSurfaceBorder(c, g, border);
        if (st.focused && st.enabled) {
            c.strokeRoundRect(g.outer, g.radius, s.focusRing, visualStroke(c, t.focusRingWidth));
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
    // 滑块是交互反馈极强的指示控件：轨道、已填段、旋钮都不参与派生透明度，保持全不透明。
    const Color fill = useAccent ? accent : s.filled;

    const int centerY = r.y + r.h / 2;
    const int trackHeight = std::max(2, visualDp(c, s.trackHeight));

    // 旋钮半径读 Style（v1.6 之前写死 8dp，与 SliderStyle::knobRadius=9 口径不一致，已修正）
    const int kr = visualDp(c, s.knobRadius);
    const int pad = kr + visualDp(c, 2);
    const int trackLeft = r.x + pad;
    const int trackWidth = std::max(1, r.w - pad * 2);
    const Rect track(trackLeft, centerY - trackHeight / 2, trackWidth, trackHeight);
    // 轨道是细长胶囊：圆角取高度的逻辑一半（Canvas 会统一换算一次 DPI）。
    const int radius = std::max(1, s.trackHeight / 2);
    c.fillRoundRect(track, radius, s.track);

    const float t01 = std::clamp(value01, 0.f, 1.f);
    const int knobX = trackLeft + static_cast<int>(std::lround(t01 * trackWidth));
    const int fillWidth = knobX - track.left();
    if (fillWidth > 0) {
        c.fillRoundRect(Rect(track.left(), track.top(), fillWidth, trackHeight), radius,
                        st.enabled ? fill : s.disabled);
    }

    const int krDraw = (st.pressed && st.press01 > 0.f && st.press01 < 1.f)
                           ? kr + static_cast<int>(std::lround(static_cast<float>(kr) * 0.10f * st.press01))
                           : (st.pressed && st.press01 >= 1.f ? kr + static_cast<int>(std::lround(static_cast<float>(kr) * 0.10f)) : kr);
    const Rect knob(knobX - krDraw, centerY - krDraw, krDraw * 2, krDraw * 2);
    const Color knobCol = !st.enabled ? s.disabled
                                      : (st.hover01 > 0.f && s.knobHover.a > 0
                                             ? Color::lerp(s.knob, s.knobHover, st.hover01)
                                             : s.knob);
    c.fillEllipse(knob, knobCol);

    // 内圈着色，形成「白点 + 强调环」的观感
    const int ir = std::max(1, krDraw - visualDp(c, s.knobInset));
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
                      int fontPtOverride, float arrowFlip) {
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
        const SurfaceGeometry g =
            makeSurfaceGeometry(r, s.radius, s.borderWidth, s.borderWidth > 0 && border.a > 0, c.scaleFactor());
        // 只有输入框底板表面填充参与派生透明度；边框、文字、箭头保持原样。
        if (bg.a > 0) c.fillRoundRect(g.fill, g.fillRadius, c.deriveSurfaceFill(bg));
        paintSurfaceBorder(c, g, border);
        if (st.focused && st.enabled) {
            c.strokeRoundRect(g.outer, g.radius, s.focusRing, visualStroke(c, t.focusRingWidth));
        }
    }

    setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);

    const Color fg = !st.enabled ? s.textDisabled : (hasValue ? s.text : s.placeholder);
    if (!text.empty()) {
        const Rect tr(r.x + visualDp(c, s.padX), r.y, r.w - visualDp(c, s.padX * 2 + s.arrowArea), r.h);
        c.drawText(tr, text, fg, AlignLeft | AlignVCenter);
    }

    // 右侧箭头：同一枚向下 Chevron 绕自身中心旋转 180° 变成向上（对齐 PipeUI 的
    // drawChevronRotated），展开/收起时用进度插值旋转，而不是在上下两个字形之间硬切。
    const int glyphPx = visualDp(c, 11);
    const PathRef g = iconGeometry(IconId::ChevronDown, glyphPx, 2.f);
    if (g) {
        const int gx = r.right() - visualDp(c, s.arrowArea / 2) - glyphPx / 2 - visualDp(c, 2);
        const int gy = r.y + (r.h - glyphPx) / 2;
        const float flip = std::clamp(arrowFlip >= 0.f ? arrowFlip : (open ? 1.f : 0.f), 0.f, 1.f);
        const Color fg = st.enabled ? s.arrow : s.textDisabled;
        if (flip <= 0.001f) {
            c.fillPath(g, Point(gx, gy), fg);
        } else if (flip >= 0.999f) {
            // 纯 180° 时直接用 ChevronUp，避免整像素平移中心带来的亚像素偏移
            if (const PathRef up = iconGeometry(IconId::ChevronUp, glyphPx, 2.f)) c.fillPath(up, Point(gx, gy), fg);
            else c.fillPath(g, Point(gx, gy), fg);
        } else {
            const int cx = gx + glyphPx / 2;
            const int cy = gy + glyphPx / 2;
            c.save();
            c.translate(cx, cy);
            c.rotate(180.f * flip);
            c.translate(-cx, -cy);
            c.fillPath(g, Point(gx, gy), fg);
            c.restore();
        }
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
    const int radius = std::max(0, s.radius);
    // 面板底板表面填充参与派生透明度；边框保持原样。
    if (s.bg.a > 0) c.fillRoundRect(r, radius, c.deriveSurfaceFill(s.bg));
    if (s.border.a > 0 && s.borderWidth > 0) {
        const SurfaceGeometry g = makeSurfaceGeometry(r, radius, s.borderWidth, true, c.scaleFactor());
        paintSurfaceBorder(c, g, s.border);
    }
}

void paintGroupBoxVisual(Canvas& c, const Rect& r, const Theme& t, const GroupBoxStyle& s,
                         const VisualState& st, const std::string& title, GroupBoxLook look,
                         int bandHeight, const Rect& titleRect, bool accentVisible,
                         int highlightHeight, float highlight01, int highlightRadius,
                         int highlightInset, int highlightSpacingAfterDp) {
    if (r.isEmpty()) return;
    const int radius = std::max(0, s.radius);
    const bool card = (look == GroupBoxLook::Card);
    // Flat：一列段共用的"平铺行"——不铺底、不描边、不画强调条，只画行反馈和标题。
    const bool flat = (look == GroupBoxLook::Flat);

    Color bg = s.background;
    Color border = s.border;
    Color titleColor = s.title;
    Color accent = s.accent;
    if (!st.enabled) {
        // 禁用态不另造一套色：文字降到 textDisabled，强调条褪到和底板同调。
        titleColor = t.textDisabled;
        border = t.border;
        accent = mixColor(t.accent, t.surface, 0.65f);
    } else if (flat && s.titleHover.a > 0 && highlight01 > 0.001f) {
        // PipeUI MenuRow：hover 时行文字 / 图标朝 secondaryColorHovered 提亮 0.9 * hover。
        titleColor = mixColor(s.title, s.titleHover, std::min(1.f, 0.9f * highlight01));
    }

    // ---- 1. 底板 ----
    if (s.shape) {
        s.shape.call(c, r, st);
    } else {
        // 卡片底板与标题带属于表面填充，参与派生透明度；高亮反馈、强调条、分隔线、边框、标题保持原样。
        if (bg.a > 0) c.fillRoundRect(r, radius, c.deriveSurfaceFill(bg));
        // 标题带只在 Card 有；圆角处必须跟卡片轮廓裁，否则带子会从圆角探出两个直角。
        if (card && bandHeight > 0 && s.bandBackground.a > 0) {
            c.save();
            c.clipRoundRect(r, radius);
            c.fillRect(Rect(r.x, r.y, r.w, bandHeight),
                       c.deriveSurfaceFill(st.enabled ? s.bandBackground : t.surfaceAlt));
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
                const int hlR = highlightRadius >= 0 ? std::max(0, highlightRadius) : radius;
                const int outerPx = visualDp(c, radius);
                const int hrPx = visualDp(c, hlR);
                const int inset = std::max(0, outerPx - hrPx);
                const Rect row(r.x + inset, r.y + inset, std::max(0, r.w - inset * 2),
                               std::max(0, h - inset));
                if (!row.isEmpty()) c.fillRoundRect(row, hlR, tint);
            } else {
                c.fillRect(Rect(r.x, r.y, r.w, h), tint);
            }
            c.restore();
        }
        // Flat 的行反馈没有卡片轮廓可裁：按 itemCornerRadius 画一整行圆角底。
        // 对齐 PipeUI MenuRow：整行实色 hoverLayer（main3，按下换 main4）按 hover 进度淡入，
        // 不再和页面底混成半档灰；左右各内缩 fillHMargin（= pagePad），文字区不缩。分隔线仍通长。
        if (flat && highlightHeight > 0 && highlight01 > 0.001f) {
            const float t01 = std::min(1.f, highlight01);
            const int h = std::min(highlightHeight, r.h);
            const int hr = highlightRadius >= 0 ? std::max(0, highlightRadius) : radius;
            const int inset = std::max(0, highlightInset);
            // 段间分割线是 1dp、画在每段上沿；hover 底上下各让出与线的间距（上 = 线宽 + 间距，下 = 间距），
            // 保证它贴合线而不盖住线，且与上下两条线的视觉距离一致。
            const int lineW = visualStroke(c, 1);
            const int vGap = std::max(1, visualDp(c, 4));
            const int spacingPx = visualDp(c, highlightSpacingAfterDp);
            const int rowTop = r.y + lineW + vGap;
            const int rowBottom = r.y + h + spacingPx - vGap;
            const Rect row(r.x + inset, rowTop, std::max(0, r.w - inset * 2), std::max(0, rowBottom - rowTop));
            Color layer = s.headerHover.a > 0 ? s.headerHover : t.controlHover;
            if (st.pressed && s.headerPressed.a > 0) layer = s.headerPressed;
            if (!row.isEmpty()) c.fillRoundRect(row, hr, layer.withAlpha(static_cast<int>(t01 * 255.f + 0.5f)));
        }
    }

    const int lineW = visualStroke(c, 1);

    if (card && bandHeight > 0 && bandHeight < r.h) {
        // ---- 2. 标题带下沿分隔线 ----
        // 画在带内最后一像素上，和左右边框各让开一个线宽，避免拐角处叠成双层。
        const Rect sep(r.x + lineW, r.y + bandHeight - lineW, r.w - lineW * 2, lineW);
        if (!sep.isEmpty() && border.a > 0) c.fillRect(sep, border);

        // ---- 3. 左侧强调条 ----
        // 色条从左上圆角结束的位置开始画，避免顶在圆角弧线上被裁成月牙/尖角。
        if (accentVisible && accent.a > 0) {
            const int aw = std::max(1, visualDp(c, s.accentWidth));
            const int inset = visualDp(c, 1);
            const int top = r.y + radius;
            const int bottom = r.y + bandHeight - inset;
            const Rect bar(r.x + inset, top, aw, std::max(0, bottom - top));
            if (!bar.isEmpty()) {
                c.save();
                c.clipRoundRect(r, radius);
                c.fillRoundRect(bar, 2, accent);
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

    // 勾选框 / 单选框是强交互反馈控件：底色、边框、勾号、文字整体不参与派生透明度。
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

    // ---- 盒子外壳（与 focusGlow 同一套几何：边框外沿 = outer，底色内收 1px） ----
    const int radius = shape == CheckShape::Circle ? std::max(1, s.boxSize / 2) : std::max(0, s.radius);
    const SurfaceGeometry g =
        makeSurfaceGeometry(box, radius, s.borderWidth, s.borderWidth > 0 && border.a > 0, c.scaleFactor());
    if (shape == CheckShape::Circle) {
        if (bg.a > 0) c.fillEllipse(g.fill, bg);
        paintSurfaceBorderEllipse(c, g, border);
    } else {
        if (bg.a > 0) c.fillRoundRect(g.fill, g.fillRadius, bg);
        paintSurfaceBorder(c, g, border);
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
            // 圆点直径取 56%，留出的环宽才够看清"选中但未满"的层次。
            // 用浮点矩形 + 精确 0.5f 居中：整像素取整会在 box.w-d 为奇数时把圆点偏向
            // 左上 0.5px（高 DPI 或动画中间尺寸下很明显）。
            const float d = box.w * 0.56f * on;
            if (d > 0.01f) {
                const RectF dot(box.x + (box.w - d) * 0.5f, box.y + (box.h - d) * 0.5f, d, d);
                c.fillEllipse(dot, markColor);
            }
        } else {
            // 对勾用内置图标几何：iconGeometry 已经把自己的几何在方框里居中，
            // 这里只需要"往里缩一圈再整块落位"——不能再自己补偏移。
            const int side = box.w;
            const int pad = std::max(2, side * 22 / 100);   // 占 56%：边框留白够，勾不会糊成一块白方块
            const int inner = std::max(1, side - pad * 2);
            if (const PathRef glyph = iconGeometry(IconId::Check, inner, std::max(1.8f, inner * 0.12f))) {
                // 勾选动画：对勾随进度从中心略放大(0.55→1.0)并淡入，取消时反向缩回
                const float s = 0.55f + 0.45f * std::min(1.f, on);
                c.save();
                c.translate(box.x + box.w / 2, box.y + box.h / 2);
                c.scale(s, s);
                c.fillPath(glyph, Point(-inner / 2, -inner / 2),
                           markColor.withAlpha(static_cast<int>(255.f * std::min(1.f, on * 1.15f) + 0.5f)));
                c.restore();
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

    // 进度条是交互/状态反馈强烈的指示控件，轨道与进度段不参与派生透明度。
    // 进度条胶囊圆角同样传逻辑 dp，由 Canvas 统一换算一次 DPI。
    const int radius = std::max(0, s.radius);
    const int rr = radius;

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

    // 开关是强交互反馈控件：轨道、滑块、焦点环、文字整体不参与派生透明度。
    const float on = std::min(1.f, std::max(0.f, knob01));
    const int rr = std::max(1, s.trackHeight / 2);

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
        c.strokeRoundRect(trackRect.adjusted(-pad, -pad, -pad, -pad), rr + 2, s.focusRing,
                          visualStroke(c, 1));
    }

    if (s.decor) s.decor.call(c, trackRect, st);

    if (!label.empty() && !labelRect.isEmpty() && labelRect.w > 0) {
        setFontOf(c, t, fontPtOverride > 0 ? fontPtOverride : s.fontPt, false);
        c.drawText(labelRect, label, en ? s.text : s.textDisabled, AlignLeft | AlignVCenter);
    }
}

void paintSurfaceGlow(Canvas& c, const Rect& rect, int radiusDp, Color color, float strength) {
    if (rect.isEmpty() || strength <= 0.001f) return;
    if (!c.caps().shadow) return;   // 没有模糊阴影能力就不画，避免退化成实边方块
    const int baseA = std::clamp(static_cast<int>(color.a), 0, 255);
    const int a = std::clamp(static_cast<int>(std::lround(static_cast<float>(baseA) * strength * 0.90f)), 0, 255);
    if (a <= 0) return;

    // 外框：轮廓外扩 12dp 就是柔光能铺到的极限；把轮廓本身按 even-odd 从路径里挖掉，
    // 于是柔光只落在圆角之外，底色内部一个像素都不叠（不二次染色，圆角边也不留缝）。
    const int pad = visualDp(c, 12);
    const Rect outer = rect.adjusted(-pad, -pad, -pad, -pad);
    PathData outside;
    outside.beginContour();
    outside.addPoint(static_cast<float>(outer.x), static_cast<float>(outer.y));
    outside.addPoint(static_cast<float>(outer.right()), static_cast<float>(outer.y));
    outside.addPoint(static_cast<float>(outer.right()), static_cast<float>(outer.bottom()));
    outside.addPoint(static_cast<float>(outer.x), static_cast<float>(outer.bottom()));
    // Path 坐标已经是设备像素：圆角也要按画布 DPI 换算，才能和 fillRoundRect 的圆角严格重合。
    fillRoundRectPath(rect, static_cast<float>(visualDp(c, std::max(0, radiusDp))), outside);
    outside.computeBounds(1);

    c.save();
    c.setFillRule(FillRule::EvenOdd);
    c.clipPath(PathRef(new PathData(outside)), Point(0, 0));
    Canvas::ShadowSpec glow;
    glow.dx = 0.f;
    glow.dy = 0.f;
    glow.blur = static_cast<float>(visualDp(c, 3));
    glow.spread = 0.f;
    glow.color = color.withAlpha(a);
    c.drawShadow(rect, std::max(0, radiusDp), glow);
    c.restore();
}

}  // namespace nui
