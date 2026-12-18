// Zero-librime IBus engine implementation powered by hkrime-core C API

#include "rime_config.h"
#include <string.h>
#include <stdlib.h>
#include <ibus.h>
#include "hkrime/core_c_api.h"
#include "rime_engine.h"
#include "rime_notification.h"
#include "rime_settings.h"

#define _(x) (x)

extern HkEngine* g_hk_engine;
#include "hkrime_core_config.h"
extern void ibus_rime_start(gboolean full_check);

typedef struct _IBusRimeEngine IBusRimeEngine;
typedef struct _IBusRimeEngineClass IBusRimeEngineClass;

struct _IBusRimeEngine {
  IBusEngine parent;

  HkSession* session;
  IBusLookupTable* table;
  IBusPropList* props;
  gboolean focused;
  gboolean disabled;
  gboolean lookup_visible;
  gboolean preedit_visible;
  gboolean aux_visible;

  guint page_offset;
  guint cursor_in_page;
  gboolean is_composing;
  guint last_num_candidates;
  gboolean last_has_more;
  gboolean props_initialized;
  uint32_t last_prop_flags;
  char last_prop_schema[128];
  gboolean shift_lone_pending;
  char current_schema[128];
};

struct _IBusRimeEngineClass {
  IBusEngineClass parent;
};

static IBusRimeEngine* current_engine = NULL;

G_DEFINE_TYPE(IBusRimeEngine, ibus_rime_engine, IBUS_TYPE_ENGINE)

static void ibus_rime_engine_update(IBusRimeEngine* self);

static void ibus_rime_hide_ui(IBusRimeEngine* self) {
  if (self->preedit_visible) {
    ibus_engine_hide_preedit_text((IBusEngine*)self);
    self->preedit_visible = FALSE;
  }
  if (self->aux_visible) {
    ibus_engine_hide_auxiliary_text((IBusEngine*)self);
    self->aux_visible = FALSE;
  }
  if (self->lookup_visible) {
    ibus_engine_hide_lookup_table((IBusEngine*)self);
    self->lookup_visible = FALSE;
  }
}

static void ibus_rime_create_session(IBusRimeEngine* self) {
  if (!g_hk_engine) return;
  if (self->session) {
    hk_session_destroy(self->session);
    self->session = NULL;
  }
  const char* target = hkrime_schema_enabled(self->current_schema)
      ? self->current_schema : g_hkrime_default_schema;
  if (!*target) return;
  self->session = hk_session_create(g_hk_engine, target);
  if (self->session) {
    if (target != self->current_schema)
      g_strlcpy(self->current_schema, target, sizeof(self->current_schema));
    hkrime_apply_preferences(self->session, target);
  }
  self->page_offset = 0;
  self->cursor_in_page = 0;
}

static void ibus_rime_update_properties(IBusRimeEngine* self, const HkSnapshot* snap, gboolean force) {
  if (!self->props || !self->session || !self->focused || self->disabled) return;
  uint32_t flags = hk_session_get_flags(self->session);
  const uint32_t relevant = flags & (HK_FLAG_ASCII_MODE | HK_FLAG_TRADITIONAL | HK_FLAG_EMOJI);
  const char* sid = (snap && snap->schema_id) ? snap->schema_id : "";
  if (!force && self->props_initialized &&
      self->last_prop_flags == relevant &&
      !strcmp(self->last_prop_schema, sid)) {
    return;
  }
  self->props_initialized = TRUE;
  self->last_prop_flags = relevant;
  g_strlcpy(self->last_prop_schema, sid, sizeof(self->last_prop_schema));

  gboolean is_ascii = (flags & HK_FLAG_ASCII_MODE) != 0;
  gboolean is_trad = (flags & HK_FLAG_TRADITIONAL) != 0;
  gboolean is_emoji = (flags & HK_FLAG_EMOJI) != 0;

  for (guint i = 0;; ++i) {
    IBusProperty* prop = ibus_prop_list_get(self->props, i);
    if (!prop) break;
    const gchar* key = ibus_property_get_key(prop);
    if (!g_strcmp0(key, "InputMode")) {
      const char* sname = (snap && snap->schema_name && *snap->schema_name) ? snap->schema_name : "中文";
      gchar* lbl = is_ascii ? g_strdup("英文") : g_strdup_printf("%s", sname);
      ibus_property_set_label(prop, ibus_text_new_from_string(lbl));
      ibus_property_set_icon(prop, is_ascii ? (IBUS_RIME_ICONS_DIR "/abc.png")
                                            : (IBUS_RIME_ICONS_DIR "/zh.png"));
      g_free(lbl);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "ScriptConvert")) {
      ibus_property_set_state(prop, is_trad ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "EmojiFilter")) {
      ibus_property_set_state(prop, is_emoji ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED);
      ibus_engine_update_property((IBusEngine*)self, prop);
    }
  }
}

