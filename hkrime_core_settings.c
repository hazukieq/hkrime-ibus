#include "hkrime_config.h"
#include "hkrime_settings.h"
#include <glib.h>
#include "hkrime_core_config.h"
extern HkEngine* g_hk_engine;
#include <stdlib.h>
#include <string.h>

static struct ColorSchemeDefinition preset_color_schemes[] = {
  /* Canonical 8 built-in schemes (aligned with docs/peripheral-mode-spec.md) */
  { "default",      0xffffff, 0x007aff },
  { "dark",         0xffffff, 0x0a84ff },
  { "classic",      0xffffff, 0x2e7d64 },
  { "sakura",       0xffffff, 0xd85c84 },
  { "matcha",       0xffffff, 0x3d8b55 },
  { "classic_blue", 0xffffff, 0x1a73e8 },
  { "github",       0xffffff, 0x1f883d },
  { "md3",          0xffffff, 0x3b608f },
  { NULL, 0, 0 }
};

static struct IBusHkrimeSettings ibus_hkrime_settings_default = {
  .embed_preedit_text = TRUE,
  .quick_menu = TRUE,
  .comment_mode = COMMENT_MODE_AUTO,
  .preedit_style = PREEDIT_STYLE_COMPOSITION,
  .lookup_table_orientation = IBUS_ORIENTATION_HORIZONTAL,
  .color_scheme_id = "default",
  .color_mode = "auto",
  .sync_dir = "",
  .device_id = "",
  .color_scheme = NULL,
};

struct IBusHkrimeSettings g_ibus_hkrime_settings;
guint g_hkrime_page_size = 5;
char g_hkrime_default_schema[128];

static void select_color_scheme(struct IBusHkrimeSettings* settings, const char* id) {
  g_strlcpy(settings->color_scheme_id, (id && *id) ? id : "default",
            sizeof(settings->color_scheme_id));
  for (struct ColorSchemeDefinition* c = preset_color_schemes; c->color_scheme_id; ++c) {
    if (!strcmp(c->color_scheme_id, settings->color_scheme_id)) {
      settings->color_scheme = c;
      return;
    }
  }
  settings->color_scheme = NULL;
}

void hkrime_set_style(const char* key, const char* val) {
  if (!key || !val) return;
  if (!strcmp(key, "color_scheme")) {
    select_color_scheme(&g_ibus_hkrime_settings, val);
  } else if (!strcmp(key, "color_mode")) {
    if (!strcmp(val, "light") || !strcmp(val, "dark") || !strcmp(val, "auto")) {
      g_strlcpy(g_ibus_hkrime_settings.color_mode, val,
                sizeof(g_ibus_hkrime_settings.color_mode));
    } else {
      g_strlcpy(g_ibus_hkrime_settings.color_mode, "auto",
                sizeof(g_ibus_hkrime_settings.color_mode));
    }
  } else if (!strcmp(key, "horizontal")) {
    gboolean horiz = (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
    g_ibus_hkrime_settings.lookup_table_orientation =
        horiz ? IBUS_ORIENTATION_HORIZONTAL : IBUS_ORIENTATION_VERTICAL;
  } else if (!strcmp(key, "inline_preedit")) {
    g_ibus_hkrime_settings.embed_preedit_text =
        (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
  } else if (!strcmp(key, "quick_menu")) {
    g_ibus_hkrime_settings.quick_menu =
        (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
  } else if (!strcmp(key, "comment_mode")) {
    if (!strcmp(val, "off"))
      g_ibus_hkrime_settings.comment_mode = COMMENT_MODE_OFF;
    else if (!strcmp(val, "show"))
      g_ibus_hkrime_settings.comment_mode = COMMENT_MODE_SHOW;
    else
      g_ibus_hkrime_settings.comment_mode = COMMENT_MODE_AUTO;
  } else if (!strcmp(key, "preedit_style")) {
    if (!strcmp(val, "preview"))
      g_ibus_hkrime_settings.preedit_style = PREEDIT_STYLE_PREVIEW;
    else
      g_ibus_hkrime_settings.preedit_style = PREEDIT_STYLE_COMPOSITION;
  } else if (!strcmp(key, "sync_dir")) {
    g_strlcpy(g_ibus_hkrime_settings.sync_dir, val, sizeof(g_ibus_hkrime_settings.sync_dir));
  } else if (!strcmp(key, "device_id")) {
    g_strlcpy(g_ibus_hkrime_settings.device_id, val, sizeof(g_ibus_hkrime_settings.device_id));
  }
}

void ibus_hkrime_load_settings(void) {
  g_ibus_hkrime_settings = ibus_hkrime_settings_default;
  hkrime_read_preferences(g_hk_engine);
}
