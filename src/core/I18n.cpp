#include "ea/core/I18n.hpp"
#include "EmbeddedI18n.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <unordered_map>

namespace ea::i18n {

namespace {

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonFlattener {
public:
    explicit JsonFlattener(std::string_view src) : m_src(src) {}

    bool parse(std::unordered_map<std::string, std::string>& out) {
        skip_ws();
        return parse_object(out, "");
    }

private:
    void skip_ws() {
        while (m_pos < m_src.size()) {
            const unsigned char c = static_cast<unsigned char>(m_src[m_pos]);
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++m_pos;
            } else {
                break;
            }
        }
    }

    int hex_digit(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    }

    bool parse_hex4(uint32_t& val) {
        if (m_pos + 4 > m_src.size()) return false;
        val = 0;
        for (int i = 0; i < 4; ++i) {
            const int d = hex_digit(m_src[m_pos + static_cast<size_t>(i)]);
            if (d < 0) return false;
            val = (val << 4) | static_cast<uint32_t>(d);
        }
        m_pos += 4;
        return true;
    }

    bool parse_string(std::string& out) {
        skip_ws();
        if (m_pos >= m_src.size() || m_src[m_pos] != '"') return false;
        ++m_pos;
        out.clear();
        while (m_pos < m_src.size()) {
            const char c = m_src[m_pos++];
            if (c == '"') return true;
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (m_pos >= m_src.size()) return false;
            const char esc = m_src[m_pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!parse_hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && m_pos + 2 <= m_src.size() &&
                        m_src[m_pos] == '\\' && m_src[m_pos + 1] == 'u') {
                        m_pos += 2;
                        uint32_t low = 0;
                        if (!parse_hex4(low) || low < 0xDC00 || low > 0xDFFF) return false;
                        cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                    }
                    append_utf8(out, cp);
                    break;
                }
                default:
                    out.push_back(esc);
                    break;
            }
        }
        return false;
    }

    bool parse_object(std::unordered_map<std::string, std::string>& out, const std::string& prefix) {
        skip_ws();
        if (m_pos >= m_src.size() || m_src[m_pos] != '{') return false;
        ++m_pos;
        skip_ws();
        if (m_pos < m_src.size() && m_src[m_pos] == '}') {
            ++m_pos;
            return true;
        }
        std::string key;
        std::string value;
        while (m_pos < m_src.size()) {
            if (!parse_string(key)) return false;
            skip_ws();
            if (m_pos >= m_src.size() || m_src[m_pos] != ':') return false;
            ++m_pos;
            skip_ws();
            if (m_pos >= m_src.size()) return false;
            const std::string fullKey = prefix.empty() ? key : (prefix + "." + key);
            if (m_src[m_pos] == '{') {
                if (!parse_object(out, fullKey)) return false;
            } else if (m_src[m_pos] == '"') {
                if (!parse_string(value)) return false;
                out[fullKey] = value;
            } else {
                // Ignore non-string/non-object scalars gracefully (advance to ',' or '}')
                while (m_pos < m_src.size() && m_src[m_pos] != ',' && m_src[m_pos] != '}') ++m_pos;
            }
            skip_ws();
            if (m_pos >= m_src.size()) return false;
            if (m_src[m_pos] == '}') {
                ++m_pos;
                return true;
            }
            if (m_src[m_pos] != ',') return false;
            ++m_pos;
            skip_ws();
        }
        return false;
    }

    std::string_view m_src;
    size_t m_pos{0};
};

struct Registry {
    std::string active{"es"};
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> catalogs;
    std::vector<std::string> order;
    std::unordered_map<std::string, std::string> fallbackCache;

    Registry() {
        load("es", std::string_view(reinterpret_cast<const char*>(detail::kEmbeddedEsJson), detail::kEmbeddedEsJsonSize));
        load("en", std::string_view(reinterpret_cast<const char*>(detail::kEmbeddedEnJson), detail::kEmbeddedEnJsonSize));
    }

    bool load(std::string_view code, std::string_view jsonText) {
        if (code.empty()) return false;
        std::unordered_map<std::string, std::string> parsed;
        if (!JsonFlattener(jsonText).parse(parsed)) return false;
        const std::string key(code);
        if (!catalogs.count(key)) order.push_back(key);
        auto& dst = catalogs[key];
        for (auto& [k, v] : parsed) dst[k] = std::move(v);
        return true;
    }
};

Registry& registry() {
    static Registry reg;
    return reg;
}

} // namespace

const std::string& tr(std::string_view key, std::string_view fallback) {
    auto& reg = registry();
    static thread_local std::string keyBuf;
    keyBuf.assign(key.data(), key.size());

    if (auto catIt = reg.catalogs.find(reg.active); catIt != reg.catalogs.end()) {
        if (auto it = catIt->second.find(keyBuf); it != catIt->second.end()) return it->second;
    }
    if (reg.active != "es") {
        if (auto catIt = reg.catalogs.find("es"); catIt != reg.catalogs.end()) {
            if (auto it = catIt->second.find(keyBuf); it != catIt->second.end()) return it->second;
        }
    }
    auto [it, inserted] = reg.fallbackCache.try_emplace(keyBuf);
    if (inserted || !fallback.empty()) {
        if (!fallback.empty()) it->second.assign(fallback.data(), fallback.size());
        else it->second = keyBuf;
    }
    return it->second;
}

std::string fmt(std::string_view key, std::initializer_list<std::string_view> args,
                std::string_view fallback) {
    std::string text = tr(key, fallback);
    size_t idx = 0;
    for (std::string_view arg : args) {
        const std::string token = "{" + std::to_string(idx++) + "}";
        size_t pos = 0;
        while ((pos = text.find(token, pos)) != std::string::npos) {
            text.replace(pos, token.size(), arg.data(), arg.size());
            pos += arg.size();
        }
    }
    return text;
}

bool set_language(std::string_view code) {
    auto& reg = registry();
    const std::string c(code);
    if (!reg.catalogs.count(c)) return false;
    reg.active = c;
    return true;
}

const std::string& language() {
    return registry().active;
}

std::vector<std::pair<std::string, std::string>> available_languages() {
    auto& reg = registry();
    std::vector<std::pair<std::string, std::string>> out;
    out.reserve(reg.order.size());
    for (const auto& code : reg.order) {
        std::string name = code;
        if (auto catIt = reg.catalogs.find(code); catIt != reg.catalogs.end()) {
            if (auto nIt = catIt->second.find("meta.name"); nIt != catIt->second.end()) {
                name = nIt->second;
            }
        }
        out.emplace_back(code, std::move(name));
    }
    return out;
}

bool load_json(std::string_view code, std::string_view jsonText) {
    return registry().load(code, jsonText);
}

void load_override_directory(const std::string& dirPath) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (dirPath.empty() || !fs::exists(dirPath, ec) || !fs::is_directory(dirPath, ec)) return;

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dirPath, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const auto& p : files) {
        std::ifstream in(p, std::ios::binary);
        if (!in) continue;
        std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        load_json(p.stem().string(), content);
    }
}

} // namespace ea::i18n
