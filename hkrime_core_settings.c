#include "hkrime_config.h"
#include "hkrime_settings.h"
#include <glib.h>
#include "hkrime_core_config.h"
extern HkEngine* g_hk_engine;
#include <stdlib.h>
#include <string.h>

static struct ColorSchemeDefinition preset_color_schemes[] = {
  /* hkrime ThemeTokens built-in schemes (synced with Android ThemeTokens.kt) */
  { "default",      0xffffff, 0x007aff },
  { "dark",         0xffffff, 0x0a84ff },
  { "classic",      0xffffff, 0x2e7d64 },
  { "sakura",       0xffffff, 0xd85c84 },
  { "matcha",       0xffffff, 0x3d8b55 },
  { "classic_blue", 0xffffff, 0x1a73e8 },
  { "github",       0xffffff, 0x1f883d },
  { "md3",          0xffffff, 0x3b608f },
  { "aqua",         0xffffff, 0x0a3dfa },
  { "azure",        0xffffff, 0x0a3dea },
  { "ink",          0xffffff, 0x000000 },
  { "luna",         0x000000, 0xffff7f },
  { NULL, 0, 0 }
};

static struct IBusHkrimeSettings ibus_hkrime_settings_default = {
  .embed_preedit_text = TRUE,
  .show_comment = TRUE,
  .preedit_style = PREEDIT_STYLE_COMPOSITION,
  .cursor_type = CURSOR_TYPE_INSERT,
  .lookup_table_orientation = IBUS_ORIENTATION_SYSTEM,
  .color_scheme = NULL,
};

struct IBusHkrimeSettings g_ibus_hkrime_settings;
guint g_hkrime_page_size = 5;
char g_hkrime_default_schema[128];

static void select_color_scheme(struct IBusHkrimeSettings* settings, const char* id) {
  for (struct ColorSchemeDefinition* c = preset_color_schemes; c->color_scheme_id; ++c) {
    if (!strcmp(c->color_scheme_id, id)) {
      settings->color_scheme = c;
      return;
    }
  }
  settings->color_scheme = NULL;
}

void hkrime_set_style(const char* key, const char* val) {
  if (!strcmp(key, "color_scheme")) {
    select_color_scheme(&g_ibus_hkrime_settings, val);
  } else if (!strcmp(key, "horizontal")) {
    gboolean horiz = (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
    g_ibus_hkrime_settings.lookup_table_orientation =
        horiz ? IBUS_ORIENTATION_HORIZONTAL : IBUS_ORIENTATION_VERTICAL;
  } else if (!strcmp(key, "inline_preedit")) {
    g_ibus_hkrime_settings.embed_preedit_text =
        (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
  } else if (!strcmp(key, "show_comment")) {
    g_ibus_hkrime_settings.show_comment =
        (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
  } else if (!strcmp(key, "preedit_style")) {
    if (!strcmp(val, "preview"))
      g_ibus_hkrime_settings.preedit_style = PREEDIT_STYLE_PREVIEW;
    else
      g_ibus_hkrime_settings.preedit_style = PREEDIT_STYLE_COMPOSITION;
  } else if (!strcmp(key, "cursor_type")) {
    if (!strcmp(val, "select"))
      g_ibus_hkrime_settings.cursor_type = CURSOR_TYPE_SELECT;
    else
      g_ibus_hkrime_settings.cursor_type = CURSOR_TYPE_INSERT;
  }
}

void ibus_hkrime_load_settings(void) {
  g_ibus_hkrime_settings = ibus_hkrime_settings_default;
  hkrime_read_preferences(g_hk_engine);
}
