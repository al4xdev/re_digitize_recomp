#include "strings.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void check(bool cond, const char *msg) {
    if (!cond) throw std::runtime_error(msg);
}

void run_unit_tests() {
    using namespace redigitize;

    StringStore store;
    store.set_fallback_chain(parse_language_list("pt-BR, en : ja"));
    check(store.fallback_chain().size() == 3u, "parse_language_list size");
    check(store.fallback_chain()[0] == "pt-BR" && store.fallback_chain()[1] == "en" &&
              store.fallback_chain()[2] == "ja",
          "parse_language_list values");

    const std::size_t ja_count = store.load_language_json(
        "ja",
        R"({
            "map/text/test.pack#0#10": {"text": "\u30c7\u30b8\u30e2\u30f3", "speaker": 3, "voice": 42},
            "map/text/test.pack#0#11": {"text": "line1\nline2\t\"q\"", "speaker": null, "voice": null},
            "emoji.test": "\ud83d\ude00"
        })");
    check(ja_count == 3u, "ja count");

    const std::size_t en_count = store.load_language_json(
        "en",
        R"({
            "map/text/test.pack#0#10": {"text": "Digimon", "speaker": 3, "voice": 42},
            "map/text/test.pack#0#11": {"text": "", "speaker": null, "voice": null}
        })");
    check(en_count == 2u, "en count");

    const std::size_t pt_count = store.load_language_json(
        "pt-BR",
        R"({
            "ui.confirm": "Confirmar"
        })");
    check(pt_count == 1u, "pt count");

    store.add_alias("ui.confirm", "Keep/LanguageKeep_jp.res#0#1");
    store.add_alias("dialog.digimon", "map/text/test.pack#0#10");

    // Direct readable ID hit in highest-priority language
    check(store.text("ui.confirm") == "Confirmar", "pt-BR readable hit");
    // Reverse lookup via archive key resolves to pt-BR readable entry
    check(store.text("Keep/LanguageKeep_jp.res#0#1") == "Confirmar", "archive->readable alias");
    // Readable alias resolves to en entry
    const auto en_entry = store.lookup("dialog.digimon");
    check(en_entry && en_entry->text == "Digimon" && en_entry->speaker == 3u && en_entry->voice == 42u,
          "readable->archive alias with metadata");
    // Empty text in en falls back to ja
    check(store.text("map/text/test.pack#0#11") == "line1\nline2\t\"q\"", "empty text fallback");
    // Surrogate pair UTF-8 decoding (U+1F600 = F0 9F 98 80)
    check(store.text("emoji.test") == "\xF0\x9F\x98\x80", "surrogate pair utf8");
    // Missing ID returns caller fallback
    check(store.text("missing.id", "fallback") == "fallback", "missing fallback");

    // Malformed JSON throws
    bool threw = false;
    try {
        store.load_language_json("bad", "{not json");
    } catch (const std::runtime_error &) {
        threw = true;
    }
    check(threw, "malformed json throws");

    std::cout << "redigitize_strings_tests: all passed\n";
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 3 && std::string(argv[1]) == "--load-dir") {
        const std::filesystem::path dir(argv[2]);
        redigitize::StringStore store;
        const auto t0 = std::chrono::steady_clock::now();
        const std::size_t en_n = store.load_language_file("en", dir / "en.json");
        const std::size_t ja_n = store.load_language_file("ja", dir / "ja.json");
        const auto ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        std::cout << "loaded en=" << en_n << " ja=" << ja_n << " in " << ms << " ms\n";
        return (en_n > 0u && ja_n > 0u) ? 0 : 1;
    }
    run_unit_tests();
    return 0;
}
