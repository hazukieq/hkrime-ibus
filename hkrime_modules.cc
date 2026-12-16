#ifdef USE_HKRIME_ENGINE

#include <rime_api.h>
#include <sys/stat.h>
#include <string>
#include "kenlm_grammar.h"
#include "neural_lm.h"
#include "neural_sentence_rescorer.h"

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
  if (!api->get_option(session_id, "global_emoji")) {
    api->set_option(session_id, "global_emoji", True);
  }
  if (!api->get_option(session_id, "global_ywz")) {
    api->set_option(session_id, "global_ywz", True);
  }
  if (!api->get_option(session_id, "global_custom_phrase")) {
    api->set_option(session_id, "global_custom_phrase", True);
  }
}

#endif
