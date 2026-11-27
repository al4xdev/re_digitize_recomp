#include "strings.hpp"

#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace redigitize {
namespace {

std::string read_text_file(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot open strings file: " + path.string());
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) throw std::runtime_error("Cannot read strings file: " + path.string());
    return ss.str();
}

void append_utf8(std::string &out, std::uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonCursor {
public:
    explicit JsonCursor(std::string_view input) : input_(input) {}

    void skip_ws() {
        while (pos_ < input_.size()) {
            const char c = input_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    [[nodiscard]] bool eof() const { return pos_ >= input_.size(); }

    char peek() {
        skip_ws();
        if (pos_ >= input_.size()) throw std::runtime_error("Unexpected end of JSON");
        return input_[pos_];
    }

    void expect(char ch) {
        if (peek() != ch) {
            throw std::runtime_error(std::string("Expected '") + ch + "' in JSON");
        }
        ++pos_;
    }

    bool consume(char ch) {
        skip_ws();
        if (pos_ < input_.size() && input_[pos_] == ch) {
            ++pos_;
            return true;
        }
        return false;
    }

    std::string parse_string() {
        expect('"');
        std::string out;
        while (pos_ < input_.size()) {
            const char c = input_[pos_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20u) throw std::runtime_error("Unescaped control character in JSON");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= input_.size()) throw std::runtime_error("Unterminated escape in JSON");
            const char esc = input_[pos_++];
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
                std::uint32_t cp = parse_hex4();
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (pos_ + 2u <= input_.size() && input_[pos_] == '\\' && input_[pos_ + 1u] == 'u') {
                        pos_ += 2u;
                        const std::uint32_t low = parse_hex4();
                        if (low >= 0xDC00u && low <= 0xDFFFu) {
                            cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
                        }
                    }
                }
                append_utf8(out, cp);
                break;
            }
            default: throw std::runtime_error("Invalid escape sequence in JSON");
            }
        }
        throw std::runtime_error("Unterminated string in JSON");
    }

    std::optional<std::uint32_t> parse_optional_uint32() {
        const char c = peek();
        if (c == 'n') {
            expect_literal("null");
            return std::nullopt;
        }
        if (c == '-') throw std::runtime_error("Unexpected negative integer in JSON");
        if (!std::isdigit(static_cast<unsigned char>(c))) throw std::runtime_error("Expected integer or null in JSON");
        std::uint64_t val = 0u;
        while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
            val = val * 10u + static_cast<std::uint64_t>(input_[pos_++] - '0');
            if (val > 0xFFFFFFFFull) throw std::runtime_error("Integer overflow in JSON");
        }
        return static_cast<std::uint32_t>(val);
    }

    void skip_value() {
        const char c = peek();
        if (c == '"') {
            (void)parse_string();
        } else if (c == '{') {
            ++pos_;
            if (!consume('}')) {
                for (;;) {
                    (void)parse_string();
                    expect(':');
                    skip_value();
                    if (consume('}')) break;
                    expect(',');
                }
            }
        } else if (c == '[') {
            ++pos_;
            if (!consume(']')) {
                for (;;) {
                    skip_value();
                    if (consume(']')) break;
                    expect(',');
                }
            }
        } else if (c == 't') {
            expect_literal("true");
        } else if (c == 'f') {
            expect_literal("false");
        } else if (c == 'n') {
            expect_literal("null");
        } else if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            if (input_[pos_] == '-') ++pos_;
            if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_])))
                throw std::runtime_error("Invalid number in JSON");
            while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) ++pos_;
            if (pos_ < input_.size() && input_[pos_] == '.') {
                ++pos_;
                if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_])))
                    throw std::runtime_error("Invalid fraction in JSON");
                while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) ++pos_;
            }
            if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
                if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_])))
                    throw std::runtime_error("Invalid exponent in JSON");
                while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) ++pos_;
            }
        } else {
            throw std::runtime_error("Unexpected token in JSON");
        }
    }

private:
    std::uint32_t parse_hex4() {
        if (pos_ + 4u > input_.size()) throw std::runtime_error("Truncated unicode escape in JSON");
        std::uint32_t v = 0u;
        for (int i = 0; i < 4; ++i) {
            const char c = input_[pos_++];
            v <<= 4u;
            if (c >= '0' && c <= '9') v |= static_cast<std::uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<std::uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') v |= static_cast<std::uint32_t>(10 + c - 'A');
            else throw std::runtime_error("Invalid hex digit in unicode escape");
        }
        return v;
    }

    void expect_literal(std::string_view lit) {
        skip_ws();
        if (input_.substr(pos_, lit.size()) != lit)
            throw std::runtime_error("Expected '" + std::string(lit) + "' in JSON");
        pos_ += lit.size();
    }

    std::string_view input_;
    std::size_t pos_ = 0u;
};

