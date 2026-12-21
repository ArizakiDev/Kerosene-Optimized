// Kerosene - runtime internationalization.
// Written by xuanwoa (github.com/xuanwoa, pull request #15), 0.10.0. English from the data files and the format check
// at load added on merge.
//
// Locale files deliberately use stable hashes for source strings. This keeps the C++ call sites
// readable, lets English remain the fallback, and avoids putting translated text in game-facing
// identifiers such as model names, hashes and location IDs.
//
// English comes from the code and the data files themselves (vehicles.txt, locations.txt, weapons.txt...), never
// from en-US.ini: that file is the translators' list of keys and English texts, so a name changed in a data file
// shows at once instead of being hidden by an old copy. When another language loads, en-US.ini is read only to
// check its format strings: a translation whose %d / %s don't match the English (it would crash a printf) is
// dropped, and English shows in its place.
//
// More languages (0.11.0): one table of the languages Kerosene ships (kLanguages below), headings upper-cased the
// way the selected language does it (Turkish i -> I with a dot, accents and Cyrillic kept), after the language list
// of pull requests #80 (French, urattems), #73 (Brazilian Portuguese, Guilherme) and #51 (Turkish, akarakalp). Polish
// (0.12.1): An0th3r, pull request #141.
#include "kerosene.h"

#include <cctype>
#include <cstring>
#include <iterator>
#include <map>
#include <unordered_map>
#include <cstdlib>

namespace i18n {
namespace {
// The languages in the Language list, in its order: settings.ini code, and the name in the language itself (so
// anyone can find theirs whatever language the menu is in). A locale file is data/locales/<code>.ini.
struct Language {
    const char* code;
    const char* name;
    bool rtl = false;
};
constexpr Language kLanguages[] = {
    {"en-US", "English (US)"},
    {"zh-CN", "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87"},  // 简体中文
    {"ko-KR", "\xED\x95\x9C\xEA\xB5\xAD\xEC\x96\xB4"},              // 한국어: 0.14.2, bscyn (github.com/bscyn), pull request #360
    {"fr-FR", "Fran\xC3\xA7" "ais"},                                          // Français
    {"de-DE", "Deutsch"},
    {"it-IT", "Italiano"},  // 0.14.1: MarcoDo (github.com/MarcoDo), pull request #204
    {"pl-PL", "Polski"},  // 0.12.1: An0th3r (github.com/An0th3r), pull request #141
    {"es-MX", "Espa\xC3\xB1ol (Latinoam\xC3\xA9rica)"},                     // Español (Latinoamérica)
    {"pt-BR", "Portugu\xC3\xAAs (Brasil)"},                                   // Português (Brasil)
    {"ru-RU", "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9"},  // Русский
    {"tr-TR", "T\xC3\xBCrk\xC3\xA7" "e"},                                   // Türkçe
    {"fa-IR", "\xD9\x81\xD8\xA7\xD8\xB1\xD8\xB3\xDB\x8C", true},                     // Persian, right to left
};
std::string g_language = "en-US";
std::unordered_map<std::string, std::string> g_active;  // the selected language's name.* entries; empty for English
// The selected language's menu texts ("text.<FNV-1a of the English>" keys) by that hash itself: tr() runs for every label,
// description and footer on every frame, so it looks one up with a hash and no key string (no snprintf, no allocation).
std::unordered_map<uint64_t, std::string> g_texts;

// A right-to-left string (Persian, Arabic, Hebrew) needs its base direction set; the overlay draws with DirectWrite's
// default (left to right), so a trailing full stop would land on the wrong side. Wrapping the text in RIGHT-TO-LEFT
// MARKs puts everything between them in one right-to-left run: the punctuation goes to the left end, and Latin names
// and numbers inside the sentence keep their own order. Strings with no right-to-left letter are left alone (a
// "%d / %d" counter would be reordered otherwise).
bool hasRtlScript(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = c;
        size_t n = 1;
        if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = (c & 0x1F) << 6 | (static_cast<unsigned char>(s[i + 1]) & 0x3F);
            n = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = (c & 0x0F) << 12 | (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F);
            n = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = (c & 0x07) << 18 | (static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12 |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6 | (static_cast<unsigned char>(s[i + 3]) & 0x3F);
            n = 4;
        }
        if ((cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFF))
            return true;
        i += n;
    }
    return false;
}

uint64_t fnv1a(std::string_view s) {
    uint64_t h = 14695981039346656037ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::map<std::string, std::string> readLocale(const std::string& file) {
    std::map<std::string, std::string> out;
    const std::vector<std::string> lines = util::readLines(util::dataDir() + L"locales\\" + util::toWide(file));
    for (const std::string& raw : lines) {
        std::string line = raw;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string trimmed = util::trim(line);
        if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '[') continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = util::trim(line.substr(0, eq));
        if (key.empty()) continue;
        out[key] = line.substr(eq + 1);  // Preserve intentional leading spaces in format strings.
    }
    return out;
}

std::string lookup(const std::string& key, std::string_view fallback) {
    auto it = g_active.find(key);
    return it == g_active.end() ? std::string(fallback) : it->second;
}

// The printf conversions in a string, found the way tools/validate_locales.py finds them (so "100% is" is prose,
// not "% i"): %%, then flags -+#0, width, .precision, ll / l / z, and one of diuoxXfFeEgGcs.
std::vector<std::string> formatSpecs(const std::string& s) {
    auto conv = [](char c) { return c != 0 && std::strchr("diuoxXfFeEgGcs", c) != nullptr; };
    auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%') continue;
        if (i + 1 < s.size() && s[i + 1] == '%') {
            out.push_back("%%");
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < s.size() && s[j] != 0 && std::strchr("-+#0", s[j])) ++j;
        while (j < s.size() && digit(s[j])) ++j;
        if (j + 1 < s.size() && s[j] == '.' && digit(s[j + 1])) {
            j += 2;
            while (j < s.size() && digit(s[j])) ++j;
        }
        size_t k = j;
        if (s.compare(k, 2, "ll") == 0 && k + 2 < s.size() && conv(s[k + 2])) k += 2;
        else if (k + 1 < s.size() && (s[k] == 'l' || s[k] == 'z') && conv(s[k + 1])) ++k;
        if (k < s.size() && conv(s[k])) {
            out.push_back(s.substr(i, k + 1 - i));
            i = k;
        }
    }
    return out;
}

