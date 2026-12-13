#include "nfont/linebreak.h"

namespace nfont {
namespace {

bool inRange(uint32_t cp, uint32_t lo, uint32_t hi) { return cp >= lo && cp <= hi; }

bool isCombining(uint32_t cp) {
    return inRange(cp, 0x0300, 0x036F) || inRange(cp, 0x0483, 0x0489) || inRange(cp, 0x0591, 0x05BD) ||
           inRange(cp, 0x0610, 0x061A) || inRange(cp, 0x064B, 0x065F) ||
           // 泰文：SARA A / MAI HAN-AKAT / 上下附标 / 声调符号都要粘住前面的辅音
           inRange(cp, 0x0E30, 0x0E3A) || inRange(cp, 0x0E47, 0x0E4E) ||
           // 老挝文：同类附标与声调
           inRange(cp, 0x0EB0, 0x0EB9) || inRange(cp, 0x0EBB, 0x0EBD) || inRange(cp, 0x0EC8, 0x0ECD) ||
           inRange(cp, 0x1AB0, 0x1AFF) || inRange(cp, 0x20D0, 0x20F0) || inRange(cp, 0xFE20, 0xFE2F);
}

} // namespace

LineBreakClass lineBreakClassOf(uint32_t cp) {
    // ---- 强制换行
    if (cp == 0x0A) return LineBreakClass::LF;
    if (cp == 0x0D) return LineBreakClass::CR;
    if (cp == 0x0B || cp == 0x0C || cp == 0x85 || cp == 0x2028 || cp == 0x2029) return LineBreakClass::BK;

    // ---- 空白与不可断
    if (cp == 0x20 || cp == 0x1680 || inRange(cp, 0x2000, 0x2006) || inRange(cp, 0x2008, 0x200A) ||
        cp == 0x205F || cp == 0x3000) {
        return LineBreakClass::SP;
    }
    if (cp == 0x200B) return LineBreakClass::ZW;
    if (cp == 0x2060 || cp == 0xFEFF) return LineBreakClass::WJ;
    if (cp == 0xA0 || cp == 0x202F || cp == 0x2011) return LineBreakClass::GL;
    if (isCombining(cp) || cp == 0x200D || cp == 0xFE0E || cp == 0xFE0F || cp == 0x3099 || cp == 0x309A) {
        return LineBreakClass::CM;
    }

    // ---- CJK 标点（避头尾）
    if (cp == 0x3001 || cp == 0x3002 || cp == 0xFF0C || cp == 0xFF0E || cp == 0xFF1A || cp == 0xFF1B ||
        cp == 0xFE50 || cp == 0xFE52 || cp == 0xFE12 || cp == 0xFF61) {
        return LineBreakClass::CL;
    }
    if (cp == 0xFF01 || cp == 0xFF1F || cp == 0x203C || cp == 0x2047) return LineBreakClass::EX;
    if (cp == 0x3009 || cp == 0x300B || cp == 0x300D || cp == 0x300F || cp == 0x3011 || cp == 0x3015 ||
        cp == 0x3017 || cp == 0x3019 || cp == 0x301B || cp == 0x301E || cp == 0x301F || cp == 0xFF09 ||
        cp == 0xFF3D || cp == 0xFF5D) {
        return LineBreakClass::CP;
    }
    if (cp == 0x3008 || cp == 0x300A || cp == 0x300C || cp == 0x300E || cp == 0x3010 || cp == 0x3014 ||
        cp == 0x3016 || cp == 0x3018 || cp == 0x301A || cp == 0x301D || cp == 0xFF08 || cp == 0xFF3B ||
        cp == 0xFF5B) {
        return LineBreakClass::OP;
    }
    if (cp == 0x3005 || cp == 0x3007 || cp == 0x303B || cp == 0x30FB || cp == 0xFF65 || cp == 0x00B7) {
        return LineBreakClass::NS;  // 中点/循环符号：前后都不好断
    }
    if (inRange(cp, 0x3040, 0x30FF) || inRange(cp, 0x3400, 0x4DBF) || inRange(cp, 0x4E00, 0x9FFF) ||
        inRange(cp, 0xF900, 0xFAFF) || cp == 0xFF05 || cp == 0xFF06 || cp == 0xFF1C || cp == 0xFF1E) {
        return LineBreakClass::ID;
    }

    // ---- 数字与符号
    if (inRange(cp, 0x30, 0x39) || inRange(cp, 0xFF10, 0xFF19)) return LineBreakClass::NU;
    if (cp == 0x24 || cp == 0x25 || cp == 0x2B || cp == 0x5C || cp == 0xA2 || cp == 0xA3 || cp == 0xA4 ||
        cp == 0xA5 || cp == 0xB0 || cp == 0xB1 || cp == 0x2012 || cp == 0x2013 || cp == 0x2014) {
        return LineBreakClass::PR;
    }
    if (cp == 0x2C || cp == 0x2E || cp == 0x3A || cp == 0x3B || cp == 0x30 || cp == 0x5D || cp == 0x2024 ||
        cp == 0x2025 || cp == 0x2026) {
        return LineBreakClass::IS;
    }
    if (cp == 0x21 || cp == 0x3F) return LineBreakClass::EX;
    if (cp == 0x2F) return LineBreakClass::SY;
    if (cp == 0x22 || cp == 0x27 || cp == 0xAB || cp == 0xBB || cp == 0x2018 || cp == 0x2019 ||
        cp == 0x201C || cp == 0x201D) {
        return LineBreakClass::QU;
    }
    if (cp == 0x28 || cp == 0x5B || cp == 0x7B) return LineBreakClass::OP;
    if (cp == 0x29 || cp == 0x5D || cp == 0x7D) return LineBreakClass::CP;
    if (cp == 0x2D || cp == 0x2010) return LineBreakClass::HY;

    // ---- emoji
    if (inRange(cp, 0x1F1E6, 0x1F1FF)) return LineBreakClass::RI;   // 国旗（区域指示符）
    if (inRange(cp, 0x1F000, 0x1FAFF) || inRange(cp, 0x2600, 0x27BF)) return LineBreakClass::ID;

    // ---- 希伯来字母（LB21a 要单列：希伯来字母 + 连字符之后不断）
    if (inRange(cp, 0x05D0, 0x05EA) || inRange(cp, 0x05EF, 0x05F2) || inRange(cp, 0xFB1D, 0xFB4F)) {
        return LineBreakClass::HL;
    }
    // ---- 东南亚文字（泰/老/高棉）：无字典，按字符断（简化音节断词，见 breakBetween 的元音符规则）
    if (inRange(cp, 0x0E00, 0x0E7F) || inRange(cp, 0x0E80, 0x0EFF) || inRange(cp, 0x1000, 0x109F) ||
        inRange(cp, 0x1780, 0x17FF) || inRange(cp, 0x19E0, 0x19FF) || inRange(cp, 0x0F00, 0x0FFF) ||
        inRange(cp, 0x10000, 0x1007F) || inRange(cp, 0x10080, 0x100FF)) {
        return LineBreakClass::SA;
    }

    // ---- 韩文
    if (inRange(cp, 0x1100, 0x115F) || inRange(cp, 0xA960, 0xA97C)) return LineBreakClass::JL;
    if (inRange(cp, 0x1160, 0x11A7) || inRange(cp, 0xD7B0, 0xD7C6)) return LineBreakClass::JV;
    if (inRange(cp, 0x11A8, 0x11FF) || inRange(cp, 0xD7CB, 0xD7FB)) return LineBreakClass::JT;
    if (inRange(cp, 0xAC00, 0xD7A3)) return LineBreakClass::H2;

    if (cp == 0x09) return LineBreakClass::BA;  // Tab
    return LineBreakClass::AL;
}

namespace {

LineBreakClass resolveAl(LineBreakClass c) {
    // AI/XX 一律当 AL（无字典、无语言标注）；HL 在除 LB21a 之外的规则里与 AL 同权；
    // CJ 当 ID（中日文按字断）。
    // SA（泰/老/高棉等无空格文字）也按 ID 处理：没有词典也总得能断行，
    // 真正的"音节"靠下面的"元音符粘后字"规则近似。
    if (c == LineBreakClass::AI || c == LineBreakClass::XX) return LineBreakClass::AL;
    if (c == LineBreakClass::HL) return LineBreakClass::AL;
    if (c == LineBreakClass::CJ || c == LineBreakClass::SA) return LineBreakClass::ID;
    return c;
}

bool isLeadingVowel(uint32_t cp) {
    // 泰文/老挝文的"前置元音符"：书写在辅音之前，断行时必须与后面的辅音连在一起
    return (cp >= 0x0E40 && cp <= 0x0E44) || (cp >= 0x0EC0 && cp <= 0x0EC4) || cp == 0x0E33 || cp == 0x0EB3 ||
           cp == 0x17D2;  // 高棉 COENG：下标辅音引导符，必须粘住后面的辅音
}

bool isHangul(LineBreakClass c) {
    return c == LineBreakClass::JL || c == LineBreakClass::JV || c == LineBreakClass::JT ||
           c == LineBreakClass::H2 || c == LineBreakClass::H3;
}

// 核心判据：a 与 b 之间能否断行（空格/组合标记由外层预处理）
bool breakBetween(LineBreakClass a, LineBreakClass b) {
    a = resolveAl(a);
    b = resolveAl(b);

    // LB4/LB5：强制换行
    if (a == LineBreakClass::BK || a == LineBreakClass::LF || a == LineBreakClass::NL) return true;
    if (a == LineBreakClass::CR) return b != LineBreakClass::LF;

    // LB6：× BK/CR/LF/NL
    if (b == LineBreakClass::BK || b == LineBreakClass::CR || b == LineBreakClass::LF ||
        b == LineBreakClass::NL) {
        return false;
    }
    // LB7：× SP、× ZW
    if (b == LineBreakClass::SP || b == LineBreakClass::ZW) return false;
    // LB8：ZW 之后可断
    if (a == LineBreakClass::ZW) return true;
    // LB11：× WJ、WJ ×
    if (a == LineBreakClass::WJ || b == LineBreakClass::WJ) return false;
    // LB12/LB12a：GL ×，× GL
    if (a == LineBreakClass::GL) return false;
    if (b == LineBreakClass::GL && a != LineBreakClass::SP && a != LineBreakClass::BA &&
        a != LineBreakClass::HY) {
        return false;
    }
    // LB13：× CL/CP/EX/IS/SY —— 行首禁则
    if (b == LineBreakClass::CL || b == LineBreakClass::CP || b == LineBreakClass::EX ||
        b == LineBreakClass::IS || b == LineBreakClass::SY) {
        return false;
    }
    // LB14：OP × —— 行尾禁则
    if (a == LineBreakClass::OP) return false;
    // LB16：CL/CP/QU × NS
    if ((a == LineBreakClass::CL || a == LineBreakClass::CP || a == LineBreakClass::QU) &&
        b == LineBreakClass::NS) {
        return false;
    }
    // LB18：SP 之后可以断
    if (a == LineBreakClass::SP) return true;
    // LB19：× QU、QU ×
    if (b == LineBreakClass::QU || a == LineBreakClass::QU) return false;
    // LB20：CB 两侧均可断
    if (a == LineBreakClass::CB || b == LineBreakClass::CB) return true;
    // LB21：× BA/HY/NS、BB ×
    if (b == LineBreakClass::BA || b == LineBreakClass::HY || b == LineBreakClass::NS) return false;
    if (a == LineBreakClass::BB) return false;
    // LB22：× IN
    if (b == LineBreakClass::IN) return false;
    // LB23：AL/NU 相互黏连
    if ((a == LineBreakClass::AL || a == LineBreakClass::NU) &&
        (b == LineBreakClass::AL || b == LineBreakClass::NU)) {
        return false;
    }
    // LB23a：PR × ID/EB/EM、ID/EB/EM × PO
    if (a == LineBreakClass::PR && (b == LineBreakClass::ID || b == LineBreakClass::EB || b == LineBreakClass::EM)) {
        return false;
    }
    if ((a == LineBreakClass::ID || a == LineBreakClass::EB || a == LineBreakClass::EM) &&
        b == LineBreakClass::PO) {
        return false;
    }
    // LB24：PR/PO × AL、AL × PR/PO
    if ((a == LineBreakClass::PR || a == LineBreakClass::PO) && b == LineBreakClass::AL) return false;
    if (a == LineBreakClass::AL && (b == LineBreakClass::PR || b == LineBreakClass::PO)) return false;
    // LB25：数字串整体不断（¥1,234.56、12:30 这类）
    if (a == LineBreakClass::NU &&
        (b == LineBreakClass::NU || b == LineBreakClass::SY || b == LineBreakClass::IS ||
         b == LineBreakClass::CL || b == LineBreakClass::CP || b == LineBreakClass::PO ||
         b == LineBreakClass::PR)) {
        return false;
    }
    if ((a == LineBreakClass::PR || a == LineBreakClass::PO || a == LineBreakClass::OP ||
         a == LineBreakClass::HY || a == LineBreakClass::IS || a == LineBreakClass::SY) &&
        b == LineBreakClass::NU) {
        return false;
    }
    // LB26/LB27：韩文音节
    if (a == LineBreakClass::JL && (b == LineBreakClass::JL || b == LineBreakClass::JV ||
                                    b == LineBreakClass::H2 || b == LineBreakClass::H3)) {
        return false;
    }
    if ((a == LineBreakClass::JV || a == LineBreakClass::H2) &&
        (b == LineBreakClass::JV || b == LineBreakClass::JT)) {
        return false;
    }
    if ((a == LineBreakClass::JT || a == LineBreakClass::H3) && b == LineBreakClass::JT) return false;
    if (isHangul(a) && b == LineBreakClass::PO) return false;
    if (a == LineBreakClass::PR && isHangul(b)) return false;
    // LB28：AL × AL
    if (a == LineBreakClass::AL && b == LineBreakClass::AL) return false;
    // LB29：IS × AL
    if (a == LineBreakClass::IS && b == LineBreakClass::AL) return false;
    // LB30：AL/NU × OP、CP × AL/NU
    if ((a == LineBreakClass::AL || a == LineBreakClass::NU) && b == LineBreakClass::OP) return false;
    if (a == LineBreakClass::CP && (b == LineBreakClass::AL || b == LineBreakClass::NU)) return false;
    // LB30b：EB × EM
    if (a == LineBreakClass::EB && b == LineBreakClass::EM) return false;

    // LB31：其余都可断
    return true;
}

} // namespace

bool canBreakBetween(uint32_t before, uint32_t after) {
    return breakBetween(lineBreakClassOf(before), lineBreakClassOf(after));
}

std::vector<bool> lineBreakOpportunities(const std::vector<uint32_t>& cps) {
    std::vector<bool> out(cps.size() + 1, false);
    if (cps.empty()) return out;

    std::vector<LineBreakClass> cls(cps.size());
    for (size_t i = 0; i < cps.size(); ++i) cls[i] = lineBreakClassOf(cps[i]);
    // LB10：段首的组合标记按 AL 处理
    if (cls[0] == LineBreakClass::CM) cls[0] = LineBreakClass::AL;

    out[0] = false;
    for (size_t i = 1; i < cps.size(); ++i) {
        // LB9：组合标记黏在前一个字后面，前面不断
        if (lineBreakClassOf(cps[i]) == LineBreakClass::CM) {
            out[i] = false;
            continue;
        }
        // 往前找"最后一个非空格、非组合标记"的字做判据
        size_t j = i;
        bool sawSpace = false;
        while (j > 0) {
            --j;
            const LineBreakClass c = cls[j];
            if (c == LineBreakClass::SP) {
                sawSpace = true;
                continue;
            }
            if (c == LineBreakClass::CM) continue;
            break;
        }
        const LineBreakClass a = cls[j];
        const LineBreakClass b = cls[i];
        bool brk = breakBetween(a, b);
        // 中间夹了空格：空格后已 LB18 允许断，但行首禁则（CL/CP/EX/IS/SY）仍然不许
        if (sawSpace && b != LineBreakClass::CL && b != LineBreakClass::CP && b != LineBreakClass::EX &&
            b != LineBreakClass::IS && b != LineBreakClass::SY) {
            brk = true;
        }
        // LB21a：HL (HY|BA) × —— 希伯来字母后的连字符不许断（避免 "-" 落到下一行行首）
        if (brk && i >= 2 && cls[i - 2] == LineBreakClass::HL &&
            (cls[i - 1] == LineBreakClass::HY || cls[i - 1] == LineBreakClass::BA)) {
            brk = false;
        }
        // LB30a：RI 两两成对（国旗 emoji），只在偶数个连续 RI 之后才允许断
        if (brk && cls[i] == LineBreakClass::RI && i >= 1 && cls[i - 1] == LineBreakClass::RI) {
            size_t run = 0;
            for (size_t k = i; k > 0 && cls[k - 1] == LineBreakClass::RI; --k) ++run;
            if ((run % 2) == 1) brk = false;
        }
        // 泰/老文的简化断词：前置元音符（เ แ โ ใ ไ）必须和后一个辅音留在同一行
        if (brk && isLeadingVowel(cps[j])) brk = false;
        out[i] = brk;
    }
    out[cps.size()] = true;  // 行尾
    return out;
}

} // namespace nfont