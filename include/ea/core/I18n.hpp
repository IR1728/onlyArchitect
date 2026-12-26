#pragma once

// Lightweight, zero-dependency JSON localization catalog for both CLI/core (no Qt) and GUI.
// Supports embedded defaults (resources/i18n/es.json, en.json) plus runtime JSON override files.

#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ea::i18n {

// Looks up `key` (dot-separated, e.g. "ribbon.tab.modeling") in the active language catalog.
// Falls back to "es", then `fallback`, then `key`.
const std::string& tr(std::string_view key, std::string_view fallback = {});

// Looks up `key` and replaces "{0}", "{1}", ... with the provided arguments.
std::string fmt(std::string_view key, std::initializer_list<std::string_view> args,
                std::string_view fallback = {});

// Switches the active language (e.g. "es", "en"). Returns false if the code is not registered.
bool set_language(std::string_view code);

// Currently active language code ("es" by default).
const std::string& language();

// Returns {code, displayName} pairs for all loaded language catalogs.
std::vector<std::pair<std::string, std::string>> available_languages();

// Parses and registers (or overrides keys in) a language catalog from JSON text.
bool load_json(std::string_view code, std::string_view jsonText);

// Scans `dirPath` for `*.json` files and loads/merges them by filename stem (e.g. "es.json" -> "es").
void load_override_directory(const std::string& dirPath);

} // namespace ea::i18n
