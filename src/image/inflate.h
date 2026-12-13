// NakedUI - DEFLATE 解压（RFC 1951），供 PNG 的 IDAT 使用
//
// 这是"零第三方依赖"的必付成本：PNG 的像素数据是 zlib/deflate 压缩的，
// 不引 zlib 就得自己解。好在 DEFLATE 只有三件事：存块、固定哈夫曼、动态哈夫曼。
// 解码路径按 puff 的做法（canonical 码表 + 逐位读），几 MB 图片毫秒级。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace nui {
namespace zlib {

// 解 zlib 包装（2 字节头 + deflate 流）或裸 deflate 流。
// expectSize > 0 时预分配容量；返回 false 表示数据损坏。
bool inflate(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t expectSize = 0);
// 只解裸 deflate（跳过 zlib 头）—— PNG 用这个，头部已被 chunk 解析过
bool inflateRaw(const uint8_t* data, size_t size, std::vector<uint8_t>& out, size_t expectSize = 0);

} // namespace zlib
} // namespace nui