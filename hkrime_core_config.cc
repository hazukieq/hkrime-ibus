// Pure-TOML desktop configuration for hkrime-ibus (zero yaml-cpp dependency).
// Reads ~/.config/ibus/hkrime/config.toml and state.toml via bundled toml.hpp.
#include "hkrime_core_config.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace {

std::vector<std::string> g_enabled;
toml::table g_config;

std::string ConfigPath(const char* name) {
  return std::string(g_get_user_config_dir()) + "/ibus/hkrime/" + name;
}

toml::table LoadToml(const char* name) {
  const std::string file = ConfigPath(name);
  if (!g_file_test(file.c_str(), G_FILE_TEST_EXISTS)) return {};
  toml::parse_result res = toml::parse_file(file);
  if (!res) {
    g_warning("Cannot parse %s: %.*s", name,
              static_cast<int>(res.error().description().size()),
              res.error().description().data());
    return {};
  }
  return std::move(res.table());
}

const toml::table* GetSubTable(const toml::table& root, const char* key) {
  return root[key].as_table();
}

const toml::table* GetSchemaTable(const toml::table& root, const char* id) {
  if (!id || !*id) return nullptr;
  const toml::table* schemas = GetSubTable(root, "schemas");
  return schemas ? (*schemas)[id].as_table() : nullptr;
}

std::optional<bool> GetBool(const toml::table* tbl, const char* key) {
  if (!tbl) return std::nullopt;
  return (*tbl)[key].value<bool>();
}

std::optional<int64_t> GetInt(const toml::table* tbl, const char* key) {
  if (!tbl) return std::nullopt;
  return (*tbl)[key].value<int64_t>();
}

std::optional<std::string> GetString(const toml::table* tbl, const char* key) {
  if (!tbl) return std::nullopt;
  return (*tbl)[key].value<std::string>();
}

int OptionalTriState(std::optional<bool> v) {
  if (!v.has_value()) return -1;
  return *v ? 1 : 0;
}

std::string EscapeTomlString(const char* s) {
  std::string out;
  if (!s) return out;
  for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p; ++p) {
    if (*p == '\\') out += "\\\\";
    else if (*p == '"') out += "\\\"";
    else if (*p == '\n') out += "\\n";
    else if (*p == '\r') out += "\\r";
    else if (*p == '\t') out += "\\t";
    else if (*p >= 0x20) out.push_back(static_cast<char>(*p));
  }
  return out;
}

}  // namespace

void hkrime_read_preferences(HkEngine* engine) {
  g_config = LoadToml("config.toml");

  if (const toml::table* style = GetSubTable(g_config, "style")) {
    if (auto v = GetString(style, "color_scheme")) {
      hkrime_set_style("color_scheme", v->c_str());
    }
    if (auto v = GetBool(style, "horizontal")) {
      hkrime_set_style("horizontal", *v ? "true" : "false");
    }
    if (auto v = GetBool(style, "inline_preedit")) {
      hkrime_set_style("inline_preedit", *v ? "true" : "false");
    }
    if (auto v = GetBool(style, "show_comment")) {
      hkrime_set_style("show_comment", *v ? "true" : "false");
    }
    if (auto v = GetString(style, "preedit_style")) {
      hkrime_set_style("preedit_style", v->c_str());
    }
    if (auto v = GetString(style, "cursor_type")) {
      hkrime_set_style("cursor_type", v->c_str());
    }
  }

  const toml::table* menu = GetSubTable(g_config, "menu");
  const int64_t page = GetInt(menu, "page_size").value_or(5);
  g_hkrime_page_size = (page >= 3 && page <= 9) ? static_cast<guint>(page) : 5;

  std::vector<std::string> installed;
  std::vector<std::string> native_installed;
  if (engine) {
    for (uint32_t i = 0; i < hk_engine_schema_count(engine); ++i) {
      const char* sid = hk_engine_schema_id(engine, i);
      if (!sid || !*sid) continue;
      const HkDesktopSupport support = hk_engine_schema_desktop_support(engine, i);
      if (support == HK_DESKTOP_UNSUPPORTED) {
        g_message("Skipping desktop-unsupported non-26-key schema: %s", sid);
        continue;
      }
      installed.emplace_back(sid);
      if (support == HK_DESKTOP_NATIVE) native_installed.emplace_back(sid);
    }
  }

  g_enabled.clear();
  if (menu) {
    if (const toml::array* list = (*menu)["schemas"].as_array()) {
      for (const auto& elem : *list) {
        auto sid = elem.value<std::string>();
        if (!sid || sid->empty()) continue;
        if (std::find(installed.begin(), installed.end(), *sid) != installed.end() &&
            std::find(g_enabled.begin(), g_enabled.end(), *sid) == g_enabled.end()) {
          g_enabled.push_back(*sid);
        }
      }
    }
  }
  if (g_enabled.empty()) {
    g_enabled = native_installed.empty() ? installed : native_installed;
  }

  const toml::table state = LoadToml("state.toml");
  std::string active = GetString(&state, "previously_selected_schema").value_or("");
  if (!hkrime_schema_enabled(active.c_str())) {
    active.clear();
    for (const auto& cand : g_enabled) {
      if (std::find(native_installed.begin(), native_installed.end(), cand) !=
          native_installed.end()) {
        active = cand;
        break;
      }
    }
    if (active.empty() && !g_enabled.empty()) active = g_enabled.front();
  }
  g_strlcpy(g_hkrime_default_schema, active.c_str(), sizeof(g_hkrime_default_schema));
}