static void ibus_rime_engine_update(IBusRimeEngine* self) {
  if (!self->session) {
    ibus_rime_hide_ui(self);
    return;
  }

  guint page_size = g_hkrime_page_size;
  if (page_size < 3 || page_size > 9) page_size = 5;

  uint32_t req = self->page_offset + page_size + 1;
  if (req < 16) req = 16;
  const HkSnapshot* snap = hk_session_snapshot(self->session, req);
  if (!snap) {
    ibus_rime_hide_ui(self);
    return;
  }

  if (snap->commit_text && *snap->commit_text) {
    IBusText* text = ibus_text_new_from_string(snap->commit_text);
    ibus_engine_commit_text((IBusEngine*)self, text);
  }

  if (!snap->is_composing) {
    self->is_composing = FALSE;
    self->last_num_candidates = 0;
    self->last_has_more = FALSE;
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_rime_hide_ui(self);
    ibus_rime_update_properties(self, snap, FALSE);
    return;
  }

  self->is_composing = TRUE;
  self->last_num_candidates = snap->num_candidates;
  self->last_has_more = snap->has_more ? TRUE : FALSE;

  // Clamp page_offset if candidate list shrank
  if (self->page_offset > 0 && self->page_offset >= snap->num_candidates) {
    self->page_offset = 0;
    self->cursor_in_page = 0;
  }

  // Build preedit string
  const char* preedit_str = snap->preedit ? snap->preedit : "";
  if (g_ibus_rime_settings.preedit_style == PREEDIT_STYLE_PREVIEW &&
      snap->num_candidates > 0 && snap->candidates[0].display_text) {
    preedit_str = snap->candidates[0].display_text;
  }

  IBusText* preedit_text = ibus_text_new_from_string(preedit_str);
  guint char_len = (guint)g_utf8_strlen(preedit_str, -1);
  if (g_ibus_rime_settings.embed_preedit_text) {
    ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_UNDERLINE,
                               IBUS_ATTR_UNDERLINE_SINGLE, 0, char_len);
    if (g_ibus_rime_settings.color_scheme) {
      ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_FOREGROUND,
                                 g_ibus_rime_settings.color_scheme->text_color, 0, char_len);
      ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_BACKGROUND,
                                 g_ibus_rime_settings.color_scheme->back_color, 0, char_len);
    }
    ibus_engine_update_preedit_text_with_mode((IBusEngine*)self, preedit_text,
                                              char_len, TRUE, IBUS_ENGINE_PREEDIT_CLEAR);
    self->preedit_visible = TRUE;
    if (self->aux_visible) {
      ibus_engine_hide_auxiliary_text((IBusEngine*)self);
      self->aux_visible = FALSE;
    }
  } else {
    ibus_engine_update_auxiliary_text((IBusEngine*)self, preedit_text, TRUE);
    self->aux_visible = TRUE;
    if (self->preedit_visible) {
      ibus_engine_hide_preedit_text((IBusEngine*)self);
      self->preedit_visible = FALSE;
    }
  }

  // Populate lookup table for current page
  ibus_lookup_table_clear(self->table);
  ibus_lookup_table_set_page_size(self->table, page_size);
  ibus_lookup_table_set_orientation(self->table, g_ibus_rime_settings.lookup_table_orientation);

  guint avail = (snap->num_candidates > self->page_offset)
      ? (snap->num_candidates - self->page_offset)
      : 0;
  guint shown = avail < page_size ? avail : page_size;
  if (shown > 0) {
    if (self->cursor_in_page >= shown) self->cursor_in_page = 0;
    for (guint i = 0; i < shown; ++i) {
      const HkCandidate* c = &snap->candidates[self->page_offset + i];
      const char* disp = c->display_text ? c->display_text : "";
      const char* cmt = (c->comment && *c->comment) ? c->comment : NULL;
      gchar* item = cmt ? g_strdup_printf("%s %s", disp, cmt) : g_strdup(disp);
      IBusText* cand_text = ibus_text_new_from_string(item);
      if (cmt) {
        guint dlen = (guint)g_utf8_strlen(disp, -1);
        guint total = (guint)g_utf8_strlen(item, -1);
        ibus_text_append_attribute(cand_text, IBUS_ATTR_TYPE_FOREGROUND,
                                   0x888888, dlen + 1, total);
      }
      g_free(item);
      ibus_lookup_table_append_candidate(self->table, cand_text);
      gchar label_buf[4];
      g_snprintf(label_buf, sizeof(label_buf), "%u", i + 1);
      ibus_lookup_table_set_label(self->table, i, ibus_text_new_from_string(label_buf));
    }
    ibus_lookup_table_set_cursor_pos(self->table, self->cursor_in_page);
    ibus_engine_update_lookup_table((IBusEngine*)self, self->table, TRUE);
    self->lookup_visible = TRUE;
  } else if (self->lookup_visible) {
    ibus_engine_hide_lookup_table((IBusEngine*)self);
    self->lookup_visible = FALSE;
  }

  ibus_rime_update_properties(self, snap, FALSE);
}

