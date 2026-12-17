#pragma once
// Internal (not installed): locale-independent float <-> text helpers shared by
// the SQLite adapters and the legacy import. std::stof/strtod follow
// LC_NUMERIC, which the Qt GUI sets from the environment (setlocale(LC_ALL,
// "")), so under a comma-decimal locale they would silently truncate "-23.43"
// to -23. std::from_chars / std::to_chars never consult the locale.

#include <array>
#include <charconv>
#include <string>
#include <string_view>

namespace pb::detail {

inline bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// Parses one float, skipping surrounding whitespace (the Python JSON uses ", "
// separators). Returns false when no number could be read.
inline bool parseFloat(std::string_view s, float& out) {
    size_t b = 0;
    while (b < s.size() && isSpace(s[b])) ++b;
    if (b < s.size() && s[b] == '+') ++b;  // from_chars rejects a leading '+'
    const auto r = std::from_chars(s.data() + b, s.data() + s.size(), out);
    return r.ec == std::errc();
}

// Shortest representation that round-trips exactly.
inline void appendFloat(std::string& out, float v) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    out.append(buf, r.ptr);
}

// JSON-style array "[a,b,...]" -> 7 floats; missing/unparsable slots stay 0.
inline std::array<float, 7> parseFloatArray(std::string_view s) {
    std::array<float, 7> a{};
    const auto open  = s.find('[');
    const auto close = s.rfind(']');
    if (open == std::string_view::npos || close == std::string_view::npos || close <= open)
        return a;
    std::string_view inner = s.substr(open + 1, close - open - 1);
    for (size_t i = 0; i < a.size() && !inner.empty(); ++i) {
        const auto comma = inner.find(',');
        float v = 0.f;
        if (parseFloat(inner.substr(0, comma), v)) a[i] = v;
        if (comma == std::string_view::npos) break;
        inner.remove_prefix(comma + 1);
    }
    return a;
}

inline std::string floatArrayToText(const std::array<float, 7>& a) {
    std::string out = "[";
    for (size_t i = 0; i < a.size(); ++i) {
        if (i > 0) out += ',';
        appendFloat(out, a[i]);
    }
    out += ']';
    return out;
}

} // namespace pb::detail