// A %n anywhere (printf would write through it): never accepted from a locale file.
bool hasPercentN(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '%') continue;
        if (i + 1 < s.size() && s[i + 1] == '%') { ++i; continue; }
        size_t j = i + 1;
        while (j < s.size() && s[j] != 0 && std::strchr("-+ #0123456789.*hlLzjtI", s[j])) ++j;
        if (j < s.size() && s[j] == 'n') return true;
    }
    return false;
}
}  // namespace

// Text as it must be drawn: wrapped in RIGHT-TO-LEFT MARKs when the selected language reads right to left and the
// string has right-to-left letters (see hasRtlScript). Drawing and measuring stay separate, so widths don't change.
std::string forDisplay(const std::string& s) {
    if (!isRtl() || s.empty() || !hasRtlScript(s)) return s;
    static const char kRlm[] = "\xE2\x80\x8F";
    if (s.compare(0, 3, kRlm) == 0) return s;
    return std::string(kRlm) + s + kRlm;
}

bool setLanguage(const std::string& requested) {
    const std::string selected = languageCode(languageIndex(requested));
    g_active.clear();
    g_texts.clear();
    if (selected != "en-US") {
        const std::map<std::string, std::string> english = readLocale("en-US.ini");
        int dropped = 0;
        for (const auto& p : readLocale(selected + ".ini")) {
            // Any text can reach a printf (util::fmt / notify translate their format): check every one with a %.
            if (p.second.find('%') != std::string::npos) {
                const auto en = english.find(p.first);
                const bool ok = !hasPercentN(p.second) &&
                                (en == english.end() ? formatSpecs(p.second).empty() : formatSpecs(en->second) == formatSpecs(p.second));
                if (!ok) {
                    if (++dropped <= 5) util::log("i18n: %s %s: its format doesn't match the English; English is shown", selected.c_str(), p.first.c_str());
                    continue;
                }
            }
            // "text.<16 hex digits>" keys go to the hash table tr() reads; the rest (name.*) stay keyed by string.
            if (p.first.size() == 21 && p.first.compare(0, 5, "text.") == 0) {
                char* end = nullptr;
                const uint64_t h = std::strtoull(p.first.c_str() + 5, &end, 16);
                if (end && *end == 0) { g_texts[h] = p.second; continue; }
            }
            g_active[p.first] = p.second;
        }
        util::log("i18n: %s loaded, %zu entries (%d dropped for a format mismatch)", selected.c_str(), g_active.size() + g_texts.size(), dropped);
    }
    g_language = selected;
    return selected == requested || requested.empty();
}