static uint32_t translate_modifiers(guint ibus_mods) {
  uint32_t m = 0;
  if (ibus_mods & IBUS_SHIFT_MASK) m |= HK_MOD_SHIFT;
  if (ibus_mods & IBUS_LOCK_MASK) m |= HK_MOD_CAPS;
  if (ibus_mods & IBUS_CONTROL_MASK) m |= HK_MOD_CTRL;
  if (ibus_mods & IBUS_MOD1_MASK) m |= HK_MOD_ALT;
  if (ibus_mods & IBUS_SUPER_MASK) m |= HK_MOD_SUPER;
  if (ibus_mods & IBUS_RELEASE_MASK) m |= HK_MOD_RELEASE;
  return m;
}

static gboolean ibus_rime_engine_process_key_event(IBusEngine* engine,
                                                   guint keyval,
                                                   guint keycode,
                                                   guint modifiers) {
  (void)keycode;
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->focused || self->disabled) return FALSE;
  if (!self->session) ibus_rime_create_session(self);
  if (!self->session) return FALSE;

  const gboolean is_release = (modifiers & IBUS_RELEASE_MASK) != 0;
  const gboolean is_shift_key = (keyval == IBUS_KEY_Shift_L || keyval == IBUS_KEY_Shift_R);

  // Lone Shift press+release toggles ASCII / Chinese mode cleanly
  if (is_shift_key) {
    if (!is_release) {
      if (!(modifiers & (IBUS_CONTROL_MASK | IBUS_MOD1_MASK | IBUS_SUPER_MASK))) {
        self->shift_lone_pending = TRUE;
      }
      return FALSE;
    }
    if (self->shift_lone_pending) {
      self->shift_lone_pending = FALSE;
      uint32_t flags = hk_session_get_flags(self->session);
      gboolean next_ascii = !(flags & HK_FLAG_ASCII_MODE);
      // If composing when switching to ASCII, commit current raw input cleanly
      if (next_ascii && self->is_composing) {
        hk_session_key_event(self->session, HK_KEY_RETURN, 0);
      }
      hk_session_set_flags(self->session, HK_FLAG_ASCII_MODE,
                           next_ascii ? HK_FLAG_ASCII_MODE : 0);
      ibus_rime_engine_update(self);
    }
    return FALSE;
  }

  if (!is_release) {
    self->shift_lone_pending = FALSE;
  } else {
    return FALSE;
  }

  uint32_t hk_mods = translate_modifiers(modifiers);
  if (hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER)) {
    return FALSE;
  }

  if (self->is_composing) {
    guint page_size = g_hkrime_page_size;
    if (page_size < 3 || page_size > 9) page_size = 5;

    if (keyval == IBUS_KEY_Page_Down || keyval == IBUS_KEY_equal) {
      if (self->last_num_candidates > self->page_offset + page_size || self->last_has_more) {
        self->page_offset += page_size;
        self->cursor_in_page = 0;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_Page_Up || keyval == IBUS_KEY_minus) {
      if (self->page_offset >= page_size) {
        self->page_offset -= page_size;
        self->cursor_in_page = 0;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_Down || keyval == IBUS_KEY_Right) {
      guint avail = (self->last_num_candidates > self->page_offset)
          ? (self->last_num_candidates - self->page_offset)
          : 0;
      guint shown = avail < page_size ? avail : page_size;
      if (self->cursor_in_page + 1 < shown) {
        self->cursor_in_page++;
        ibus_rime_engine_update(self);
      } else if (self->last_num_candidates > self->page_offset + page_size || self->last_has_more) {
        self->page_offset += page_size;
        self->cursor_in_page = 0;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_Up || keyval == IBUS_KEY_Left) {
      if (self->cursor_in_page > 0) {
        self->cursor_in_page--;
        ibus_rime_engine_update(self);
      } else if (self->page_offset >= page_size) {
        self->page_offset -= page_size;
        self->cursor_in_page = page_size - 1;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_space) {
      if (hk_session_select_candidate(self->session, self->page_offset + self->cursor_in_page)) {
        self->page_offset = 0;
        self->cursor_in_page = 0;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
    if (keyval >= '1' && keyval <= '9' && !(hk_mods & HK_MOD_SHIFT)) {
      guint idx = (guint)(keyval - '1');
      if (idx < page_size &&
          hk_session_select_candidate(self->session, self->page_offset + idx)) {
        self->page_offset = 0;
        self->cursor_in_page = 0;
        ibus_rime_engine_update(self);
      }
      return TRUE;
    }
  }

  bool handled = hk_session_key_event(self->session, (uint32_t)keyval, hk_mods);
  if (handled) {
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_rime_engine_update(self);
    return TRUE;
  }
  return FALSE;
}

static void ibus_rime_engine_focus_in(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  current_engine = self;
  self->focused = TRUE;
  if (self->disabled) return;
  self->props_initialized = FALSE;
  if (!self->session) ibus_rime_create_session(self);
  ibus_engine_register_properties(engine, self->props);
  ibus_rime_engine_update(self);
}

static void ibus_rime_engine_focus_out(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  self->focused = FALSE;
  self->shift_lone_pending = FALSE;
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  if (g_hk_engine) {
    hk_engine_flush(g_hk_engine);
  }
  self->page_offset = 0;
  self->cursor_in_page = 0;
  ibus_rime_hide_ui(self);
}

static void ibus_rime_engine_reset(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  self->page_offset = 0;
  self->cursor_in_page = 0;
  ibus_rime_hide_ui(self);
}

static void ibus_rime_engine_enable(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->disabled) return;
  self->disabled = FALSE;
  if (self->focused) ibus_rime_engine_focus_in(engine);
}

static void ibus_rime_engine_disable(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  self->disabled = TRUE;
  self->shift_lone_pending = FALSE;
  self->page_offset = 0;
  self->cursor_in_page = 0;
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  if (g_hk_engine) {
    hk_engine_flush(g_hk_engine);
  }
  ibus_rime_hide_ui(self);
}

static void ibus_rime_engine_page_up(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible) return;
  guint page_size = g_hkrime_page_size;
  if (self->page_offset >= page_size) {
    self->page_offset -= page_size;
    self->cursor_in_page = 0;
    ibus_rime_engine_update(self);
  }
}

static void ibus_rime_engine_page_down(IBusEngine* engine) {
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible) return;
  guint page_size = g_hkrime_page_size;
  if (self->last_num_candidates <= self->page_offset + page_size && !self->last_has_more)
    return;
  self->page_offset += page_size;
  self->cursor_in_page = 0;
  ibus_rime_engine_update(self);
}

static void ibus_rime_engine_candidate_clicked(IBusEngine* engine,
                                               guint index,
                                               guint button,
                                               guint state) {
  (void)button;
  (void)state;
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible) return;
  if (!self->session || index >= g_hkrime_page_size ||
      self->page_offset + index >= self->last_num_candidates) return;
  if (hk_session_select_candidate(self->session, self->page_offset + index)) {
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_rime_engine_update(self);
  }
}

static void ibus_rime_engine_property_activate(IBusEngine* engine,
                                               const gchar* prop_name,
                                               guint prop_state) {
  (void)prop_state;
  IBusRimeEngine* self = (IBusRimeEngine*)engine;
  if (!self->session) ibus_rime_create_session(self);

  if (!g_strcmp0(prop_name, "InputMode") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    hk_session_set_flags(self->session, HK_FLAG_ASCII_MODE,
                         (f & HK_FLAG_ASCII_MODE) ? 0 : HK_FLAG_ASCII_MODE);
    ibus_rime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "ScriptConvert") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    hk_session_set_flags(self->session, HK_FLAG_TRADITIONAL,
                         (f & HK_FLAG_TRADITIONAL) ? 0 : HK_FLAG_TRADITIONAL);
    ibus_rime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "EmojiFilter") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    uint32_t mask = HK_FLAG_EMOJI | HK_FLAG_KAOMOJI;
    hk_session_set_flags(self->session, mask, (f & HK_FLAG_EMOJI) ? 0 : mask);
    ibus_rime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "Preferences")) {
    const gchar* argv[] = { IBUS_RIME_SETUP_PATH, NULL };
    g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
  } else if (!g_strcmp0(prop_name, "deploy")) {
    // Destroy live session first so hk_engine_deploy can safely reload
    if (self->session) {
      hk_session_destroy(self->session);
      self->session = NULL;
    }
    ibus_rime_hide_ui(self);
    ibus_rime_start(TRUE);
    ibus_rime_create_session(self);
    ibus_rime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "sync")) {
    if (g_hk_engine) {
      gboolean ok = hk_engine_flush(g_hk_engine);
      ibus_rime_notify(ok ? RIME_UPDATE_SUCCESS : RIME_UPDATE_FAILURE);
    }
  }
}