gboolean hkrime_schema_enabled(const char* id) {
  return id && *id &&
         std::find(g_enabled.begin(), g_enabled.end(), id) != g_enabled.end();
}

guint hkrime_enabled_schema_count(void) {
  return static_cast<guint>(g_enabled.size());
}

const char* hkrime_enabled_schema_id(guint index) {
  return index < g_enabled.size() ? g_enabled[index].c_str() : nullptr;
}

void hkrime_apply_preferences(HkSession* session, const char* id) {
  if (!session) return;
  const bool sentence = hk_session_supports_sentences(session);
  const toml::table* hk = GetSubTable(g_config, "hkrime");
  const toml::table* per_schema = GetSchemaTable(g_config, id);

  const bool global_grammar = GetBool(hk, "grammar").value_or(true);
  const bool grammar = GetBool(per_schema, "grammar").value_or(global_grammar);
  const bool neural_lm = GetBool(hk, "neural_lm").value_or(true);
  const bool traditional = GetBool(hk, "traditional").value_or(false);
  const bool emoji = GetBool(hk, "emoji").value_or(true);
  const bool kaomoji = GetBool(hk, "ywz").value_or(true);
  const bool custom_phrase = GetBool(hk, "custom_phrase").value_or(true);

  const uint32_t mask = HK_FLAG_GRAMMAR | HK_FLAG_NEURAL_LM | HK_FLAG_NEURAL_MANDARIN |
                        HK_FLAG_NEURAL_LEARNING | HK_FLAG_PERSONAL_CORPUS |
                        HK_FLAG_TRADITIONAL | HK_FLAG_EMOJI | HK_FLAG_KAOMOJI |
                        HK_FLAG_CUSTOM_PHRASE;
  uint32_t flags = 0;
  if (traditional) flags |= HK_FLAG_TRADITIONAL;
  if (emoji) flags |= HK_FLAG_EMOJI;
  if (kaomoji) flags |= HK_FLAG_KAOMOJI;
  if (custom_phrase) flags |= HK_FLAG_CUSTOM_PHRASE;
  if (sentence) {
    if (grammar) flags |= HK_FLAG_GRAMMAR;
    if (neural_lm) {
      flags |= HK_FLAG_NEURAL_LM | HK_FLAG_NEURAL_LEARNING | HK_FLAG_PERSONAL_CORPUS;
    }
  }
  hk_session_set_flags(session, mask, flags);

  // Sync optional fuzzy phonology & common typo correction rules (parity with Android).
  if (sentence) {
    std::string fuzzy;
    auto add_rule = [&](const char* r) {
      if (!fuzzy.empty()) fuzzy.push_back(';');
      fuzzy.append(r);
    };
    if (GetBool(hk, "fuzzy_mn").value_or(false)) add_rule("@m=n");
    if (GetBool(hk, "fuzzy_pt").value_or(false)) add_rule("@p=t");
    if (GetBool(hk, "fuzzy_nng").value_or(false)) add_rule("@n=ng");
    if (GetBool(hk, "typo_corrections").value_or(false)) {
      add_rule("@gn>ng");
      add_rule("@na>an");
      add_rule("@ma>am");
      add_rule("@ni>in");
      add_rule("@mi>im");
      add_rule("~ht>th");
    }
    hk_session_set_fuzzy_rules(session, fuzzy.c_str());
  }

  if (!sentence && per_schema) {
    const int64_t len = GetInt(per_schema, "max_code_length").value_or(-1);
    const int auto_sel = OptionalTriState(GetBool(per_schema, "auto_select"));
    auto comp = GetBool(per_schema, "completion");
    if (!comp.has_value()) comp = GetBool(per_schema, "enable_completion");
    hk_session_set_table_options(session, static_cast<int>(len), auto_sel,
                                 OptionalTriState(comp));
  }
}

void hkrime_remember_schema(const char* id) {
  if (!id || !*id) return;
  g_strlcpy(g_hkrime_default_schema, id, sizeof(g_hkrime_default_schema));
  const std::string file = ConfigPath("state.toml");
  const std::string data =
      "previously_selected_schema = \"" + EscapeTomlString(id) + "\"\n";
  if (!g_file_set_contents_full(file.c_str(), data.data(),
                                static_cast<gssize>(data.size()),
                                G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr)) {
    g_warning("Cannot save state.toml");
  }
}
