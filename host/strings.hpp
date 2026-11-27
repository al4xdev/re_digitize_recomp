#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace redigitize {

struct StringEntry {
    std::string text;
    std::optional<std::uint32_t> speaker;
    std::optional<std::uint32_t> voice;
};

struct TransparentStringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view sv) const noexcept { return std::hash<std::string_view>{}(sv); }
};

class StringStore {
public:
    void set_fallback_chain(std::vector<std::string> languages);
    [[nodiscard]] const std::vector<std::string> &fallback_chain() const { return fallback_chain_; }

    std::size_t load_language_json(std::string_view lang, std::string_view json_text);
    std::size_t load_language_file(std::string_view lang, const std::filesystem::path &path);

    void add_alias(std::string readable_id, std::string archive_key);
    std::size_t load_aliases_json(std::string_view json_text);
    std::size_t load_aliases_file(const std::filesystem::path &path);

    [[nodiscard]] std::optional<StringEntry> lookup(std::string_view id) const;
    [[nodiscard]] std::string_view text(std::string_view id, std::string_view fallback = {}) const;

    [[nodiscard]] std::size_t language_size(std::string_view lang) const;
    [[nodiscard]] std::size_t alias_count() const { return readable_to_archive_.size(); }
    void clear();

private:
    using EntryMap = std::unordered_map<std::string, StringEntry, TransparentStringHash, std::equal_to<>>;
    using LanguageMap = std::unordered_map<std::string, EntryMap, TransparentStringHash, std::equal_to<>>;
    using AliasMap = std::unordered_map<std::string, std::string, TransparentStringHash, std::equal_to<>>;

    [[nodiscard]] const StringEntry *find_in_language(const EntryMap &entries, std::string_view id) const;

    std::vector<std::string> fallback_chain_{"en", "ja"};
    LanguageMap languages_;
    AliasMap readable_to_archive_;
    AliasMap archive_to_readable_;
};

[[nodiscard]] StringStore &strings();
[[nodiscard]] std::vector<std::string> parse_language_list(std::string_view spec);

} // namespace redigitize
