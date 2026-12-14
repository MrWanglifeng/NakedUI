// NakedUI - 极简 JSON 单测（src/core/json.h）
// 只测快照真正依赖的那部分能力：建树、按 key 取、数组遍历、dump 稳定、坏数据不抛异常。
#include "data/json.h"

#include <cstdio>
#include <string>

using namespace nui;

namespace {

int g_fails = 0;

void check(bool ok, const char* tag, const std::string& detail) {
    if (!ok) ++g_fails;
    std::printf("%s %-46s %s\n", ok ? "PASS" : "FAIL", tag, detail.c_str());
}

void expectStr(const char* tag, const std::string& got, const std::string& want) {
    check(got == want, tag, "got=" + got + " want=" + want);
}

// 1) 建树 + dump + 再解析，值要一致
void testRoundTrip() {
    std::printf("\n[1] 建树 / dump / 回读\n");
    json root;
    root["format"] = "nakedui.dock";
    root["version"] = 2;
    json docks = json::array();
    json d0;
    d0["id"] = "props";
    d0["title"] = "属性";
    docks.push_back(std::move(d0));
    root["docks"] = std::move(docks);
    root["rect"] = json::array({10, 20, 300, 200});

    const std::string text = root.dump(2);
    check(text.find("\"format\": \"nakedui.dock\"") != std::string::npos, "带缩进且有空格", text.substr(0, 40));
    check(text.find("属性") != std::string::npos, "中文原样输出，不进 \\u 转义", "");

    const json back = json::parse(text, false);
    check(!back.isDiscarded(), "回读成功", "");
    expectStr("字符串保持一致", back["format"].get<std::string>(), "nakedui.dock");
    check(back["version"].get<int>() == 2, "整数保持一致", "");
    check(back["docks"].size() == 1, "数组长度", "");
    expectStr("数组元素取 key", back["docks"][0]["title"].get<std::string>(), "属性");
    check(back["rect"].size() == 4 && back["rect"][2].get<int>() == 300, "数组按位取", "");

    // 紧凑格式不含空格
    const std::string tight = root.dump();
    check(tight.find("\"version\":2") != std::string::npos, "紧凑格式无空格", tight.substr(0, 30));
}

// 2) 成员顺序稳定：dump 两次必须字节一致（快照可比对的前提）
void testStableOrder() {
    std::printf("\n[2] 成员顺序稳定\n");
    json j;
    j["b"] = 1;
    j["a"] = 2;
    j["c"] = 3;
    const std::string first = j.dump();
    const std::string second = j.dump();
    expectStr("插入顺序即输出顺序", first, "{\"b\":1,\"a\":2,\"c\":3}");
    expectStr("两次 dump 一致", first, second);
}

// 3) 转义与 Unicode
void testEscapes() {
    std::printf("\n[3] 转义 / Unicode\n");
    json s;
    s["t"] = std::string("a\"b\\c\nd\te");
    const std::string text = s.dump();
    check(text.find("\\\"") != std::string::npos && text.find("\\\\") != std::string::npos, "引号与反斜杠被转义", text);

    const json back = json::parse(text, false);
    expectStr("转义往返一致", back["t"].get<std::string>(), "a\"b\\c\nd\te");

    // \u4e2d = 中；代理对 \ud83d\ude00 = 😀
    const json u = json::parse("{\"a\":\"\\u4e2d\",\"b\":\"\\ud83d\\ude00\"}", false);
    check(!u.isDiscarded(), "\\u 解析成功", "");
    expectStr("\\uXXXX 转 UTF-8", u["a"].get<std::string>(), "中");
    expectStr("代理对转 4 字节 UTF-8", u["b"].get<std::string>(), "\xF0\x9F\x98\x80");

    check(json::parse("{\"a\":\"\\ud83d\"}", false).isDiscarded(), "孤立高位代理判坏数据", "");
    check(json::parse("{\"a\":\"\\u12\"}", false).isDiscarded(), "\\u 位数不够判坏数据", "");
}

// 4) 数字：整值按整数打印，小数走 %.10g
void testNumbers() {
    std::printf("\n[4] 数字\n");
    json j;
    j["i"] = 42;
    j["neg"] = -7;
    j["f"] = 0.5;
    const std::string text = j.dump();
    check(text.find("\"i\":42") != std::string::npos, "整数不带小数点", text);
    check(text.find("\"neg\":-7") != std::string::npos, "负数", "");
    check(text.find("\"f\":0.5") != std::string::npos, "小数", "");

    const json back = json::parse("{\"i\":42,\"f\":0.5,\"e\":1e3}", false);
    check(back["i"].get<int>() == 42, "整数回读", "");
    check(back["f"].get<double>() == 0.5, "小数回读", "");
    check(back["e"].get<int>() == 1000, "指数记法回读", "");
}

// 5) 坏数据一律 discarded，不崩不抛
void testBadInput() {
    std::printf("\n[5] 坏数据\n");
    const char* bad[] = {
        "",
        "   ",
        "{",
        "{\"a\":}",
        "[1,2",
        "{\"a\":1}trailing",
        "{\"a\" 1}",
        "[1,,2]",
        "nul",
        "{'a':1}",
        "{\"a\":1,}",
    };
    for (const char* b : bad) {
        const json j = json::parse(b, false);
        check(j.isDiscarded(), "坏数据被拒", std::string("\"") + b + "\"");
    }
    check(json::parse("null", false).isNull(), "null 合法", "");
    check(json::parse("[]", false).size() == 0, "空数组合法", "");
    check(json::parse("{}", false).size() == 0, "空对象合法", "");
}

// 6) 深度上限：手写文件里 100 层嵌套不能把栈打穿
void testDepthGuard() {
    std::printf("\n[6] 深度上限\n");
    std::string deep;
    for (int i = 0; i < 200; ++i) deep += "[";
    for (int i = 0; i < 200; ++i) deep += "]";
    check(json::parse(deep, false).isDiscarded(), "超深嵌套被拒（不递归爆栈）", "");
    check(!json::parse("[[[1]]]", false).isDiscarded(), "浅嵌套正常", "");
}

// 7) 越界/缺 key 取到 null，不崩
void testMissingKey() {
    std::printf("\n[7] 缺 key / 越界\n");
    const json j = json::parse("{\"a\":[1,2]}", false);
    check(j["nope"].isNull(), "缺 key 返回 null", "");
    check(j["a"][9].isNull(), "数组越界返回 null", "");
    check(j["a"].get<int>() == 0 && j["nope"].get<std::string>().empty(), "类型不符给默认值", "");
    check(j.contains("a") && !j.contains("nope"), "contains", "");
    check(j["a"].isArray() && !j["a"].isObject(), "类型判定", "");
}

// 8) 遍历：range-for 走数组
void testIterate() {
    std::printf("\n[8] 数组遍历\n");
    const json j = json::parse("{\"ids\":[\"a\",\"b\",\"c\"]}", false);
    std::string joined;
    for (const json& v : j["ids"]) joined += v.get<std::string>();
    expectStr("range-for 顺序正确", joined, "abc");

    const json empty;
    int n = 0;
    for (const json& v : empty) { (void)v; ++n; }
    check(n == 0, "非数组静默空循环", "");
}

} // namespace

int main() {
    testRoundTrip();
    testStableOrder();
    testEscapes();
    testNumbers();
    testBadInput();
    testDepthGuard();
    testMissingKey();
    testIterate();
    std::printf("\nfails=%d\n", g_fails);
    return g_fails == 0 ? 0 : 1;
}