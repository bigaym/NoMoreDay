#pragma once

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

#include <spdlog/fmt/fmt.h>

namespace NoMoreDay::utils {

// 按 UTF-8 字符边界截断到不超过 maxBytes，避免截出半个多字节字符。
inline size_t Utf8SafePrefixLength(std::string_view text,
                                   size_t maxBytes) noexcept {
  size_t length = (std::min)(text.size(), maxBytes);
  if (length >= text.size()) {
    return length;
  }
  while (length > 0 &&
         (static_cast<unsigned char>(text[length]) & 0xC0u) == 0x80u) {
    --length;
  }
  return length;
}

// 统一固定文本缓冲拷贝入口：保证 NUL 结尾且不截断 UTF-8 多字节字符。
inline void Utf8SafeCopy(char *buffer, size_t bufferSize,
                         std::string_view text) noexcept {
  if (buffer == nullptr || bufferSize == 0) {
    return;
  }
  const size_t length = Utf8SafePrefixLength(text, bufferSize - 1);
  if (length > 0) {
    text.copy(buffer, length);
  }
  buffer[length] = '\0';
}

// 截断发生在多字节字符中间时，回退到该字符起始位置以保证完整编码。
inline void TrimIncompleteTrailingUtf8(char *buffer, size_t written) noexcept {
  size_t trimTo = written;
  size_t pos = written;
  while (pos > 0) {
    const unsigned char byte = static_cast<unsigned char>(buffer[pos - 1]);
    if ((byte & 0xC0u) == 0x80u) {
      --pos;
      continue;
    }
    const size_t expected = byte < 0x80u   ? 1
                            : byte >= 0xF0u ? 4
                            : byte >= 0xE0u ? 3
                                            : 2;
    const size_t start = pos - 1;
    if (start + expected > written) {
      trimTo = start;
    }
    break;
  }
  buffer[trimTo] = '\0';
}

template <size_t N, typename... Args>
void FormatToBuffer(char (&buffer)[N], fmt::format_string<Args...> format,
                    Args &&...args) {
  static_assert(N > 0, "Format buffer must not be empty");
  const auto result =
      fmt::format_to_n(buffer, N - 1, format, std::forward<Args>(args)...);
  const size_t written = result.size < (N - 1) ? result.size : (N - 1);
  buffer[written] = '\0';
  if (result.size > (N - 1)) {
    TrimIncompleteTrailingUtf8(buffer, written);
  }
}

template <typename... Args>
void FormatToBuffer(char *buffer, size_t bufferSize,
                    fmt::format_string<Args...> format, Args &&...args) {
  if (buffer == nullptr || bufferSize == 0) {
    return;
  }
  const auto result = fmt::format_to_n(buffer, bufferSize - 1, format,
                                       std::forward<Args>(args)...);
  const size_t written =
      result.size < (bufferSize - 1) ? result.size : (bufferSize - 1);
  buffer[written] = '\0';
  if (result.size > (bufferSize - 1)) {
    TrimIncompleteTrailingUtf8(buffer, written);
  }
}

} // namespace NoMoreDay::utils