StringEntry parse_entry(JsonCursor &cur) {
    StringEntry entry;
    if (cur.peek() == '"') {
        entry.text = cur.parse_string();
        return entry;
    }
    cur.expect('{');
    if (cur.consume('}')) return entry;
    for (;;) {
        const std::string field = cur.parse_string();
        cur.expect(':');
        if (field == "text") entry.text = cur.parse_string();
        else if (field == "speaker") entry.speaker = cur.parse_optional_uint32();
        else if (field == "voice") entry.voice = cur.parse_optional_uint32();
        else cur.skip_value();
        if (cur.consume('}')) break;
        cur.expect(',');
    }
    return entry;
}

} // namespace

void StringStore::set_fallback_chain(std::vector<std::string> languages) {
    fallback_chain_ = std::move(languages);
}

std::size_t StringStore::load_language_json(std::string_view lang, std::string_view json_text) {
    EntryMap &entries = languages_[std::string(lang)];
    entries.clear();
    JsonCursor cur(json_text);
    cur.expect('{');
    if (!cur.consume('}')) {
        for (;;) {
            std::string id = cur.parse_string();
            cur.expect(':');
            StringEntry entry = parse_entry(cur);
            entries.insert_or_assign(std::move(id), std::move(entry));
            if (cur.consume('}')) break;
            cur.expect(',');
        }
    }
    cur.skip_ws();
    if (!cur.eof()) throw std::runtime_error("Trailing content after JSON object");
    return entries.size();
}

std::size_t StringStore::load_language_file(std::string_view lang, const std::filesystem::path &path) {
    return load_language_json(lang, read_text_file(path));
}

void StringStore::add_alias(std::string readable_id, std::string archive_key) {
    archive_to_readable_.insert_or_assign(archive_key, readable_id);
    readable_to_archive_.insert_or_assign(std::move(readable_id), std::move(archive_key));
}

std::size_t StringStore::load_aliases_json(std::string_view json_text) {
    JsonCursor cur(json_text);
    cur.expect('{');
    std::size_t count = 0u;
    if (!cur.consume('}')) {
        for (;;) {
            std::string readable = cur.parse_string();
            cur.expect(':');
            std::string archive = cur.parse_string();
            add_alias(std::move(readable), std::move(archive));
            ++count;
            if (cur.consume('}')) break;
            cur.expect(',');
        }
    }
    cur.skip_ws();
    if (!cur.eof()) throw std::runtime_error("Trailing content after JSON object");
    return count;
}

std::size_t StringStore::load_aliases_file(const std::filesystem::path &path) {
    return load_aliases_json(read_text_file(path));
}

const StringEntry *StringStore::find_in_language(const EntryMap &entries, std::string_view id) const {
    if (const auto it = entries.find(id); it != entries.end() && !it->second.text.empty()) {
        return &it->second;
    }
    if (const auto alias = readable_to_archive_.find(id); alias != readable_to_archive_.end()) {
        if (const auto it = entries.find(alias->second); it != entries.end() && !it->second.text.empty()) {
            return &it->second;
        }
    }
    if (const auto alias = archive_to_readable_.find(id); alias != archive_to_readable_.end()) {
        if (const auto it = entries.find(alias->second); it != entries.end() && !it->second.text.empty()) {
            return &it->second;
        }
    }
    return nullptr;
}

std::optional<StringEntry> StringStore::lookup(std::string_view id) const {
    for (const std::string &lang : fallback_chain_) {
        const auto lang_it = languages_.find(lang);
        if (lang_it == languages_.end()) continue;
        if (const StringEntry *found = find_in_language(lang_it->second, id)) return *found;
    }
    return std::nullopt;
}

std::string_view StringStore::text(std::string_view id, std::string_view fallback) const {
    for (const std::string &lang : fallback_chain_) {
        const auto lang_it = languages_.find(lang);
        if (lang_it == languages_.end()) continue;
        if (const StringEntry *found = find_in_language(lang_it->second, id)) return found->text;
    }
    return fallback;
}

std::size_t StringStore::language_size(std::string_view lang) const {
    const auto it = languages_.find(lang);
    return it == languages_.end() ? 0u : it->second.size();
}

void StringStore::clear() {
    languages_.clear();
    readable_to_archive_.clear();
    archive_to_readable_.clear();
}

StringStore &strings() {
    static StringStore store;
    return store;
}

std::vector<std::string> parse_language_list(std::string_view spec) {
    std::vector<std::string> out;
    std::size_t start = 0u;
    while (start <= spec.size()) {
        const std::size_t sep = spec.find_first_of(",:", start);
        const std::size_t end = sep == std::string_view::npos ? spec.size() : sep;
        std::string_view token = spec.substr(start, end - start);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.front()))) token.remove_prefix(1u);
        while (!token.empty() && std::isspace(static_cast<unsigned char>(token.back()))) token.remove_suffix(1u);
        if (!token.empty()) out.emplace_back(token);
        if (sep == std::string_view::npos) break;
        start = sep + 1u;
    }
    return out;
}

} // namespace redigitize
