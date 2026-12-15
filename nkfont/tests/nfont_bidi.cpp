// 双向文本（UAX#9 子集）与断行机会（UAX#14 子集）验收
//
// bidi 口径：
//   * 段方向取第一个强字符（L→0，R/AL→1）；
//   * 阿拉伯文的数字（EN）在 AL 后面变 AN（W2）；
//   * L2 之后视觉顺序里，纯 RTL 段整体反转、数字串内部保持正向。
// 断行口径：
//   * 中文标点「，。、）」不前置于行首（LB13）、「（《」不后置于行尾（LB14）；
//   * 拉丁单词内部不断（LB28）、连字符后不断（LB21）、数字串不断（LB25）。
#include <nfont/bidi.h>
#include <nfont/linebreak.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool ok, const std::string& what) {
    if (ok) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("  失败：%s\n", what.c_str());
    }
}

// 简易 UTF-8 解码（测试用，够覆盖阿拉伯/希伯来/中文）
std::vector<uint32_t> decode(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        size_t n = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c >> 5) == 0x6) {
            cp = c & 0x1F;
            n = 2;
        } else if ((c >> 4) == 0xE) {
            cp = c & 0x0F;
            n = 3;
        } else {
            cp = c & 0x07;
            n = 4;
        }
        for (size_t k = 1; k < n && i + k < s.size(); ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        out.push_back(cp);
        i += n;
    }
    return out;
}

std::string describe(const std::vector<uint32_t>& cps, const std::vector<size_t>& order) {
    std::string s;
    for (size_t idx : order) {
        if (idx < cps.size()) {
            if (cps[idx] < 0x80) {
                s.push_back(static_cast<char>(cps[idx]));
            } else {
                s += "?";
            }
        }
    }
    return s;
}

} // namespace

