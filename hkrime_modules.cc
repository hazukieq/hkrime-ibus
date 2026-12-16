#include <rime_api.h>
#include <sys/stat.h>
#include <mutex>
#include <string>
#include "kenlm_grammar.h"
#include "neural_lm.h"
#include "neural_sentence_rescorer.h"

namespace {

std::mutex g_prefix_mu;
std::string g_prefix_utf8;
constexpr size_t kMaxPrefixBytes = 96;

void TrimPrefixToBudget(std::string* s) {
  if (!s || s->size() <= kMaxPrefixBytes) return;
  size_t cut = s->size() - kMaxPrefixBytes;
  while (cut < s->size() && (static_cast<unsigned char>((*s)[cut]) & 0xC0) == 0x80) {
    ++cut;
  }
  s->erase(0, cut);
}

bool ReadConfigBool(RimeApi* api, RimeConfig* cfg, bool has_cfg, const char* key, bool fallback) {
  if (!has_cfg) return fallback;
  Bool v = False;
  if (api->config_get_bool(cfg, key, &v)) {
    return v != False;
  }
  return fallback;
}

void SetOptionIfChanged(RimeApi* api, RimeSessionId sid, const char* opt, bool want) {
  if ((api->get_option(sid, opt) != False) != want) {
    api->set_option(sid, opt, want ? True : False);
  }
}

}  // namespace

extern "C" void hkrime_register_modules(const char* user_data_dir) {
  hkrime::InstallKenlmGrammarWrapper();
  hkrime::InstallNeuralSentenceRescorer();
  if (user_data_dir && user_data_dir[0] != '\0') {
    std::string model_path = std::string(user_data_dir) + "/models/hkrime_bilingual_lm.bin";
    struct stat st;
    if (stat(model_path.c_str(), &st) == 0) {
      hkrime::NeuralLmEngine::Instance().Load(model_path);
    }
  }
}

extern "C" void hkrime_apply_desktop_options(RimeApi* api, RimeSessionId session_id) {
  if (!api || !session_id) return;
  RimeConfig cfg = {0};
  const bool has_cfg = (api->config_open("ibus_rime", &cfg) != False);
  const bool emoji = ReadConfigBool(api, &cfg, has_cfg, "hkrime/emoji", true);
  const bool ywz = ReadConfigBool(api, &cfg, has_cfg, "hkrime/ywz", true);
  const bool custom_phrase = ReadConfigBool(api, &cfg, has_cfg, "hkrime/custom_phrase", true);
  const bool traditional = ReadConfigBool(api, &cfg, has_cfg, "hkrime/traditional", false);
  const bool grammar = ReadConfigBool(api, &cfg, has_cfg, "hkrime/grammar", true);
  if (has_cfg) {
    api->config_close(&cfg);
  }
  SetOptionIfChanged(api, session_id, "global_emoji", emoji);
  SetOptionIfChanged(api, session_id, "global_ywz", ywz);
  SetOptionIfChanged(api, session_id, "global_custom_phrase", custom_phrase);
  SetOptionIfChanged(api, session_id, "global_script_convert", traditional);
  SetOptionIfChanged(api, session_id, "hkrime_grammar_off", !grammar);
}

extern "C" void hkrime_on_commit(const char* schema_id, const char* committed_utf8) {
  if (!committed_utf8 || committed_utf8[0] == '\0') return;
  auto& lm = hkrime::NeuralLmEngine::Instance();
  if (!lm.IsLoaded()) return;

  std::string word(committed_utf8);
  std::string prefix_before;
  {
    std::lock_guard<std::mutex> lock(g_prefix_mu);
    prefix_before = g_prefix_utf8;
    g_prefix_utf8.append(word);
    TrimPrefixToBudget(&g_prefix_utf8);
  }

  const std::string sid = schema_id ? schema_id : "";
  const bool is_dialect = (sid.find("hakka") != std::string::npos);
  const int model_lang = is_dialect ? 1 : 0;
  const int memory_bucket = is_dialect ? 1 : 0;
  const int lang_param = (memory_bucket << 8) | model_lang;
  lm.RecordCommit(lang_param, prefix_before, word);
}

extern "C" void hkrime_on_editor_boundary(void) {
  std::lock_guard<std::mutex> lock(g_prefix_mu);
  g_prefix_utf8.clear();
}
