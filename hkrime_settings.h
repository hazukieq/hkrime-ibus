#ifndef IBUS_HKRIME_SETTINGS_H_
#define IBUS_HKRIME_SETTINGS_H_

#include <ibus.h>

enum PreeditStyle {
  PREEDIT_STYLE_COMPOSITION,
  PREEDIT_STYLE_PREVIEW,
};

enum CommentMode {
  COMMENT_MODE_AUTO = 0,
  COMMENT_MODE_OFF = 1,
  COMMENT_MODE_SHOW = 2,
};

struct ColorSchemeDefinition {
  const char* color_scheme_id;
  int text_color;
  int back_color;
};

struct IBusHkrimeSettings {
  gboolean embed_preedit_text;
  gboolean quick_menu;
  gint comment_mode;
  gint preedit_style;
  gint lookup_table_orientation;
  char color_scheme_id[128];
  char color_mode[16];
  char sync_dir[512];
  char device_id[128];
  struct ColorSchemeDefinition* color_scheme;
};

extern struct IBusHkrimeSettings g_ibus_hkrime_settings;

void ibus_hkrime_load_settings(void);

#endif  // IBUS_HKRIME_SETTINGS_H_
