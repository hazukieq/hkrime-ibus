#ifndef IBUS_HKRIME_SETTINGS_H_
#define IBUS_HKRIME_SETTINGS_H_

#include <ibus.h>

// colors
#define HKRIME_COLOR_LIGHT  0xd4d4d4
#define HKRIME_COLOR_DARK   0x606060
#define HKRIME_COLOR_BLACK  0x000000

enum PreeditStyle {
  PREEDIT_STYLE_COMPOSITION,
  PREEDIT_STYLE_PREVIEW,
};

enum CursorType {
  CURSOR_TYPE_INSERT,
  CURSOR_TYPE_SELECT,
};

struct ColorSchemeDefinition {
  const char* color_scheme_id;
  int text_color;
  int back_color;
};

struct IBusHkrimeSettings {
  gboolean embed_preedit_text;
  gboolean show_comment;
  gint preedit_style;
  gint cursor_type;
  gint lookup_table_orientation;
  struct ColorSchemeDefinition* color_scheme;
};

extern struct IBusHkrimeSettings g_ibus_hkrime_settings;

void ibus_hkrime_load_settings(void);

#endif  // IBUS_HKRIME_SETTINGS_H_
