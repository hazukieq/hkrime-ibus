#include "rime_config.h"
#include "rime_settings.h"
#include <glib.h>
#include <stdio.h>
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

static struct IBusRimeSettings ibus_rime_settings_default = {
  .embed_preedit_text = TRUE,
  .preedit_style = PREEDIT_STYLE_COMPOSITION,
  .cursor_type = CURSOR_TYPE_INSERT,
  .lookup_table_orientation = IBUS_ORIENTATION_SYSTEM,
  .color_scheme = NULL,
};

struct IBusRimeSettings g_ibus_rime_settings;
guint g_hkrime_page_size = 5;
char g_hkrime_default_schema[128] = "hakka";

static void select_color_scheme(struct IBusRimeSettings* settings, const char* id) {
  for (struct ColorSchemeDefinition* c = preset_color_schemes; c->color_scheme_id; ++c) {
    if (!strcmp(c->color_scheme_id, id)) {
      settings->color_scheme = c;
      return;
    }
  }
  settings->color_scheme = NULL;
}

static void trim_value(char* s) {
  if (!s) return;
  char* p = s;
  while (*p == ' ' || *p == '\t') ++p;
  if (p != s) memmove(s, p, strlen(p) + 1);
  size_t len = strlen(s);
  while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                     s[len - 1] == ' ' || s[len - 1] == '\t')) {
    s[--len] = '\0';
  }
  if (len >= 2 && ((s[0] == '"' && s[len - 1] == '"') ||
                   (s[0] == '\'' && s[len - 1] == '\''))) {
    memmove(s, s + 1, len - 2);
    s[len - 2] = '\0';
  }
}

static void parse_ibus_rime_custom(const char* path) {
  FILE* fp = fopen(path, "r");
  if (!fp) return;
  char line[512];
  while (fgets(line, sizeof(line), fp)) {
    char* colon = strchr(line, ':');
    if (!colon) continue;
    *colon = '\0';
    char* key = line;
    char* val = colon + 1;
    trim_value(key);
    trim_value(val);
    if (!strcmp(key, "style/color_scheme")) {
      select_color_scheme(&g_ibus_rime_settings, val);
    } else if (!strcmp(key, "style/horizontal")) {
      gboolean horiz = (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
      g_ibus_rime_settings.lookup_table_orientation =
          horiz ? IBUS_ORIENTATION_HORIZONTAL : IBUS_ORIENTATION_VERTICAL;
    } else if (!strcmp(key, "style/inline_preedit")) {
      g_ibus_rime_settings.embed_preedit_text =
          (!strcmp(val, "true") || !strcmp(val, "True") || !strcmp(val, "1"));
    } else if (!strcmp(key, "style/preedit_style")) {
      if (!strcmp(val, "preview"))
        g_ibus_rime_settings.preedit_style = PREEDIT_STYLE_PREVIEW;
      else
        g_ibus_rime_settings.preedit_style = PREEDIT_STYLE_COMPOSITION;
    } else if (!strcmp(key, "style/cursor_type")) {
      if (!strcmp(val, "select"))
        g_ibus_rime_settings.cursor_type = CURSOR_TYPE_SELECT;
      else
        g_ibus_rime_settings.cursor_type = CURSOR_TYPE_INSERT;
    }
  }
  fclose(fp);
}

static void parse_default_custom(const char* path) {
  FILE* fp = fopen(path, "r");
  if (!fp) return;
  char line[512];
  while (fgets(line, sizeof(line), fp)) {
    char* colon = strchr(line, ':');
    if (!colon) continue;
    *colon = '\0';
    char* key = line;
    char* val = colon + 1;
    trim_value(key);
    trim_value(val);
    if (!strcmp(key, "menu/page_size") || !strcmp(key, "page_size")) {
      int ps = atoi(val);
      if (ps >= 3 && ps <= 9) g_hkrime_page_size = (guint)ps;
    } else if (!strcmp(key, "schema") && *val) {
      g_strlcpy(g_hkrime_default_schema, val, sizeof(g_hkrime_default_schema));
    }
  }
  fclose(fp);
}

void ibus_rime_load_settings(void) {
  g_ibus_rime_settings = ibus_rime_settings_default;
  g_hkrime_page_size = 5;

  gchar* user_dir = g_build_filename(g_get_user_config_dir(), "ibus", "hkrime", NULL);
  gchar* ibus_custom = g_build_filename(user_dir, "ibus_rime.custom.yaml", NULL);
  gchar* def_custom = g_build_filename(user_dir, "default.custom.yaml", NULL);

  parse_ibus_rime_custom(ibus_custom);
  parse_default_custom(def_custom);

  g_free(def_custom);
  g_free(ibus_custom);
  g_free(user_dir);
}