int main() {
    // ---------- 1) 纯 LTR：级别全 0，视觉顺序 = 逻辑顺序
    {
        const auto cps = decode("ABC def");
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.baseLevel == 0 && !r.rtl, "LTR 段方向为 0");
        bool allZero = true;
        for (uint8_t v : r.levels) allZero = allZero && v == 0;
        check(allZero, "LTR 文本级别全 0");
        const auto order = nfont::bidiVisualOrder(r.levels);
        check(order.size() == cps.size() && order.front() == 0 && order.back() == cps.size() - 1,
              "LTR 视觉顺序不变");
    }

    // ---------- 2) 纯 RTL（阿拉伯文）：段方向 1，级别全奇
    {
        const auto cps = decode("\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85");  // سلام
        check(cps.size() == 4, "阿拉伯文解码为 4 个码位");
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.rtl && r.baseLevel == 1, "阿拉伯文段方向为 RTL");
        bool allOdd = true;
        for (uint8_t v : r.levels) allOdd = allOdd && (v & 1);
        check(allOdd, "RTL 文本级别全奇");
        const auto order = nfont::bidiVisualOrder(r.levels);
        check(order.size() == 4 && order[0] == 3 && order[3] == 0, "RTL 文本视觉顺序整体反转");
    }

    // ---------- 3) 混合：拉丁在前、阿拉伯在后 → 阿拉伯段反转、拉丁段保持
    {
        const auto cps = decode("abc \xD7\x90\xD7\x91\xD7\x92");  // abc אבג
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        const auto order = nfont::bidiVisualOrder(r.levels);
        // 视觉顺序：abc 不动，אבג 反成 גבא
        check(order.size() == 7, "混合文本长度 7");
        bool latinIntact = order[0] == 0 && order[1] == 1 && order[2] == 2;
        bool hebrewReversed = order[4] == 6 && order[5] == 5 && order[6] == 4;
        check(latinIntact, "拉丁段视觉位置不变");
        check(hebrewReversed, "希伯来段整体反转（abc אבג → abc גבא）");
        check(!r.levels.empty() && r.levels[4] == 1, "希伯来字符级别为 1");
    }

    // ---------- 4) W2/W7：阿拉伯文后的数字按 AN 处理，拉丁后的数字按 L 处理
    {
        const auto cps = decode("\xD8\xB3 123");  // س 123
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.rtl, "阿拉伯文开头的段是 RTL");
        check(r.levels[2] == 2, "阿拉伯文后的数字升到级别 2（AN）");
        const auto latin = decode("abc 123");
        const nfont::BidiResult r2 = nfont::bidiResolve(latin);
        check(r2.levels[4] == 0, "拉丁文后的数字是级别 0（W7: EN→L）");
        // 纯数字串：没有强字符，W7 得靠 sos 兜底把 EN 收成 L，否则数字停在级别 2、
        // 中间空格按 N1 变 R（级别 1），L2 一重排「1 / 122」会显示成「122 / 1」。
        const auto onlyDigits = decode("1 / 122");
        const nfont::BidiResult r3 = nfont::bidiResolve(onlyDigits);
        bool allLtr = true;
        for (uint8_t v : r3.levels) allLtr = allLtr && (v & 1) == 0;
        const auto dOrder = nfont::bidiVisualOrder(r3.levels);
        bool identity = dOrder.size() == r3.levels.size();
        for (std::size_t k = 0; identity && k < dOrder.size(); ++k) identity = dOrder[k] == k;
        check(allLtr && identity, "纯数字串「1 / 122」保持左起顺序（W7 的 sos 兜底）");
    }

    // ---------- 4b) I2：RTL 段里的拉丁/数字必须抬到偶数级，否则会被当 RTL 逐字反序
    {
        const auto cps = decode("\xD8\xB3 DN100");  // س DN100
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.rtl, "阿拉伯文开头的段是 RTL");
        check(r.levels[2] == 2 && r.levels[6] == 2,
              "RTL 段里的 DN100 全部是级别 2（lv2=" + std::to_string(r.levels[2]) +
                  " lv6=" + std::to_string(r.levels[6]) + "）");
        const auto order = nfont::bidiVisualOrder(r.levels);
        // 视觉顺序里 DN100 应当连续且保持正向：D 在 N 前、N 在 1 前
        bool contiguous = true;
        std::size_t firstDigit = order.size();
        for (std::size_t k = 0; k < order.size(); ++k) {
            if (order[k] >= 2) {
                if (firstDigit == order.size()) firstDigit = k;
            }
        }
        for (std::size_t k = 0; k + 1 < order.size(); ++k) {
            if (order[k] >= 2 && order[k + 1] >= 2 && order[k + 1] != order[k] + 1) contiguous = false;
        }
        check(contiguous && firstDigit != order.size(),
              "DN100 在视觉顺序里连续且同向（first=" + std::to_string(firstDigit) + "）");
    }

    // ---------- 5) 断行：中文避头尾
    {
        const auto cps = decode("\xE4\xB8\xAD\xE6\x96\x87\xEF\xBC\x8C\xE6\xB5\x8B\xE8\xAF\x95");  // 中文，测试
        const auto br = nfont::lineBreakOpportunities(cps);
        check(!br[2], "「，」之前不断行（行首禁则 LB13）");
        check(br[3], "「，」之后可以断行");
        check(nfont::canBreakBetween(0x4E2D, 0x6587), "汉字之间可断（ID ÷ ID）");
        check(!nfont::canBreakBetween(0x6587, 0xFF0C), "汉字与「，」之间不断");
        check(!nfont::canBreakBetween(0xFF08, 0x4E2D), "「（」之后不断（行尾禁则 LB14）");
        check(!nfont::canBreakBetween(0x4E2D, 0xFF09), "「）」之前不断（LB13）");
    }

    // ---------- 6) 断行：拉丁单词 / 连字符 / 数字串 / 空格
    {
        const auto cps = decode("Hello world");
        const auto br = nfont::lineBreakOpportunities(cps);
        check(!br[1] && !br[4], "拉丁单词内部不断（LB28）");
        check(br[6], "空格之后可以断（LB18）");
        check(!nfont::canBreakBetween('A', 'B'), "字母之间不断");
        check(!nfont::canBreakBetween('a', '-'), "连字符之前不断（LB21）");
        check(nfont::canBreakBetween('-', 'a'), "连字符之后可以断（拆词）");
        check(!nfont::canBreakBetween('1', '.'), "数字与小数点不断（LB25）");
        check(!nfont::canBreakBetween('.', '5'), "小数点与数字不断（LB25）");
        check(nfont::canBreakBetween(0x4E2D, 'A'), "汉字与拉丁之间可断");
    }

    // ---------- 8) 显式嵌入与隔离（X1–X8 / X10）
    {
        // RLE ... PDF 里的拉丁被抬到级别 1
        const std::vector<uint32_t> cps{'a', 0x202B, 'b', 'c', 0x202C, 'd'};
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.levels[0] == 0, "RLE 之前的字符级别 0");
        check(r.levels[2] == 2 && r.levels[3] == 2,
              "RLE 内的拉丁抬到级别 2（I2：奇数级里的 L 要 +1，lv2=" + std::to_string(r.levels[2]) + "）");
        check(r.levels[5] == 0, "PDF 之后恢复级别 0（lv5=" + std::to_string(r.levels[5]) + "）");
    }
    {
        // RLO：强制反向后，abc 变级别 1 且视觉顺序反转
        const std::vector<uint32_t> cps{'a', 0x202E, 'b', 'c', 0x202D, 'd'};
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.levels[2] == 1 && r.levels[3] == 1, "RLO 内字符级别 1");
        const auto order = nfont::bidiVisualOrder(r.levels);
        size_t pos2 = order.size();
        size_t pos3 = order.size();
        for (size_t k = 0; k < order.size(); ++k) {
            if (order[k] == 2) pos2 = k;
            if (order[k] == 3) pos3 = k;
        }
        check(pos2 < order.size() && pos3 < order.size() && pos2 > pos3, "RLO 内两个字符视觉反转（c 在 b 左边）");
        check(r.levels[5] == 2, "RLO 之后接 LRO，级别回到 2（lv5=" + std::to_string(r.levels[5]) + "）");
    }
    {
        // LRI/PDI：RTL 段里塞一段 LTR，隔离内容级别 2，两侧隔离符留在段级别 1
        const std::vector<uint32_t> cps{0x05D0, 0x2066, 'a', 'b', 'c', 0x2069, 0x05D1};
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.baseLevel == 1, "段方向仍是 RTL");
        check(r.levels[2] == 2 && r.levels[4] == 2,
              "LRI 内容级别 2（lv2=" + std::to_string(r.levels[2]) + "）");
        check(r.levels[1] == 1 && r.levels[5] == 1,
              "LRI/PDI 自身留在段级别 1（lv1=" + std::to_string(r.levels[1]) + "）");
        const auto order = nfont::bidiVisualOrder(r.levels);
        // 隔离内容在视觉顺序里保持 abc 正向
        bool abcForward = false;
        for (size_t k = 0; k + 2 < order.size(); ++k) {
            if (order[k] == 2 && order[k + 1] == 3 && order[k + 2] == 4) abcForward = true;
        }
        check(abcForward, "隔离内容 abc 视觉上保持正向");
    }
    {
        // FSI：内容首个强字符决定方向（希伯来 → 奇级，拉丁 → 偶级）
        const std::vector<uint32_t> rtl{0x2068, 0x05D0, 0x05D1, 0x2069, 'x'};
        const nfont::BidiResult r1 = nfont::bidiResolve(rtl);
        check(r1.levels[1] == 1 && r1.levels[2] == 1,
              "FSI+希伯来 → 内容级别 1（lv1=" + std::to_string(r1.levels[1]) + "）");

        const std::vector<uint32_t> ltr{0x2068, 'a', 'b', 0x2069, 'x'};
        const nfont::BidiResult r2 = nfont::bidiResolve(ltr);
        check(r2.levels[1] == 2 && r2.levels[2] == 2,
              "FSI+拉丁 → 内容级别 2（lv1=" + std::to_string(r2.levels[1]) + "）");
    }
    {
        // 溢出：130 层 RLE，级别必须被夹在 125，且不崩
        std::vector<uint32_t> cps;
        for (int k = 0; k < 130; ++k) cps.push_back(0x202B);
        cps.push_back('a');
        for (int k = 0; k < 130; ++k) cps.push_back(0x202C);
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.levels[130] <= 125 && (r.levels[130] & 1),
              "130 层 RLE 溢出不越界（level=" + std::to_string(r.levels[130]) + "）");

        // 只有 RLE 没有 PDF：不能崩，级别封顶
        std::vector<uint32_t> open(200, 0x202B);
        open.push_back('a');
        const nfont::BidiResult r2 = nfont::bidiResolve(open);
        check(r2.levels[200] <= 125, "只开不关也不越界（level=" + std::to_string(r2.levels[200]) + "）");
    }

    // ---------- 9) 括号对（N0）与镜像（L4）
    {
        // RTL 段："א (abc) ב"：括号嵌在 R 里、内部是 L → 括号取嵌入方向 R
        const std::vector<uint32_t> cps{0x05D0, ' ', '(', 'a', 'b', 'c', ')', ' ', 0x05D1};
        const nfont::BidiResult r = nfont::bidiResolve(cps);
        check(r.levels[2] == 1 && r.levels[6] == 1,
              "RTL 段里的括号级别 1（lv2=" + std::to_string(r.levels[2]) + " lv6=" +
                  std::to_string(r.levels[6]) + "）");
        check((r.levels[2] & 1) == 1 && nfont::bidiMirror(cps[2]) == ')', "括号在 RTL 里要镜像");

        // LTR 段："abc (אבג) def"：括号内部是 R、前面是 L → 括号取嵌入方向 L，不镜像
        const std::vector<uint32_t> cps2{'a', 'b', 'c', ' ', '(', 0x05D0, 0x05D1, ')', ' ', 'd'};
        const nfont::BidiResult r2 = nfont::bidiResolve(cps2);
        check(r2.levels[4] == 0 && r2.levels[7] == 0,
              "LTR 段里的括号级别 0（lv4=" + std::to_string(r2.levels[4]) + " lv7=" +
                  std::to_string(r2.levels[7]) + "）");
    }
    {
        check(nfont::bidiBracketType('(') == nfont::BracketType::Open, "「(」是开括号");
        check(nfont::bidiBracketType(')') == nfont::BracketType::Close, "「)」是闭括号");
        check(nfont::bidiBracketType('A') == nfont::BracketType::None, "字母不是括号");
        check(nfont::bidiMirror('(') == ')', "镜像：( → )");
        check(nfont::bidiMirror(')') == '(', "镜像：) → (");
        check(nfont::bidiMirror(0x3008) == 0x3009, "镜像：〈 → 〉");
        check(nfont::bidiMirror('<') == '>', "镜像：< → >");
        check(nfont::bidiMirror(0x2264) == 0x2265, "镜像：≤ → ≥");
        check(nfont::bidiMirror('A') == 'A', "非镜像字符原样返回");
    }

    // ---------- 7) 强制换行 \n
    {
        const auto cps = decode("a\nb");
        const auto br = nfont::lineBreakOpportunities(cps);
        check(br[2], "换行符之后是强制断点");
        check(!br[1], "换行符之前不断（先断在 \\n 之后的空行）");
    }

    // ---------- 10) 断行补强（#44）：RI 配对 / 希伯来 LB21a / 泰老高棉简化断词
    {
        // 国旗 emoji：区域指示符两两成对，只在偶数个 RI 之后才能断
        const std::vector<uint32_t> flags{0x1F1E8, 0x1F1F3, 0x1F1FA, 0x1F1F8, 0x1F1EF, 0x1F1F5};  // CN US JP
        const auto br = nfont::lineBreakOpportunities(flags);
        check(!br[1] && !br[3] && !br[5], "每面国旗内部不断（LB30a 奇数个 RI）");
        check(br[2] && br[4], "国旗之间可以断（偶数个 RI 之后）");
        const std::vector<uint32_t> oneFlag{0x1F1E8, 0x1F1F3};
        const auto br1 = nfont::lineBreakOpportunities(oneFlag);
        check(!br1[1], "单面国旗内部不断");
    }
    {
        // 希伯来：字母之间不断，字母 + 连字符之后不断（LB21a），连字符之前不断
        const std::vector<uint32_t> heb{0x05D0, 0x05D1};  // אב
        check(!nfont::lineBreakOpportunities(heb)[1], "希伯来字母之间不断（LB28）");
        const std::vector<uint32_t> hyph{0x05D0, '-', 0x05D1};  // א-ב
        const auto br = nfont::lineBreakOpportunities(hyph);
        check(!br[1], "希伯来字母与连字符之间不断（LB21）");
        check(!br[2], "希伯来字母后的连字符不作断点（LB21a）");
        // 拉丁字母后的连字符仍可断，用来对照 LB21a 只对 HL 生效
        const std::vector<uint32_t> lat{'a', '-', 'b'};
        check(nfont::lineBreakOpportunities(lat)[2], "拉丁字母后的连字符仍可断（LB21a 不误伤）");
    }
    {
        // 泰文：原来整段不可断（SA→AL），现在按字断，但前置元音符要粘住后字
        const std::vector<uint32_t> thai{0x0E01, 0x0E02};  // กข
        check(nfont::lineBreakOpportunities(thai)[1], "泰文辅音之间可断（SA→ID）");
        const std::vector<uint32_t> vowel{0x0E40, 0x0E01, 0x0E02};  // เกข：เ ก ข
        const auto br = nfont::lineBreakOpportunities(vowel);
        check(!br[1], "前置元音符 เ 不与后一个辅音分开");
        check(br[2], "元音+辅音之后可以断");
        // 老挝文 ເ（U+0EC0）同理
        const std::vector<uint32_t> lao{0x0EC0, 0x0E81};
        check(!nfont::lineBreakOpportunities(lao)[1], "老挝文前置元音 ເ 粘住后字");
        // 高棉 COENG（U+17D2）引导的下标辅音不能与主辅音分开
        const std::vector<uint32_t> khmer{0x1780, 0x17D2, 0x1781};
        check(!nfont::lineBreakOpportunities(khmer)[2], "高棉 COENG 之后不断");
        // 泰文的后续元音/声调符号粘住前一个辅音（不可以落在行首）
        const std::vector<uint32_t> saraA{0x0E1B, 0x0E30, 0x0E17};  // ปะท
        check(!nfont::lineBreakOpportunities(saraA)[1], "SARA A（ะ）不与前一个辅音分开");
        const std::vector<uint32_t> tone{0x0E01, 0x0E48, 0x0E02};  // ก่ข
        check(!nfont::lineBreakOpportunities(tone)[1], "声调符号（่）不与前一个辅音分开");
    }

    std::printf("PASS %d / FAIL %d\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}