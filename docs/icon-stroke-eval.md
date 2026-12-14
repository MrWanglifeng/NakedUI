# 图标 stroke 语义：根因与修复方案（评估）

## 1. 现象

命令组 / Ribbon / 工具栏里的业务图标：大部分画成"空心细线 / 双线"，一部分只剩外框、
里面的笔画整根不见（"没有宽度、没有填充、绘制不全"）。而选择命令那枚是对的。

## 2. 根因（三条，叠加）

### 2.1 移植时把所有图元都当成了"实心"

H 版 `tools/gen_glyph_paths.py` 输出每条图元 4 个字段：

```
{ "d", fill, stroke, tone }   // fill=1 填充；stroke=线宽(viewBox 单位)，0 表示填充
```

H 版真实数据（`H:\QtProject\OnePDF\src\common\GlyphPaths.inc`，256 行）分布：

| 字段 | 分布 |
| --- | --- |
| fill | `1` × 118，`0` × 21（21 条是纯描边图元） |
| stroke | `0` × 108，其余 0.5 / 1.5 / 2 / 2.5 / 3 / 4 / 5 / 6 / 7.5 / 9 / 10 |

移植到 OnePDF 后（`D:\QtProject\OnePDF\src\app\glyphs\glyph_paths.inc`）：
**139 条图元全部写成 `fill=1, stroke=0`** —— 那 21 条描边图元的中心线被当成闭合轮廓去填充，
一条线填出来是零面积/一条发丝，再叠上 UI 层的描边，屏幕上就是"双线"和"缺笔画"。

`AppIcons.cpp` 里还有一处硬编码：`registerIcon(..., true)`，无论数据怎么写都按填充注册。

### 2.2 NakedUI 的注册接口只有"整枚图标一个 fill 开关"

`registerIcon(paths, count, viewBox, filled)` —— 一次注册只能整体填或整体描边，
线宽还得由绘制方传 `strokePx`（默认 `sizePx/10`）。SVG 图标包里
"实心主体 + 描边角标"（软盘+铅笔、方框+X）这种复合图标表达不出来。

### 2.3 开放线段被 3 点过滤整根丢掉

注册图元的展平函数里原来写的是 `if (pl.size() < 3) continue;`。
`M12,12 L52,52` 这种两点的线段是**合法的描边图元**，但只有 2 个点，
于是"十字、加号、箭头杆、对勾的一笔"全部消失 —— 这正是"图标只剩外框"的直接原因。

## 3. 已做的修改（仅 NakedUI，未动 OnePDF）

| 文件 | 改动 | 影响面 |
| --- | --- | --- |
| `include/nakedui/graphics/icon.h` | 新增 `struct IconPathSpec { const char* d; bool filled; float strokeUnits; }` 与 `registerIconPaths(specs, count, viewBox)`；`iconIsFilled()` 注释明确为"全部图元都实心" | 纯新增，旧 API `registerIcon` 不变 |
| `src/core/icon.cpp` | `RegIcon` 增加逐图元 `filled[]` / `strokeUnits[]` / `allFilled` / `anyStroke`；`flattenRegIcon` 改成按图元分流（实心 → fills，描边 → 按线宽分档），描边线宽 = `strokeUnits × sizePx / viewBox`（0 时才回退到调用方 strokePx）；`iconGeometry` 多档线宽改成"每档落临时 PathData 再拼接"（`strokeToFill` 会 clear 目标）；`iconFilledGeometry` 遇到 `anyStroke` 面板直接转 `iconGeometry`（否则填中心线等于没画）；开放线段最小点数按 `filled ? 3 : 2` | 只影响"注册通道"；内置 24 网格图标走 `pathOf()` 分支，逐像素不变 |
| `examples/gallery/main.cpp` | 图标卡片末段加自检：`registerIconPaths` 注册"纯描边（圆+X，stroke-width 4/64）"与"实心块+描边线"两枚，按 16/24/40 三档画 | 只加演示行 |

## 4. 验证

- 编译：`nakedui` / `gallery` / `treeview_demo` / `commandgroup_demo` 全部 0 error 0 warning。
- 像素回归（物理像素 2560×1380 基准）：`treeview` 与 `commandgroup` 均
  `RESULT: IDENTICAL pixels=3517440` —— 内置图标与所有既有控件零变化。
- 描边语义实拍：`docs/shots/icon-stroke.png`（整窗）、`docs/shots/icon-stroke-proof.png`（图标条裁切、2× 放大）。
  圆+X 在 16/24/40 三档都按线宽比例正确成形，说明 `strokeUnits` 的缩放链路通了。

## 5. 剩下的活（等 OnePDF 解冻后做，约 30 分钟）

1. 重跑生成脚本：把 H 版 `tools/gen_glyph_paths.py` 的 `SVG_DIR` 指向 `H:\QtProject\OnePDF\src\Svg`、
   `OUT` 指向 `D:\QtProject\OnePDF\src\app\glyphs\glyph_paths.inc`，`check_enum_order()` 改为读
   `D:\QtProject\OnePDF\src\app\glyphs\AppIcons.h`。**不要手抄几何**：数据必须原样搬 H 版。
2. `AppIcons.cpp` 的注册改成逐图元：

```cpp
std::vector<nui::IconPathSpec> specs;
for (int i = 0; i < r.count; ++i) {
    const GlyphShape& s = kGlyphShapes[r.first + i];
    specs.push_back({s.d, s.fill != 0, s.stroke});
}
t[g] = nui::registerIconPaths(specs.data(), (int)specs.size(), 64.f);
```

3. 回归：`docs/reports/diff-glyphs.png` 那套对照（106 枚图标 × 16/24/32 三档）重新出图比对。

## 6. 结论

不是"某个图标画错"，是**注册通道缺两件事**：逐图元 fill/stroke 语义、以及 SVG 的
`stroke-width` 传递。两件都补在 NakedUI（通用能力，任何业务图标集都能用），
OnePDF 侧只要把原样数据接上就对齐 H 版 —— 不需要在控件层为图标写任何特例。
