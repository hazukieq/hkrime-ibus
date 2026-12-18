// Desktop compatibility with the YAML files written by ibus-setup-rime.
// Engine schema compilation and dictionary data stay in the Core TOML path.
#include "hkrime_core_config.h"
#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <string>
#include <vector>

namespace {
std::vector<std::string> enabled;
YAML::Node prefs;

std::string path(const std::string& name) {
  return std::string(g_get_user_config_dir()) + "/ibus/hkrime/" + name;
}

YAML::Node load(const std::string& name) {
  const auto file = path(name);
  if (!g_file_test(file.c_str(), G_FILE_TEST_EXISTS)) return {};
  try {
    return YAML::LoadFile(file);
  } catch (const YAML::Exception&) {
    g_warning("Cannot parse input method preferences");
    return {};
  }
}

// Accept both slash keys and nested mappings, including YAML flow style.
YAML::Node get(const YAML::Node& node, const std::string& key) {
  if (!node || !node.IsMap()) return YAML::Node(YAML::NodeType::Undefined);
  if (node[key].IsDefined()) return node[key];
  const auto slash = key.find('/');
  if (slash == std::string::npos) return YAML::Node(YAML::NodeType::Undefined);
  return get(node[key.substr(0, slash)], key.substr(slash + 1));
}

int tableBool(const YAML::Node& patch, const char* key, const char* fallback) {
  const auto value = get(patch, key);
  const auto option = value && value.IsScalar() ? value : get(patch, fallback);
  if (!option || !option.IsScalar()) return -1;
  bool b;
  return YAML::convert<bool>::decode(option, b) ? int(b) : -1;
}
}  // namespace

void hkrime_read_preferences(HkEngine* engine) try {
  prefs.reset(get(load("ibus_rime.custom.yaml"), "patch"));
  for (const char* key : {"color_scheme", "horizontal", "inline_preedit",
                          "preedit_style", "cursor_type"}) {
    const auto value = get(prefs, std::string("style/") + key);
    if (value && value.IsScalar()) hkrime_set_style(key, value.Scalar().c_str());
  }
  const auto patch = get(load("default.custom.yaml"), "patch");
  const int page = get(patch, "menu/page_size").as<int>(get(patch, "page_size").as<int>(5));
  g_hkrime_page_size = (page >= 3 && page <= 9) ? page : 5;
  auto list = get(patch, "schema_list");
  if (!list || !list.IsSequence()) list.reset(get(load("build/default.yaml"), "schema_list"));
  std::vector<std::string> installed;
  std::vector<std::string> native_installed;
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
  enabled.clear();
  if (list && list.IsSequence()) {
    for (const auto& item : list) {
      const auto id = get(item, "schema").as<std::string>("");
      if (std::find(installed.begin(), installed.end(), id) != installed.end() &&
          std::find(enabled.begin(), enabled.end(), id) == enabled.end())
        enabled.push_back(id);
    }
  } else {
    enabled = native_installed.empty() ? installed : native_installed;
  }
  auto id = get(load("user.yaml"), "var/previously_selected_schema").as<std::string>("");
  if (!hkrime_schema_enabled(id.c_str())) {
    id.clear();
    for (const auto& cand : enabled) {
      if (std::find(native_installed.begin(), native_installed.end(), cand) !=
          native_installed.end()) {
        id = cand;
        break;
      }
    }
    if (id.empty() && !enabled.empty()) id = enabled.front();
  }
  g_strlcpy(g_hkrime_default_schema, id.c_str(), sizeof(g_hkrime_default_schema));
} catch (const std::exception&) {
  g_warning("Cannot load desktop input settings");
}

gboolean hkrime_schema_enabled(const char* id) {
  return id && *id && std::find(enabled.begin(), enabled.end(), id) != enabled.end();
}

void hkrime_apply_preferences(HkSession* session, const char* id) try {
  const bool sentence = hk_session_supports_sentences(session);
  const auto prefix = std::string("hkrime/schemas/") + id + "/";
  const bool grammar = get(prefs, prefix + "grammar").as<bool>(
      get(prefs, "hkrime/grammar").as<bool>(true));
  const bool mandarin = get(prefs, prefix + "neural_mandarin").as<bool>(false);
  const uint32_t mask = HK_FLAG_GRAMMAR | HK_FLAG_NEURAL_MANDARIN | HK_FLAG_NEURAL_LEARNING;
  uint32_t flags = 0;
  if (sentence) {
    flags |= HK_FLAG_NEURAL_LEARNING;
    if (grammar) flags |= HK_FLAG_GRAMMAR;
    if (mandarin) flags |= HK_FLAG_NEURAL_MANDARIN;
  }
  hk_session_set_flags(session, mask, flags);
  if (!sentence) {
    const auto patch = get(load(std::string(id) + ".custom.yaml"), "patch");
    int length = get(patch, "table/max_code_length").as<int>(
        get(patch, "speller/max_code_length").as<int>(-1));
    hk_session_set_table_options(session, length,
        tableBool(patch, "table/auto_select", "speller/auto_select"),
        tableBool(patch, "table/enable_completion", "translator/enable_completion"));
  }
} catch (const std::exception&) {
  g_warning("Cannot apply input schema settings");
}

void hkrime_remember_schema(const char* id) try {
  g_strlcpy(g_hkrime_default_schema, id, sizeof(g_hkrime_default_schema));
  const auto file = path("user.yaml");
  YAML::Node doc;
  if (g_file_test(file.c_str(), G_FILE_TEST_EXISTS)) {
    doc = YAML::LoadFile(file);
    if (!doc.IsMap()) return;
  }
  doc["var"]["previously_selected_schema"] = id;
  const auto data = YAML::Dump(doc);
  if (!g_file_set_contents_full(file.c_str(), data.data(), data.size(),
                                G_FILE_SET_CONTENTS_CONSISTENT, 0600, nullptr))
    g_warning("Cannot save active schema");
} catch (const std::exception&) {
  g_warning("Cannot update user.yaml");
}