static void ibus_rime_engine_init(IBusRimeEngine* self) {
  ibus_rime_create_session(self);
  if (!current_engine) current_engine = self;

  self->table = ibus_lookup_table_new(g_hkrime_page_size, 0, TRUE, FALSE);
  g_object_ref_sink(self->table);

  self->props = ibus_prop_list_new();
  g_object_ref_sink(self->props);

  IBusProperty* prop;
  prop = ibus_property_new("InputMode", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("中文"),
                           IBUS_RIME_ICONS_DIR "/zh.png",
                           ibus_text_new_from_static_string("中 ↔ A"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("SepOptions", PROP_TYPE_SEPARATOR,
                           NULL, NULL, NULL, FALSE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("ScriptConvert", PROP_TYPE_TOGGLE,
                           ibus_text_new_from_static_string("繁体输出"),
                           NULL, ibus_text_new_from_static_string(_("Traditional Chinese output")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("EmojiFilter", PROP_TYPE_TOGGLE,
                           ibus_text_new_from_static_string("Emoji 联想"),
                           NULL, ibus_text_new_from_static_string(_("Emoji candidate filter")),
                           TRUE, TRUE, PROP_STATE_CHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("SepActions", PROP_TYPE_SEPARATOR,
                           NULL, NULL, NULL, FALSE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("Preferences", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("首选项"),
                           NULL, ibus_text_new_from_static_string(_("HKRIME preferences")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("deploy", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("部署"),
                           IBUS_RIME_ICONS_DIR "/reload.png",
                           ibus_text_new_from_static_string(_("Deploy")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("sync", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("同步"),
                           IBUS_RIME_ICONS_DIR "/sync.png",
                           ibus_text_new_from_static_string(_("Sync data")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);
}

static void ibus_rime_engine_destroy(IBusRimeEngine* self) {
  if (current_engine == self) current_engine = NULL;
  if (self->session) {
    hk_session_destroy(self->session);
    self->session = NULL;
  }
  if (self->table) {
    g_object_unref(self->table);
    self->table = NULL;
  }
  if (self->props) {
    g_object_unref(self->props);
    self->props = NULL;
  }
  ((IBusObjectClass*)ibus_rime_engine_parent_class)->destroy((IBusObject*)self);
}

static void ibus_rime_engine_class_init(IBusRimeEngineClass* klass) {
  IBusObjectClass* ibus_object_class = IBUS_OBJECT_CLASS(klass);
  IBusEngineClass* engine_class = IBUS_ENGINE_CLASS(klass);

  ibus_object_class->destroy = (IBusObjectDestroyFunc)ibus_rime_engine_destroy;
  engine_class->process_key_event = ibus_rime_engine_process_key_event;
  engine_class->focus_in = ibus_rime_engine_focus_in;
  engine_class->focus_out = ibus_rime_engine_focus_out;
  engine_class->reset = ibus_rime_engine_reset;
  engine_class->enable = ibus_rime_engine_enable;
  engine_class->disable = ibus_rime_engine_disable;
  engine_class->property_activate = ibus_rime_engine_property_activate;
  engine_class->candidate_clicked = ibus_rime_engine_candidate_clicked;
  engine_class->page_up = ibus_rime_engine_page_up;
  engine_class->page_down = ibus_rime_engine_page_down;
}

static void schema_method(GDBusConnection* connection, const gchar* sender,
                          const gchar* path, const gchar* interface, const gchar* method,
                          GVariant* params, GDBusMethodInvocation* call, gpointer data) {
  (void)connection;
  (void)sender;
  (void)path;
  (void)interface;
  (void)data;
  IBusRimeEngine* self = current_engine;
  if (!self || self->disabled || !g_hk_engine) {
    g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_BUSY,
                                                  "输入引擎尚未就绪");
    return;
  }
  if (!self->session) ibus_rime_create_session(self);
  if (!self->session) {
    g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                  "无法创建会话");
    return;
  }

  if (!strcmp(method, "Select")) {
    const char* id = NULL;
    g_variant_get(params, "(&s)", &id);
    if (!hkrime_schema_enabled(id)) {
      g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                                                    "方案尚未启用或编译");
      return;
    }
    if (strcmp(self->current_schema, id) != 0) {
      if (!hk_session_select_schema(self->session, id)) {
        g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                      "切换方案失败");
        return;
      }
      g_strlcpy(self->current_schema, id, sizeof(self->current_schema));
      hkrime_apply_preferences(self->session, id);
      hkrime_remember_schema(id);
      self->page_offset = 0;
      self->cursor_in_page = 0;
      ibus_rime_hide_ui(self);
      ibus_rime_engine_update(self);
    }
  }

  uint32_t flags = hk_session_get_flags(self->session);
  g_dbus_method_invocation_return_value(
      call, g_variant_new("(sbb)", self->current_schema,
                          (flags & HK_FLAG_GRAMMAR) != 0,
                          (flags & HK_FLAG_NEURAL_MANDARIN) != 0));
}

void ibus_rime_register_schemas(GDBusConnection* bus) {
  static const GDBusInterfaceVTable vtable = { .method_call = schema_method };
  const char* xml =
      "<node><interface name='im.rime.Rime.Schemas'>"
      "<method name='Current'><arg type='s' direction='out'/>"
      "<arg type='b' direction='out'/><arg type='b' direction='out'/></method>"
      "<method name='Select'><arg type='s' direction='in'/><arg type='s' direction='out'/>"
      "<arg type='b' direction='out'/><arg type='b' direction='out'/></method>"
      "</interface></node>";
  GError* error = NULL;
  GDBusNodeInfo* info = g_dbus_node_info_new_for_xml(xml, &error);
  if (!info || !g_dbus_connection_register_object(bus, "/im/rime/Rime/Schemas",
                                                  info->interfaces[0], &vtable, NULL, NULL, &error)) {
    g_warning("Could not register schema controls: %s", error ? error->message : "unknown");
    if (error) g_error_free(error);
  }
  if (info) g_dbus_node_info_unref(info);
}
