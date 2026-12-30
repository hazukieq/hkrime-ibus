// Canonical TOML desktop configuration for hkrime-ibus
// Strictly aligned with docs/peripheral-mode-spec.md (zero Rime legacy keys).
#include "hkrime_core_config.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#define TOML_EXCEPTIONS 0
#include "toml.hpp"

namespace {

std::vector<std::string> g_enabled;
toml::table g_config;

static std::string g_resolved_user_dir;

extern "C" const char* hkrime_user_data_dir(void) {
  if (!g_resolved_user_dir.empty()) return g_resolved_user_dir.c_str();
  const std::string cfg_root = g_get_user_config_dir();
  const std::string ptr_file = cfg_root + "/ibus/hkrime-dir.conf";
  gchar* contents = nullptr;
  gsize len = 0;
  if (g_file_get_contents(ptr_file.c_str(), &contents, &len, nullptr) && contents) {
    std::string custom(contents, len);
    g_free(contents);
    while (!custom.empty() &&
           (custom.back() == '\n' || custom.back() == '\r' || custom.back() == ' ')) {
      custom.pop_back();
    }
    if (!custom.empty() && custom[0] == '/') {
      g_resolved_user_dir = custom;
      return g_resolved_user_dir.c_str();
    }
  }
  g_resolved_user_dir = cfg_root + "/ibus/hkrime";
  return g_resolved_user_dir.c_str();
}

std::string ConfigPath(const char* name) {
  return std::string(hkrime_user_data_dir()) + "/" + name;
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

const toml::table* GetSchemaOverrideTable(const toml::table& root, const char* id) {
  if (!id || !*id) return nullptr;
  const toml::table* schemas = GetSubTable(root, "schemas");
  const toml::table* overrides = schemas ? (*schemas)["overrides"].as_table() : nullptr;
  return overrides ? (*overrides)[id].as_table() : nullptr;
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

void SaveConfigTable() {
  const std::string dir = hkrime_user_data_dir();
  g_mkdir_with_parents(dir.c_str(), 0700);
  g_config.insert_or_assign("version", int64_t{1});
  std::ostringstream os;
  os << g_config << "\n";
  const std::string data = os.str();
  const std::string file = ConfigPath("config.toml");
  if (!g_file_set_contents_full(file.c_str(), data.data(),
                                static_cast<gssize>(data.size()),
                                G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr)) {
    g_warning("Cannot save config.toml");
  }
}

}  // namespace

extern "C" {

char g_hkrime_predict_mode[16] = "off";
HkrimeFooterPluginConfig g_hkrime_footer_plugin = {
    FALSE, "", "tab", 2500, FALSE,
};
}

void hkrime_read_preferences(HkEngine* engine) {
  g_config = LoadToml("config.toml");

  if (const toml::table* per = GetSubTable(g_config, "peripheral")) {
    if (auto v = GetString(per, "color_scheme")) {
      hkrime_set_style("color_scheme", v->c_str());
    }
    if (auto v = GetString(per, "color_mode")) {
      hkrime_set_style("color_mode", v->c_str());
    }
    if (auto v = GetBool(per, "horizontal")) {
      hkrime_set_style("horizontal", *v ? "true" : "false");
    }
    if (auto v = GetBool(per, "inline_preedit")) {
      hkrime_set_style("inline_preedit", *v ? "true" : "false");
    }
    if (auto v = GetString(per, "preedit_style")) {
      hkrime_set_style("preedit_style", v->c_str());
    }
    if (auto v = GetString(per, "comment_mode")) {
      hkrime_set_style("comment_mode", v->c_str());
    }
    if (auto v = GetBool(per, "quick_menu")) {
      hkrime_set_style("quick_menu", *v ? "true" : "false");
    }
    const int64_t page = GetInt(per, "page_size").value_or(5);
    g_hkrime_page_size = (page >= 3 && page <= 9) ? static_cast<guint>(page) : 5;
  } else {
    g_hkrime_page_size = 5;
  }
  if (const toml::table* inp = GetSubTable(g_config, "input")) {
    if (auto v = GetBool(inp, "quick_menu")) {
      hkrime_set_style("quick_menu", *v ? "true" : "false");
    }
  }
  if (const toml::table* syn = GetSubTable(g_config, "sync")) {
    if (auto v = GetString(syn, "dir")) {
      hkrime_set_style("sync_dir", v->c_str());
    }
    if (auto v = GetString(syn, "device_id")) {
      hkrime_set_style("device_id", v->c_str());
    }
  }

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
  if (const toml::table* schemas = GetSubTable(g_config, "schemas")) {
    if (const toml::array* list = (*schemas)["enabled"].as_array()) {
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
  std::string active = GetString(&state, "active_schema").value_or("");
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

  // RFC-0003: Footer async plugin configuration (`[footer_plugin]` + env overrides for testing)
  g_hkrime_footer_plugin = {FALSE, "", "tab", 2500, FALSE};
  std::string endpoint = "footer_helper";
  if (const toml::table* fp = GetSubTable(g_config, "footer_plugin")) {
    g_hkrime_footer_plugin.enabled = GetBool(fp, "enabled").value_or(false) ? TRUE : FALSE;
    if (auto ep = GetString(fp, "endpoint"); ep && !ep->empty()) endpoint = *ep;
    if (auto tk = GetString(fp, "trigger_key"); tk && !tk->empty()) {
      g_strlcpy(g_hkrime_footer_plugin.trigger_key, tk->c_str(),
                sizeof(g_hkrime_footer_plugin.trigger_key));
    }
    if (auto tmo = GetInt(fp, "timeout_ms")) {
      int64_t clamped = std::clamp<int64_t>(*tmo, 200, 10000);
      g_hkrime_footer_plugin.timeout_ms = static_cast<guint>(clamped);
    }
    g_hkrime_footer_plugin.allow_commit =
        GetBool(fp, "allow_commit").value_or(false) ? TRUE : FALSE;
  }
  if (const char* env_sock = g_getenv("HKRIME_FOOTER_PLUGIN_SOCK"); env_sock && *env_sock) {
    g_hkrime_footer_plugin.enabled = TRUE;
    endpoint = env_sock;
  }
  if (const char* env_commit = g_getenv("HKRIME_FOOTER_PLUGIN_ALLOW_COMMIT");
      env_commit && (!strcmp(env_commit, "1") || !strcmp(env_commit, "true"))) {
    g_hkrime_footer_plugin.allow_commit = TRUE;
  }
  if (!endpoint.empty()) {
    if (endpoint[0] == '/') {
      g_strlcpy(g_hkrime_footer_plugin.socket_path, endpoint.c_str(),
                sizeof(g_hkrime_footer_plugin.socket_path));
    } else {
      const char* rdir = g_get_user_runtime_dir();
      gchar* sp = g_build_filename(rdir ? rdir : "/tmp", "hkrime", "plugins",
                                   (endpoint + ".sock").c_str(), NULL);
      g_strlcpy(g_hkrime_footer_plugin.socket_path, sp,
                sizeof(g_hkrime_footer_plugin.socket_path));
      g_free(sp);
    }
  }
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
  const toml::table* inp = GetSubTable(g_config, "input");
  const toml::table* per_schema = GetSchemaOverrideTable(g_config, id);

  const bool global_grammar = GetBool(inp, "grammar").value_or(true);
  const bool grammar = GetBool(per_schema, "grammar").value_or(global_grammar);
  const bool neural_lm = GetBool(inp, "neural_lm").value_or(true);
  const bool traditional = GetBool(inp, "traditional").value_or(false);
  const bool emoji = GetBool(inp, "emoji").value_or(true);
  const bool kaomoji = GetBool(inp, "kaomoji").value_or(true);
  const bool custom_phrase = GetBool(inp, "custom_phrase").value_or(true);
  const bool english_mix = GetBool(inp, "english_mix").value_or(true);
  const bool legacy_predict = GetBool(inp, "predict").value_or(false);
  std::string predict_mode = GetString(inp, "predict_mode").value_or(legacy_predict ? "auto" : "off");
  if (predict_mode != "auto" && predict_mode != "tab" && predict_mode != "off") {
    predict_mode = "off";
  }
  g_strlcpy(g_hkrime_predict_mode, predict_mode.c_str(), sizeof(g_hkrime_predict_mode));
  const bool predict = (predict_mode == "auto");
  const bool auto_space = GetBool(per_schema, "auto_space")
      .value_or(GetBool(inp, "auto_space").value_or(true));
  const std::string tone_mode = GetString(per_schema, "tone_display_mode")
      .value_or(GetString(inp, "tone_display_mode").value_or(""));
  const std::string tone_trig = GetString(per_schema, "tone_trigger")
      .value_or(GetString(inp, "tone_trigger").value_or(""));
  const std::string gloss_mode = GetString(per_schema, "gloss_mode").value_or("both");
  const bool show_tone = (tone_mode != "off") && GetBool(inp, "show_tone").value_or(true);

  const uint32_t mask = HK_FLAG_GRAMMAR | HK_FLAG_NEURAL_LM | HK_FLAG_NEURAL_MANDARIN |
                        HK_FLAG_NEURAL_LEARNING | HK_FLAG_PERSONAL_CORPUS |
                        HK_FLAG_TRADITIONAL | HK_FLAG_EMOJI | HK_FLAG_KAOMOJI |
                        HK_FLAG_CUSTOM_PHRASE | HK_FLAG_ENGLISH_MIX | HK_FLAG_SHOW_TONE |
                        HK_FLAG_AUTO_SPACE | HK_FLAG_PREDICT;
  uint32_t flags = 0;
  if (traditional) flags |= HK_FLAG_TRADITIONAL;
  if (emoji) flags |= HK_FLAG_EMOJI;
  if (kaomoji) flags |= HK_FLAG_KAOMOJI;
  if (custom_phrase) flags |= HK_FLAG_CUSTOM_PHRASE;
  if (english_mix) flags |= HK_FLAG_ENGLISH_MIX;
  if (show_tone) flags |= HK_FLAG_SHOW_TONE;
  if (auto_space) flags |= HK_FLAG_AUTO_SPACE;
  if (predict) flags |= HK_FLAG_PREDICT;
  if (sentence) {
    if (grammar) flags |= HK_FLAG_GRAMMAR;
    if (neural_lm) {
      flags |= HK_FLAG_NEURAL_LM | HK_FLAG_NEURAL_LEARNING;
      if (GetBool(inp, "personal_corpus").value_or(false)) {
        flags |= HK_FLAG_PERSONAL_CORPUS;
      }
    }
  }
  hk_session_set_flags(session, mask, flags);

  hk_session_set_tone_display_mode(session, tone_mode.c_str());
  hk_session_set_gloss_mode(session, gloss_mode.c_str());

  char trig_ch = '\0';
  if (tone_trig == "tab" || tone_trig == "Tab") {
    trig_ch = '\t';
  } else if (tone_trig.size() == 1) {
    trig_ch = tone_trig[0];
  }
  hk_session_set_tone_trigger(session, trig_ch);

  if (sentence) {
    std::string fuzzy;
    auto add_rule = [&](const char* r) {
      if (!r || !*r) return;
      if (!fuzzy.empty()) fuzzy.push_back(';');
      fuzzy.append(r);
    };
    if (GetBool(per_schema, "fuzzy_mn").value_or(GetBool(inp, "fuzzy_mn").value_or(false))) {
      add_rule("@m=n");
    }
    if (GetBool(per_schema, "fuzzy_pt").value_or(GetBool(inp, "fuzzy_pt").value_or(false))) {
      add_rule("@p=t");
    }
    if (GetBool(per_schema, "fuzzy_nng").value_or(GetBool(inp, "fuzzy_nng").value_or(false))) {
      add_rule("@n=ng");
    }
    if (GetBool(per_schema, "typo_corrections")
            .value_or(GetBool(inp, "typo_corrections").value_or(false))) {
      add_rule("@gn>ng");
      add_rule("@na>an");
      add_rule("@ma>am");
      add_rule("@ni>in");
      add_rule("@mi>im");
      add_rule("~ht>th");
    }
    const std::string custom =
        GetString(per_schema, "custom_fuzzy_rules")
            .value_or(GetString(inp, "custom_fuzzy_rules").value_or(""));
    if (!custom.empty()) {
      add_rule(custom.c_str());
    }
    hk_session_set_fuzzy_rules(session, fuzzy.c_str());
  }

  if (!sentence && per_schema) {
    const int64_t len = GetInt(per_schema, "max_code_length").value_or(-1);
    const int auto_sel = OptionalTriState(GetBool(per_schema, "auto_select"));
    const int comp = OptionalTriState(GetBool(per_schema, "completion"));
    hk_session_set_table_options(session, static_cast<int>(len), auto_sel, comp);
  }
}

void hkrime_remember_schema(const char* id) {
  if (!id || !*id) return;
  g_strlcpy(g_hkrime_default_schema, id, sizeof(g_hkrime_default_schema));
  const std::string dir = hkrime_user_data_dir();
  g_mkdir_with_parents(dir.c_str(), 0700);
  const std::string file = ConfigPath("state.toml");
  const std::string data =
      "active_schema = \"" + EscapeTomlString(id) + "\"\n";
  if (!g_file_set_contents_full(file.c_str(), data.data(),
                                static_cast<gssize>(data.size()),
                                G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr)) {
    g_warning("Cannot save state.toml");
  }
}

void hkrime_save_peripheral_pref(const char* key, const char* value) {
  if (!key || !*key || !value) return;
  if (!g_config["peripheral"].is_table()) {
    g_config.insert_or_assign("peripheral", toml::table{});
  }
  toml::table* per = g_config["peripheral"].as_table();
  if (!per) return;
  if (!strcmp(key, "horizontal") || !strcmp(key, "inline_preedit")) {
    const bool b = (!strcmp(value, "true") || !strcmp(value, "1"));
    per->insert_or_assign(key, b);
  } else if (!strcmp(key, "page_size")) {
    const int64_t p = std::clamp<int64_t>(g_ascii_strtoll(value, nullptr, 10), 3, 9);
    per->insert_or_assign(key, p);
    g_hkrime_page_size = static_cast<guint>(p);
  } else {
    per->insert_or_assign(key, std::string(value));
  }
  hkrime_set_style(key, value);
  SaveConfigTable();
}

void hkrime_save_input_bool(const char* key, gboolean value) {
  if (!key || !*key) return;
  if (!g_config["input"].is_table()) {
    g_config.insert_or_assign("input", toml::table{});
  }
  if (toml::table* inp = g_config["input"].as_table()) {
    inp->insert_or_assign(key, value ? true : false);
  }
  SaveConfigTable();
}

void hkrime_save_input_str(const char* key, const char* value) {
  if (!key || !*key || !value) return;
  if (!g_config["input"].is_table()) {
    g_config.insert_or_assign("input", toml::table{});
  }
  if (toml::table* inp = g_config["input"].as_table()) {
    inp->insert_or_assign(key, std::string(value));
  }
  if (std::strcmp(key, "predict_mode") == 0) {
    g_strlcpy(g_hkrime_predict_mode, value, sizeof(g_hkrime_predict_mode));
  }
  SaveConfigTable();
}

void hkrime_set_schema_enabled(const char* id, gboolean enabled) {
  if (!id || !*id) return;
  const std::string sid(id);
  auto it = std::find(g_enabled.begin(), g_enabled.end(), sid);
  if (enabled) {
    if (it == g_enabled.end()) g_enabled.push_back(sid);
  } else {
    if (it != g_enabled.end() && g_enabled.size() > 1) {
      g_enabled.erase(it);
    } else {
      return;
    }
  }
  if (!g_config["schemas"].is_table()) {
    g_config.insert_or_assign("schemas", toml::table{});
  }
  if (toml::table* schemas = g_config["schemas"].as_table()) {
    toml::array arr;
    for (const auto& s : g_enabled) arr.push_back(s);
    schemas->insert_or_assign("enabled", std::move(arr));
  }
  SaveConfigTable();
}