bool load() {
    util::Ini settings;
    settings.load(util::dataDir() + L"settings.ini");
    return setLanguage(settings.get("language", "en-US"));
}

const std::string& language() { return g_language; }

std::vector<std::string> languages() {
    std::vector<std::string> names;
    for (const Language& l : kLanguages) names.emplace_back(l.name);
    return names;
}

int languageIndex(std::string_view code) {
    for (int i = 0; i < int(std::size(kLanguages)); ++i)
        if (code == kLanguages[i].code) return i;
    return 0;
}

const char* languageCode(int index) {
    return index >= 0 && index < int(std::size(kLanguages)) ? kLanguages[index].code : kLanguages[0].code;
}

// The "s" of an English plural ("%d piece%s"): other languages get "", and write the word in a form that suits any
// count ("pièce(s)", "Teil(e)"), since their plurals aren't an added "s".
const char* plural(long long n) { return g_language == "en-US" && n != 1 ? "s" : ""; }

// A page title in capitals, the way the selected language writes them: Windows' linguistic casing for that locale
// (French and German accents, Cyrillic, Turkish i -> \xC4\xB0), ASCII only for English and Chinese.
std::string heading(std::string_view source) {
    std::string title = tr(source);
#ifdef _WIN32
    if (g_language != "en-US" && g_language != "zh-CN" && !title.empty()) {
        const std::wstring wide = util::toWide(title);
        const std::wstring locale = util::toWide(g_language);
        const DWORD how = LCMAP_UPPERCASE | LCMAP_LINGUISTIC_CASING;
        const int n = LCMapStringEx(locale.c_str(), how, wide.data(), int(wide.size()), nullptr, 0, nullptr, nullptr, 0);
        if (n > 0) {
            std::wstring up(size_t(n), L'\0');
            if (LCMapStringEx(locale.c_str(), how, wide.data(), int(wide.size()), up.data(), n, nullptr, nullptr, 0) > 0)
                return util::toUtf8(up);
        }
    }
#endif
    return util::upper(title);
}

bool isRtl() {
    for (int i = 0; i < int(std::size(kLanguages)); ++i)
        if (g_language == kLanguages[i].code) return kLanguages[i].rtl;
    return false;
}

std::string tr(std::string_view source) {
    if (source.empty()) return {};
    // English (no entries loaded): nothing to look up. This runs for every label, description and footer the menu
    // draws each frame, so skipping the hash, the key string and the map search is a saving on every one of them.
    if (g_texts.empty()) return std::string(source);
    const auto it = g_texts.find(fnv1a(source));
    return it == g_texts.end() ? std::string(source) : it->second;
}

std::string name(const char* domain, std::string_view id, std::string_view fallback) {
    std::string key = "name.";
    key += domain ? domain : "text";
    key += ".";
    key.append(id.data(), id.size());
    return lookup(key, fallback);
}

std::string nameHash(const char* domain, uint32_t id, std::string_view fallback) {
    char b[16];
    snprintf(b, sizeof(b), "0X%08X", id);
    return name(domain, b, fallback);
}
}  // namespace i18n
