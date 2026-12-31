// Zero-librime IBus engine implementation powered by hkrime-core C API

#include "hkrime_config.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <ibus.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include "hkrime/core_c_api.h"
#include "hkrime_core_config.h"
#include "hkrime_engine.h"
#include "hkrime_notification.h"
#include "hkrime_settings.h"

static void hkrime_ibus_log(const char* tag, const char* fmt, ...) {
  static GMutex log_mu;
  static FILE* log_fp = NULL;
  static char log_date[16] = {0};

  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  struct tm tm_now;
  localtime_r(&ts.tv_sec, &tm_now);
  char today[16];
  strftime(today, sizeof(today), "%Y%m%d", &tm_now);

  g_mutex_lock(&log_mu);
  if (!log_fp || strcmp(log_date, today) != 0) {
    if (log_fp) {
      fclose(log_fp);
      log_fp = NULL;
    }
    const gchar* base = hkrime_user_data_dir();
    if (base && *base) {
      gchar* log_dir = g_build_filename(base, "logs", NULL);
      if (g_mkdir_with_parents(log_dir, 0700) == 0) {
        gchar* path = g_strdup_printf("%s/ibus-%s.log", log_dir, today);
        log_fp = fopen(path, "a");
        g_free(path);
      }
      g_free(log_dir);
    }
    g_strlcpy(log_date, today, sizeof(log_date));
  }
  if (log_fp) {
    fprintf(log_fp, "%02d:%02d:%02d.%03ld [%s] ",
            tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
            ts.tv_nsec / 1000000L, tag ? tag : "ibus");
    va_list ap;
    va_start(ap, fmt);
    vfprintf(log_fp, fmt, ap);
    va_end(ap);
    fputc('\n', log_fp);
    fflush(log_fp);
  }
  g_mutex_unlock(&log_mu);
}

#define _(x) (x)

extern HkEngine* g_hk_engine;
extern HkHandwriting* ibus_hkrime_get_handwriting(void);
#include "hkrime_core_config.h"

static gchar* g_pending_hw_commit = NULL;
static gint64 g_pending_hw_commit_time_us = 0;
static guint g_pending_hw_timer = 0;
#define HKRIME_MAX_PENDING_COMMIT_BYTES 4096
#define HKRIME_PENDING_COMMIT_TTL_US 60000000LL

static void spawn_handwriting_pad(void) {
  const gchar* argv[] = { IBUS_HKRIME_HANDWRITING_PATH, NULL };
  g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
}

static void spawn_symbols_panel(void) {
  const gchar* argv[] = { IBUS_HKRIME_SYMBOLS_PATH, NULL };
  g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
}

static void spawn_clipboard_panel(void) {
  const gchar* argv[] = { IBUS_HKRIME_CLIPBOARD_PATH, NULL };
  g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
}

static void sync_gnome_theme_gsettings(const char* theme_id, const char* color_mode) {
  if (theme_id && *theme_id) {
    const gchar* argv[] = {
      "gsettings", "set", "org.gnome.shell.extensions.hkrime-theme", "theme-id", theme_id, NULL
    };
    g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, NULL, NULL);
  }
  if (color_mode && *color_mode) {
    const gchar* argv[] = {
      "gsettings", "set", "org.gnome.shell.extensions.hkrime-theme", "color-mode", color_mode, NULL
    };
    g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                  NULL, NULL, NULL, NULL);
  }
}

static void spawn_setup_window(void) {
  const gchar* argv[] = { IBUS_HKRIME_SETUP_PATH, NULL };
  g_spawn_async(NULL, (gchar**)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
}

typedef struct _IBusHkrimeEngine IBusHkrimeEngine;
typedef struct _IBusHkrimeEngineClass IBusHkrimeEngineClass;

struct _IBusHkrimeEngine {
  IBusEngine parent;

  HkSession* session;
  IBusLookupTable* table;
  IBusPropList* props;
  gboolean focused;
  gboolean has_focus_id;
  char active_focus_id[128];
  char last_focus_id[128];
  guint focus_out_boundary_timer;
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
  gboolean auto_private;
  gboolean manual_private;
  gint64 last_commit_time_us;
  gboolean limit_notice_active;
  guint limit_notice_timer;
  gboolean menu_open;
  guint menu_tab;
  guint menu_cursor;
  guint menu_count;
  guint menu_schema_count;
  char menu_schema_ids[9][128];
  char menu_theme_ids[16][128];
  guint menu_theme_count;
  char current_schema[128];

  /* RFC-0003 async footer/extended plugin state (cleared on page turn/key/reset) */
  uint64_t plugin_req_gen;
  gboolean plugin_pending;
  char plugin_text[512];
  char plugin_badge[64];
  char plugin_commit_text[256];
  char plugin_suggestions[HKRIME_FOOTER_MAX_SUGGESTIONS][256];
  guint plugin_suggestion_count;
  guint ext_normal_shown;
  guint ext_shown;
  guint plugin_notice_timer;

  /* Post-commit next-word Predict state (normal lookup-table interaction) */
  gboolean predict_active;
  char predict_items[5][128];
  guint predict_count;
  guint predict_cursor;
};

#define HKRIME_MAX_CODE_LENGTH 48
#define HKRIME_LIMIT_NOTICE_MS 1600
#define HKRIME_FOCUS_DEBOUNCE_MS 120

struct _IBusHkrimeEngineClass {
  IBusEngineClass parent;
};

static IBusHkrimeEngine* current_engine = NULL;
static GPtrArray* g_active_engines = NULL;
static void ibus_hkrime_hide_ui(IBusHkrimeEngine* self);
static void request_redeploy(void);
static void refresh_idle_trim_schedule(gboolean trim_excess_now);

// The tool window may have focus when queuing. Once the next editor receives
// focus, the payload belongs only to that focus interval, never its successor.
static void clear_pending_commit(void) {
  if (g_pending_hw_timer) {
    g_source_remove(g_pending_hw_timer);
    g_pending_hw_timer = 0;
  }
  g_clear_pointer(&g_pending_hw_commit, g_free);
  g_pending_hw_commit_time_us = 0;
}

static gboolean flush_pending_hw_commit_cb(gpointer user_data) {
  IBusHkrimeEngine* self = user_data;
  g_pending_hw_timer = 0;
  gint64 age = g_get_monotonic_time() - g_pending_hw_commit_time_us;
  gchar* pending = g_steal_pointer(&g_pending_hw_commit);
  g_pending_hw_commit_time_us = 0;
  if (pending && self == current_engine && self->focused && !self->disabled &&
      !self->auto_private && age >= 0 && age <= HKRIME_PENDING_COMMIT_TTL_US) {
    if (self->session) {
      if (self->is_composing) {
        hk_session_reset(self->session);
        self->is_composing = FALSE;
        ibus_hkrime_hide_ui(self);
      }
      hk_session_editor_boundary(self->session);
    }
    ibus_engine_commit_text((IBusEngine*)self, ibus_text_new_from_string(pending));
  }
  g_free(pending);
  return G_SOURCE_REMOVE;
}

G_DEFINE_TYPE(IBusHkrimeEngine, ibus_hkrime_engine, IBUS_TYPE_ENGINE)

static void ibus_hkrime_engine_update(IBusHkrimeEngine* self);

static void clear_limit_notice(IBusHkrimeEngine* self) {
  if (self->limit_notice_timer) {
    g_source_remove(self->limit_notice_timer);
    self->limit_notice_timer = 0;
  }
  self->limit_notice_active = FALSE;
}

static gboolean hide_limit_notice_cb(gpointer user_data) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)user_data;
  self->limit_notice_timer = 0;
  if (self->limit_notice_active) {
    self->limit_notice_active = FALSE;
    if (self->focused && !self->disabled && self->is_composing) {
      ibus_hkrime_engine_update(self);
    }
  }
  return G_SOURCE_REMOVE;
}

static void show_limit_notice(IBusHkrimeEngine* self) {
  if (self->limit_notice_timer) {
    g_source_remove(self->limit_notice_timer);
    self->limit_notice_timer = 0;
  }
  self->limit_notice_active = TRUE;
  self->limit_notice_timer =
      g_timeout_add(HKRIME_LIMIT_NOTICE_MS, hide_limit_notice_cb, self);
  ibus_hkrime_engine_update(self);
}

static void clear_footer_plugin_state(IBusHkrimeEngine* self) {
  if (!self) return;
  if (self->plugin_notice_timer) {
    g_source_remove(self->plugin_notice_timer);
    self->plugin_notice_timer = 0;
  }
  self->plugin_req_gen++;
  self->plugin_pending = FALSE;
  self->plugin_text[0] = '\0';
  self->plugin_badge[0] = '\0';
  self->plugin_commit_text[0] = '\0';
  self->plugin_suggestion_count = 0;
  self->ext_normal_shown = 0;
  self->ext_shown = 0;
}

static gboolean hide_plugin_notice_cb(gpointer user_data) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)user_data;
  self->plugin_notice_timer = 0;
  if (!self->plugin_pending && self->plugin_suggestion_count == 0 && self->plugin_text[0]) {
    self->plugin_text[0] = '\0';
    self->plugin_badge[0] = '\0';
    if (self->is_composing && !self->menu_open) {
      ibus_hkrime_engine_update(self);
    }
  }
  return G_SOURCE_REMOVE;
}

static void on_footer_plugin_reply(gpointer user_data,
                                   uint64_t req_gen,
                                   gboolean ok,
                                   const char* text,
                                   const char* badge,
                                   const char* commit_text,
                                   const char* const* suggestions,
                                   guint num_suggestions) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)user_data;
  if (!self || req_gen != self->plugin_req_gen || !self->is_composing || self->menu_open) {
    return;
  }
  if (self->plugin_notice_timer) {
    g_source_remove(self->plugin_notice_timer);
    self->plugin_notice_timer = 0;
  }
  self->plugin_pending = FALSE;
  self->plugin_suggestion_count = 0;
  if (ok && text && *text) {
    g_strlcpy(self->plugin_text, text, sizeof(self->plugin_text));
    g_strlcpy(self->plugin_badge, badge ? badge : "", sizeof(self->plugin_badge));
    if (suggestions && num_suggestions > 0) {
      for (guint i = 0; i < num_suggestions && i < HKRIME_FOOTER_MAX_SUGGESTIONS; ++i) {
        if (suggestions[i] && *suggestions[i]) {
          g_strlcpy(self->plugin_suggestions[self->plugin_suggestion_count],
                    suggestions[i], sizeof(self->plugin_suggestions[0]));
          self->plugin_suggestion_count++;
        }
      }
    }
    if (self->plugin_suggestion_count == 0 && commit_text && *commit_text) {
      g_strlcpy(self->plugin_suggestions[0], commit_text, sizeof(self->plugin_suggestions[0]));
      self->plugin_suggestion_count = 1;
    }
    if (self->plugin_suggestion_count > 0) {
      g_strlcpy(self->plugin_commit_text, self->plugin_suggestions[0],
                sizeof(self->plugin_commit_text));
    } else {
      self->plugin_commit_text[0] = '\0';
    }
  } else {
    g_strlcpy(self->plugin_badge, "提示", sizeof(self->plugin_badge));
    g_strlcpy(self->plugin_text, "无结果", sizeof(self->plugin_text));
    self->plugin_commit_text[0] = '\0';
    self->plugin_notice_timer = g_timeout_add(1200, hide_plugin_notice_cb, self);
  }
  ibus_hkrime_engine_update(self);
}

static void commit_extended_candidate(IBusHkrimeEngine* self, guint ext_idx) {
  if (!self || ext_idx >= self->plugin_suggestion_count ||
      !self->plugin_suggestions[ext_idx][0]) {
    return;
  }
  gchar* commit_copy = g_strdup(self->plugin_suggestions[ext_idx]);
  clear_footer_plugin_state(self);
  if (self->session) hk_session_reset(self->session);
  self->page_offset = 0;
  self->cursor_in_page = 0;
  ibus_engine_commit_text((IBusEngine*)self, ibus_text_new_from_string(commit_copy));
  g_free(commit_copy);
  ibus_hkrime_engine_update(self);
}

static void clear_predict_state(IBusHkrimeEngine* self) {
  if (!self) return;
  self->predict_active = FALSE;
  self->predict_count = 0;
  self->predict_cursor = 0;
}

static void render_predict_panel(IBusHkrimeEngine* self) {
  if (!self || self->predict_count == 0) return;
  self->predict_active = TRUE;
  if (self->predict_cursor >= self->predict_count) self->predict_cursor = 0;

  IBusText* aux = ibus_text_new_from_string("续词联想");
  ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x888888, 0, 4);
  ibus_engine_update_auxiliary_text((IBusEngine*)self, aux, TRUE);
  self->aux_visible = TRUE;
  if (self->preedit_visible) {
    ibus_engine_hide_preedit_text((IBusEngine*)self);
    self->preedit_visible = FALSE;
  }

  ibus_lookup_table_clear(self->table);
  ibus_lookup_table_set_page_size(self->table, self->predict_count);
  ibus_lookup_table_set_orientation(self->table, g_ibus_hkrime_settings.lookup_table_orientation);
  for (guint i = 0; i < self->predict_count; ++i) {
    ibus_lookup_table_append_candidate(
        self->table, ibus_text_new_from_string(self->predict_items[i]));
    gchar lbl[4];
    g_snprintf(lbl, sizeof(lbl), "%u", i + 1);
    ibus_lookup_table_set_label(self->table, i, ibus_text_new_from_string(lbl));
  }
  ibus_lookup_table_set_cursor_pos(self->table, self->predict_cursor);
  ibus_engine_update_lookup_table((IBusEngine*)self, self->table, TRUE);
  self->lookup_visible = TRUE;
}

static gboolean try_show_predict(IBusHkrimeEngine* self) {
  if (!self || !self->session || !self->focused || self->disabled ||
      self->is_composing || self->menu_open) {
    clear_predict_state(self);
    return FALSE;
  }
  const char* items[5] = {NULL};
  uint32_t n = hk_session_predict(self->session, items, 5);
  if (n == 0) {
    clear_predict_state(self);
    return FALSE;
  }
  if (n > 5) n = 5;
  self->predict_count = n;
  self->predict_cursor = 0;
  for (uint32_t i = 0; i < n; ++i) {
    g_strlcpy(self->predict_items[i], items[i] ? items[i] : "",
              sizeof(self->predict_items[0]));
  }
  render_predict_panel(self);
  return TRUE;
}

static void commit_predict_item(IBusHkrimeEngine* self, guint idx) {
  if (!self || !self->session || idx >= self->predict_count ||
      !self->predict_items[idx][0]) {
    return;
  }
  gchar* text = g_strdup(self->predict_items[idx]);
  clear_predict_state(self);
  hk_session_commit_predict(self->session, text);
  ibus_engine_commit_text((IBusEngine*)self, ibus_text_new_from_string(text));
  self->last_commit_time_us = g_get_monotonic_time();
  g_free(text);
  if (!try_show_predict(self)) {
    ibus_hkrime_hide_ui(self);
  }
}

static void ibus_hkrime_hide_ui(IBusHkrimeEngine* self) {
  clear_footer_plugin_state(self);
  clear_predict_state(self);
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

static const char* find_schema_display_name(const char* sid) {
  if (!g_hk_engine || !sid) return sid;
  uint32_t n = hk_engine_schema_count(g_hk_engine);
  for (uint32_t i = 0; i < n; ++i) {
    const char* id = hk_engine_schema_id(g_hk_engine, i);
    if (id && !strcmp(id, sid)) {
      const char* name = hk_engine_schema_name(g_hk_engine, i);
      return (name && *name) ? name : sid;
    }
  }
  return sid;
}

static const char* kQuickMenuThemeIds[8] = {
  "default", "dark", "classic", "sakura", "matcha", "classic_blue", "github", "md3"
};
static const char* kQuickMenuThemeNames[8] = {
  "苹果浅色", "苹果深色", "暖纸护眼", "樱花浅粉", "抹茶青绿", "经典白蓝", "GitHub", "MD3 主题色"
};

static const char* resolve_candidate_comment(const HkCandidate* c) {
  if (!c) return NULL;
  const char* raw = (c->comment && *c->comment)
                        ? c->comment
                        : ((c->reading && *c->reading) ? c->reading : NULL);
  if (!raw || !*raw) return NULL;
  if (c->display_text && strcmp(raw, c->display_text) == 0) return NULL;
  return raw;
}

static const char* comment_mode_label(gint mode) {
  if (mode == COMMENT_MODE_OFF) return "完全关闭";
  if (mode == COMMENT_MODE_SHOW) return "始终显示";
  return "超长自动隐藏";
}

static const char* inline_mode_label(void) {
  if (!g_ibus_hkrime_settings.embed_preedit_text) return "不显示";
  return g_ibus_hkrime_settings.preedit_style == PREEDIT_STYLE_PREVIEW ? "首选词" : "拼音";
}

static void render_quick_menu(IBusHkrimeEngine* self) {
  if (!self->session) return;
  ibus_lookup_table_clear(self->table);
  ibus_lookup_table_set_orientation(self->table, IBUS_ORIENTATION_VERTICAL);

  guint item_idx = 0;
  self->menu_theme_count = 0;

  if (self->menu_tab == 0) {
    // Tab 0: 方案 — snapshot row order once on menu open (active -> enabled -> disabled),
    // and keep it frozen across Space enable/disable toggles so rows never jump.
    if (g_hk_engine) {
      if (self->menu_schema_count == 0) {
        uint32_t total = hk_engine_schema_count(g_hk_engine);
        for (int pass = 0; pass < 3 && self->menu_schema_count < 9; ++pass) {
          for (uint32_t i = 0; i < total && self->menu_schema_count < 9; ++i) {
            const char* sid = hk_engine_schema_id(g_hk_engine, i);
            if (!sid || !*sid) continue;
            if (hk_engine_schema_desktop_support(g_hk_engine, i) == HK_DESKTOP_UNSUPPORTED) continue;
            gboolean is_cur = !strcmp(self->current_schema, sid);
            gboolean is_en = hkrime_schema_enabled(sid);
            if (pass == 0 && !is_cur) continue;
            if (pass == 1 && (is_cur || !is_en)) continue;
            if (pass == 2 && (is_cur || is_en)) continue;
            g_strlcpy(self->menu_schema_ids[self->menu_schema_count], sid,
                      sizeof(self->menu_schema_ids[0]));
            self->menu_schema_count++;
          }
        }
      }
      for (uint32_t i = 0; i < self->menu_schema_count && item_idx < 9; ++i) {
        const char* sid = self->menu_schema_ids[i];
        gboolean is_cur = !strcmp(self->current_schema, sid);
        gboolean is_en = hkrime_schema_enabled(sid);
        const char* sname = find_schema_display_name(sid);
        const char* badge = is_cur ? "✓ 当前" : (is_en ? "已启用" : "未启用");
        gchar* line = g_strdup_printf("%s  [%s]", sname, badge);
        ibus_lookup_table_append_candidate(self->table, ibus_text_new_from_string(line));
        g_free(line);
        gchar lbl[4];
        g_snprintf(lbl, sizeof(lbl), "%u", item_idx + 1);
        ibus_lookup_table_set_label(self->table, item_idx, ibus_text_new_from_string(lbl));
        item_idx++;
      }
    }
  } else if (self->menu_tab == 1) {
    // Tab 1: 开关 (aligned with Android HardwareMenuOverlay & hkrime-win)
    uint32_t f = hk_session_get_flags(self->session);
    gboolean horiz = (g_ibus_hkrime_settings.lookup_table_orientation != IBUS_ORIENTATION_VERTICAL);
    gchar* rows[9];
    rows[0] = g_strdup_printf("%s 繁体输出（当前%s）", (f & HK_FLAG_TRADITIONAL) ? "✓" : "○",
                              (f & HK_FLAG_TRADITIONAL) ? "繁体" : "简体");
    rows[1] = g_strdup_printf("%s Emoji 联想", (f & HK_FLAG_EMOJI) ? "✓" : "○");
    rows[2] = g_strdup_printf("%s 颜文字联想", (f & HK_FLAG_KAOMOJI) ? "✓" : "○");
    rows[3] = g_strdup_printf("%s 中英混输", (f & HK_FLAG_ENGLISH_MIX) ? "✓" : "○");
    const char* pm_label = g_strcmp0(g_hkrime_predict_mode, "auto") == 0 ? "自动弹窗"
                           : (g_strcmp0(g_hkrime_predict_mode, "tab") == 0 ? "Tab 触发" : "关闭");
    rows[4] = g_strdup_printf("长句联想：%s", pm_label);
    rows[5] = g_strdup_printf("候选窗排列：%s", horiz ? "横排" : "竖排");
    rows[6] = g_strdup_printf("每页候选数：%u 个", g_hkrime_page_size);
    rows[7] = g_strdup_printf("候选拼音提示：%s", comment_mode_label(g_ibus_hkrime_settings.comment_mode));
    rows[8] = g_strdup_printf("输入框内显示：%s", inline_mode_label());
    for (guint i = 0; i < 9; ++i) {
      ibus_lookup_table_append_candidate(self->table, ibus_text_new_from_string(rows[i]));
      g_free(rows[i]);
      gchar lbl[4];
      g_snprintf(lbl, sizeof(lbl), "%u", item_idx + 1);
      ibus_lookup_table_set_label(self->table, item_idx, ibus_text_new_from_string(lbl));
      item_idx++;
    }
  } else if (self->menu_tab == 2) {
    // Tab 2: 主题 (8 built-in schemes + user themes from ~/.config/ibus/hkrime/themes/*.json)
    for (guint i = 0; i < 8 && item_idx < 9; ++i) {
      g_strlcpy(self->menu_theme_ids[self->menu_theme_count], kQuickMenuThemeIds[i],
                sizeof(self->menu_theme_ids[0]));
      self->menu_theme_count++;
      gboolean active = !strcmp(g_ibus_hkrime_settings.color_scheme_id, kQuickMenuThemeIds[i]);
      gchar* line = g_strdup_printf("%s%s", kQuickMenuThemeNames[i], active ? "  ✓ 当前" : "");
      ibus_lookup_table_append_candidate(self->table, ibus_text_new_from_string(line));
      g_free(line);
      gchar lbl[4];
      g_snprintf(lbl, sizeof(lbl), "%u", item_idx + 1);
      ibus_lookup_table_set_label(self->table, item_idx, ibus_text_new_from_string(lbl));
      item_idx++;
    }
    gchar* themes_dir = g_build_filename(hkrime_user_data_dir(), "themes", NULL);
    GDir* dir = g_dir_open(themes_dir, 0, NULL);
    if (dir) {
      const gchar* fname;
      while ((fname = g_dir_read_name(dir)) != NULL && item_idx < 9 && self->menu_theme_count < 16) {
        if (!g_str_has_suffix(fname, ".json")) continue;
        gchar* stem = g_strndup(fname, strlen(fname) - 5);
        g_strlcpy(self->menu_theme_ids[self->menu_theme_count], stem,
                  sizeof(self->menu_theme_ids[0]));
        self->menu_theme_count++;
        gboolean active = !strcmp(g_ibus_hkrime_settings.color_scheme_id, stem);
        gchar* line = g_strdup_printf("%s (自定义)%s", stem, active ? "  ✓ 当前" : "");
        ibus_lookup_table_append_candidate(self->table, ibus_text_new_from_string(line));
        g_free(line);
        g_free(stem);
        gchar lbl[4];
        g_snprintf(lbl, sizeof(lbl), "%u", item_idx + 1);
        ibus_lookup_table_set_label(self->table, item_idx, ibus_text_new_from_string(lbl));
        item_idx++;
      }
      g_dir_close(dir);
    }
    g_free(themes_dir);
  } else {
    // Tab 3: 说明
    static const char* kGuide[7] = {
      "单击 Shift 切换中 / 英文",
      "横排 ←→ 选词 ↑↓ 翻页；竖排 ↑↓ 选词 ←→ 翻页",
      "符号与表情：Ctrl+Alt+,",
      "剪切板历史：Ctrl+Alt+.",
      "手写输入板：Ctrl+Alt+; / Ctrl+Alt+H",
      "快捷菜单：Ctrl+Alt+/ / F4",
      "打开 HKRIME 设置…",
    };
    for (guint i = 0; i < 7; ++i) {
      ibus_lookup_table_append_candidate(self->table, ibus_text_new_from_string(kGuide[i]));
      gchar lbl[4];
      g_snprintf(lbl, sizeof(lbl), "%u", item_idx + 1);
      ibus_lookup_table_set_label(self->table, item_idx, ibus_text_new_from_string(lbl));
      item_idx++;
    }
  }

  self->menu_count = item_idx;
  if (self->menu_cursor >= self->menu_count) self->menu_cursor = 0;
  ibus_lookup_table_set_page_size(self->table, self->menu_count > 0 ? self->menu_count : 5);
  ibus_lookup_table_set_cursor_pos(self->table, self->menu_cursor);

  const char* header =
      (self->menu_tab == 0) ? "[方案] 开关 主题 说明\t←→切页 · Space启停" :
      (self->menu_tab == 1) ? "方案 [开关] 主题 说明\t←→切页 · 1-8切换" :
      (self->menu_tab == 2) ? "方案 开关 [主题] 说明\t←→切页 · 1-9换色" :
                              "方案 开关 主题 [说明]\t←→切页 · Esc关闭";
  IBusText* aux = ibus_text_new_from_string(header);
  ibus_engine_update_auxiliary_text((IBusEngine*)self, aux, TRUE);
  self->aux_visible = TRUE;
  if (self->preedit_visible) {
    ibus_engine_hide_preedit_text((IBusEngine*)self);
    self->preedit_visible = FALSE;
  }
  ibus_engine_update_lookup_table((IBusEngine*)self, self->table, TRUE);
  self->lookup_visible = TRUE;
}

static void activate_quick_menu_item(IBusHkrimeEngine* self, guint idx, gboolean is_space) {
  if (!self->menu_open || idx >= self->menu_count || !self->session) return;

  if (self->menu_tab == 0) {
    if (idx >= self->menu_schema_count) return;
    const char* sid = self->menu_schema_ids[idx];
    if (is_space) {
      gboolean was_en = hkrime_schema_enabled(sid);
      hkrime_set_schema_enabled(sid, !was_en);
      render_quick_menu(self);
      return;
    }
    if (!hkrime_schema_enabled(sid)) hkrime_set_schema_enabled(sid, TRUE);
    self->menu_open = FALSE;
    ibus_hkrime_hide_ui(self);
    if (sid && *sid && strcmp(self->current_schema, sid) != 0) {
      if (hk_session_select_schema(self->session, sid)) {
        g_strlcpy(self->current_schema, sid, sizeof(self->current_schema));
        hkrime_apply_preferences(self->session, sid);
        hkrime_remember_schema(sid);
        self->page_offset = 0;
        self->cursor_in_page = 0;
        refresh_idle_trim_schedule(TRUE);
      } else {
        request_redeploy();
      }
    }
    ibus_hkrime_engine_update(self);
    return;
  }

  if (self->menu_tab == 1) {
    uint32_t f = hk_session_get_flags(self->session);
    switch (idx) {
      case 0: {
        gboolean next = !(f & HK_FLAG_TRADITIONAL);
        hk_session_set_flags(self->session, HK_FLAG_TRADITIONAL, next ? HK_FLAG_TRADITIONAL : 0);
        hkrime_save_input_bool("traditional", next);
        break;
      }
      case 1: {
        gboolean next = !(f & HK_FLAG_EMOJI);
        hk_session_set_flags(self->session, HK_FLAG_EMOJI, next ? HK_FLAG_EMOJI : 0);
        hkrime_save_input_bool("emoji", next);
        break;
      }
      case 2: {
        gboolean next = !(f & HK_FLAG_KAOMOJI);
        hk_session_set_flags(self->session, HK_FLAG_KAOMOJI, next ? HK_FLAG_KAOMOJI : 0);
        hkrime_save_input_bool("kaomoji", next);
        break;
      }
      case 3: {
        gboolean next = !(f & HK_FLAG_ENGLISH_MIX);
        hk_session_set_flags(self->session, HK_FLAG_ENGLISH_MIX, next ? HK_FLAG_ENGLISH_MIX : 0);
        hkrime_save_input_bool("english_mix", next);
        break;
      }
      case 4: {
        const char* next_mode = g_strcmp0(g_hkrime_predict_mode, "off") == 0 ? "tab"
                                : (g_strcmp0(g_hkrime_predict_mode, "tab") == 0 ? "auto" : "off");
        gboolean auto_on = (g_strcmp0(next_mode, "auto") == 0);
        hk_session_set_flags(self->session, HK_FLAG_PREDICT, auto_on ? HK_FLAG_PREDICT : 0);
        hkrime_save_input_str("predict_mode", next_mode);
        hkrime_save_input_bool("predict", auto_on);
        break;
      }
      case 5: {
        gboolean next_horiz = (g_ibus_hkrime_settings.lookup_table_orientation == IBUS_ORIENTATION_VERTICAL);
        hkrime_save_peripheral_pref("horizontal", next_horiz ? "true" : "false");
        break;
      }
      case 6: {
        guint next = (g_hkrime_page_size >= 9) ? 3 : (g_hkrime_page_size + 1);
        gchar buf[8];
        g_snprintf(buf, sizeof(buf), "%u", next);
        hkrime_save_peripheral_pref("page_size", buf);
        break;
      }
      case 7: {
        const char* next =
            (g_ibus_hkrime_settings.comment_mode == COMMENT_MODE_AUTO) ? "off" :
            (g_ibus_hkrime_settings.comment_mode == COMMENT_MODE_OFF) ? "show" : "auto";
        hkrime_save_peripheral_pref("comment_mode", next);
        break;
      }
      case 8: {
        if (!g_ibus_hkrime_settings.embed_preedit_text) {
          hkrime_save_peripheral_pref("inline_preedit", "true");
          hkrime_save_peripheral_pref("preedit_style", "preview");
        } else if (g_ibus_hkrime_settings.preedit_style == PREEDIT_STYLE_PREVIEW) {
          hkrime_save_peripheral_pref("preedit_style", "composition");
        } else {
          hkrime_save_peripheral_pref("inline_preedit", "false");
        }
        break;
      }
      default: break;
    }
    render_quick_menu(self);
    return;
  }

  if (self->menu_tab == 2) {
    if (idx < self->menu_theme_count) {
      const char* tid = self->menu_theme_ids[idx];
      hkrime_save_peripheral_pref("color_scheme", tid);
      sync_gnome_theme_gsettings(tid, g_ibus_hkrime_settings.color_mode);
      render_quick_menu(self);
    }
    return;
  }

  if (self->menu_tab == 3 && idx == 6) {
    self->menu_open = FALSE;
    ibus_hkrime_hide_ui(self);
    spawn_setup_window();
  }
}

static void ibus_hkrime_create_session(IBusHkrimeEngine* self) {
  if (!g_hk_engine) return;
  if (self->session) {
    hk_session_destroy(self->session);
    self->session = NULL;
    refresh_idle_trim_schedule(TRUE);
  }
  const char* target = hkrime_schema_enabled(self->current_schema)
      ? self->current_schema : g_hkrime_default_schema;
  if (!*target) return;
  self->session = hk_session_create(g_hk_engine, target);
  if (self->session) {
    if (target != self->current_schema)
      g_strlcpy(self->current_schema, target, sizeof(self->current_schema));
    hkrime_apply_preferences(self->session, target);
    refresh_idle_trim_schedule(FALSE);
  }
  self->page_offset = 0;
  self->cursor_in_page = 0;
}

static IBusPropList* build_schema_sub_props(IBusHkrimeEngine* self) {
  IBusPropList* sub = ibus_prop_list_new();
  if (!g_hk_engine) return sub;
  uint32_t total = hk_engine_schema_count(g_hk_engine);
  for (uint32_t i = 0; i < total; ++i) {
    const char* sid = hk_engine_schema_id(g_hk_engine, i);
    if (!sid || !*sid) continue;
    if (hk_engine_schema_desktop_support(g_hk_engine, i) == HK_DESKTOP_UNSUPPORTED) continue;
    gboolean is_cur = !strcmp(self->current_schema, sid);
    if (!is_cur && !hkrime_schema_enabled(sid)) continue;
    const char* sname = find_schema_display_name(sid);
    gchar* key = g_strdup_printf("Schema:%s", sid);
    IBusProperty* item = ibus_property_new(
        key, PROP_TYPE_RADIO,
        ibus_text_new_from_string(sname),
        NULL, NULL,
        TRUE, TRUE,
        is_cur ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED,
        NULL);
    g_free(key);
    ibus_prop_list_append(sub, item);
  }
  return sub;
}

static void ibus_hkrime_update_properties(IBusHkrimeEngine* self, const HkSnapshot* snap, gboolean force) {
  if (!self->props || !self->session || self->disabled) return;
  if (!force && !self->focused) return;
  uint32_t flags = hk_session_get_flags(self->session);
  const uint32_t relevant =
      flags & (HK_FLAG_ASCII_MODE | HK_FLAG_TRADITIONAL | HK_FLAG_EMOJI | HK_FLAG_PRIVATE_MODE);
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
  gboolean is_private = (flags & HK_FLAG_PRIVATE_MODE) != 0;

  for (guint i = 0;; ++i) {
    IBusProperty* prop = ibus_prop_list_get(self->props, i);
    if (!prop) break;
    const gchar* key = ibus_property_get_key(prop);
    if (!g_strcmp0(key, "InputMode")) {
      const char* sname = (snap && snap->schema_name && *snap->schema_name) ? snap->schema_name : "中文";
      gchar* lbl = is_ascii ? g_strdup("英文") : g_strdup_printf("%s", sname);
      ibus_property_set_label(prop, ibus_text_new_from_string(lbl));
      ibus_property_set_icon(prop, is_ascii ? (IBUS_HKRIME_ICONS_DIR "/abc.png")
                                            : (IBUS_HKRIME_ICONS_DIR "/zh.png"));
      g_free(lbl);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "SchemaMenu")) {
      IBusPropList* sub = build_schema_sub_props(self);
      ibus_property_set_sub_props(prop, sub);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "ScriptConvert")) {
      ibus_property_set_state(prop, is_trad ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "EmojiFilter")) {
      ibus_property_set_state(prop, is_emoji ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED);
      ibus_engine_update_property((IBusEngine*)self, prop);
    } else if (!g_strcmp0(key, "PrivateMode")) {
      ibus_property_set_state(prop, is_private ? PROP_STATE_CHECKED : PROP_STATE_UNCHECKED);
      ibus_engine_update_property((IBusEngine*)self, prop);
    }
  }
}

static gchar* truncate_utf8_by_width(const char* s, float max_w) {
  if (!s || !*s) return g_strdup("");
  float w = 0.0f;
  const char* cut = NULL;
  const float ellipsis_w = 12.0f;
  for (const char* p = s; *p; p = g_utf8_next_char(p)) {
    gunichar ch = g_utf8_get_char(p);
    float cw = (ch < 0x80) ? 8.5f : 15.0f;
    if (w + cw > max_w - ellipsis_w && !cut) cut = p;
    w += cw;
    if (w > max_w) {
      if (!cut) cut = p;
      gchar* prefix = g_strndup(s, (gsize)(cut - s));
      gchar* out = g_strdup_printf("%s\xE2\x80\xA6", prefix);
      g_free(prefix);
      return out;
    }
  }
  return g_strdup(s);
}

static void ibus_hkrime_engine_update(IBusHkrimeEngine* self) {
  self->menu_open = FALSE;
  if (!self->session) {
    ibus_hkrime_hide_ui(self);
    return;
  }

  guint page_size = g_hkrime_page_size;
  if (page_size < 3 || page_size > 9) page_size = 5;

  uint32_t req = self->page_offset + page_size + 1;
  if (req < 64) req = 64;
  const HkSnapshot* snap = hk_session_snapshot(self->session, req);
  if (!snap) {
    ibus_hkrime_hide_ui(self);
    return;
  }

  gboolean just_committed = FALSE;
  if (snap->commit_text && *snap->commit_text) {
    IBusText* text = ibus_text_new_from_string(snap->commit_text);
    ibus_engine_commit_text((IBusEngine*)self, text);
    self->last_commit_time_us = g_get_monotonic_time();
    just_committed = TRUE;
  }

  if (!snap->is_composing) {
    self->is_composing = FALSE;
    self->last_num_candidates = 0;
    self->last_has_more = FALSE;
    self->page_offset = 0;
    self->cursor_in_page = 0;
    clear_limit_notice(self);
    clear_footer_plugin_state(self);
    if (just_committed && try_show_predict(self)) {
      ibus_hkrime_update_properties(self, snap, FALSE);
      return;
    }
    ibus_hkrime_hide_ui(self);
    ibus_hkrime_update_properties(self, snap, FALSE);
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

  // Build page indicator: show exact "‹ 1/3 ›" when total is finite, or clean "‹ 1 ›"
  // (matching Android) when more pages exist lazily, avoiding a drifting denominator.
  const guint page_no = (self->page_offset / page_size) + 1;
  const guint page_count = snap->num_candidates == 0
      ? 1
      : (snap->num_candidates + page_size - 1) / page_size;
  gchar* page_badge = NULL;
  if (snap->has_more) {
    page_badge = g_strdup_printf("\xE2\x80\xB9 %u \xE2\x80\xBA", page_no);
  } else if (page_count > 1 || self->page_offset > 0) {
    page_badge = g_strdup_printf("\xE2\x80\xB9 %u/%u \xE2\x80\xBA", page_no, page_count);
  }

  // Clamp cursor_in_page before building candidate-aware preedit (leave Extended rows unclamped here)
  const gboolean has_extended_pre =
      (!self->plugin_pending && self->plugin_suggestion_count > 0 &&
       g_hkrime_footer_plugin.allow_commit);
  guint avail = (snap->num_candidates > self->page_offset)
      ? (snap->num_candidates - self->page_offset)
      : 0;
  guint shown = avail < page_size ? avail : page_size;
  if (!has_extended_pre && shown > 0 && self->cursor_in_page >= shown) self->cursor_in_page = 0;

  // Build preedit string dynamically for the currently highlighted candidate
  // so browsing competing-syllable single chars (e.g. `shen a` vs `she na`) immediately
  // reflects which syllable span the highlighted candidate covers.
  const gboolean preview_mode =
      (g_ibus_hkrime_settings.preedit_style == PREEDIT_STYLE_PREVIEW);
  const char* preedit_str = snap->preedit ? snap->preedit : "";
  gchar* footer_owned = NULL;
  const gboolean has_extended =
      (!self->plugin_pending && self->plugin_suggestion_count > 0 &&
       g_hkrime_footer_plugin.allow_commit);
  if (shown > 0 && self->session) {
    const uint32_t active_idx = self->page_offset +
        (self->cursor_in_page < shown ? self->cursor_in_page : 0);
    const char* cand_pre = hk_session_candidate_preedit(self->session, active_idx, preview_mode);
    if (cand_pre && *cand_pre) {
      preedit_str = cand_pre;
    }
    /* Footer is strictly read-only info: pending/notice/non-commit plugin text, or sync GlossDict */
    if (!has_extended && self->plugin_text[0]) {
      footer_owned = self->plugin_badge[0]
          ? g_strdup_printf("[%s] %s", self->plugin_badge, self->plugin_text)
          : g_strdup(self->plugin_text);
    } else {
      HkFooterResult ftr = {0};
      if (hk_session_candidate_footer(self->session, active_idx, &ftr) && ftr.text && *ftr.text) {
        footer_owned = g_strdup(ftr.text);
      }
    }
  } else if (preview_mode && snap->num_candidates > 0 && snap->candidates[0].display_text) {
    preedit_str = snap->candidates[0].display_text;
  }
  const char* active_gloss = footer_owned;

  IBusText* preedit_text = ibus_text_new_from_string(preedit_str);
  guint char_len = (guint)g_utf8_strlen(preedit_str, -1);
  if (g_ibus_hkrime_settings.embed_preedit_text) {
    ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_UNDERLINE,
                               IBUS_ATTR_UNDERLINE_SINGLE, 0, char_len);
    if (g_ibus_hkrime_settings.color_scheme) {
      ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_FOREGROUND,
                                 g_ibus_hkrime_settings.color_scheme->text_color, 0, char_len);
      ibus_text_append_attribute(preedit_text, IBUS_ATTR_TYPE_BACKGROUND,
                                 g_ibus_hkrime_settings.color_scheme->back_color, 0, char_len);
    }
    ibus_engine_update_preedit_text_with_mode((IBusEngine*)self, preedit_text,
                                              char_len, TRUE, IBUS_ENGINE_PREEDIT_CLEAR);
    self->preedit_visible = TRUE;
    if (self->limit_notice_active || page_badge || active_gloss) {
      gchar* header = NULL;
      if (self->limit_notice_active && page_badge) {
        header = g_strdup_printf("已达 %d 键上限\t%s", HKRIME_MAX_CODE_LENGTH, page_badge);
      } else if (self->limit_notice_active) {
        header = g_strdup_printf("已达 %d 键上限", HKRIME_MAX_CODE_LENGTH);
      } else if (page_badge) {
        header = g_strdup_printf("\t%s", page_badge);
      } else {
        header = g_strdup("");
      }
      gchar* combined = active_gloss ? g_strdup_printf("%s\n%s", header, active_gloss) : g_strdup(header);
      guint header_len = (guint)g_utf8_strlen(header, -1);
      g_free(header);
      IBusText* aux = ibus_text_new_from_string(combined);
      guint total = (guint)g_utf8_strlen(combined, -1);
      if (self->limit_notice_active) {
        guint badge_len = page_badge ? (guint)g_utf8_strlen(page_badge, -1) : 0;
        guint notice_end = (badge_len > 0 && header_len > badge_len + 1) ? (header_len - badge_len - 1) : header_len;
        ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0xd93025, 0, notice_end);
        if (badge_len > 0 && header_len > badge_len) {
          ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x888888, header_len - badge_len, header_len);
        }
      } else if (header_len > 0) {
        ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x888888, 0, header_len);
      }
      if (active_gloss && total > header_len) {
        ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x777777, header_len, total);
      }
      g_free(combined);
      ibus_engine_update_auxiliary_text((IBusEngine*)self, aux, TRUE);
      self->aux_visible = TRUE;
    } else if (self->aux_visible) {
      ibus_engine_hide_auxiliary_text((IBusEngine*)self);
      self->aux_visible = FALSE;
    }
  } else {
    if (self->limit_notice_active || page_badge || active_gloss) {
      g_object_ref_sink(preedit_text);
      g_object_unref(preedit_text);
      gchar* header = NULL;
      if (self->limit_notice_active && page_badge) {
        header = g_strdup_printf("%s  · 已达 %d 键上限\t%s",
                                 preedit_str, HKRIME_MAX_CODE_LENGTH, page_badge);
      } else if (self->limit_notice_active) {
        header = g_strdup_printf("%s  · 已达 %d 键上限",
                                 preedit_str, HKRIME_MAX_CODE_LENGTH);
      } else if (page_badge) {
        header = g_strdup_printf("%s\t%s", preedit_str, page_badge);
      } else {
        header = g_strdup(preedit_str);
      }
      gchar* combined = active_gloss ? g_strdup_printf("%s\n%s", header, active_gloss) : g_strdup(header);
      guint header_len = (guint)g_utf8_strlen(header, -1);
      g_free(header);
      IBusText* aux = ibus_text_new_from_string(combined);
      guint total = (guint)g_utf8_strlen(combined, -1);
      if (self->limit_notice_active) {
        guint badge_len = page_badge ? (guint)g_utf8_strlen(page_badge, -1) : 0;
        guint notice_end = (badge_len > 0 && header_len > badge_len + 1) ? (header_len - badge_len - 1) : header_len;
        if (notice_end > char_len) {
          ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0xd93025, char_len, notice_end);
        }
        if (badge_len > 0 && header_len > badge_len) {
          ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x888888, header_len - badge_len, header_len);
        }
      } else if (header_len > char_len) {
        ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x888888, char_len, header_len);
      }
      if (active_gloss && total > header_len) {
        ibus_text_append_attribute(aux, IBUS_ATTR_TYPE_FOREGROUND, 0x777777, header_len, total);
      }
      g_free(combined);
      ibus_engine_update_auxiliary_text((IBusEngine*)self, aux, TRUE);
    } else {
      ibus_engine_update_auxiliary_text((IBusEngine*)self, preedit_text, TRUE);
    }
    self->aux_visible = TRUE;
    if (self->preedit_visible) {
      ibus_engine_hide_preedit_text((IBusEngine*)self);
      self->preedit_visible = FALSE;
    }
  }
  g_free(page_badge);
  g_free(footer_owned);

  // Populate lookup table for current page (plus ephemeral Extended candidates if active)
  guint ext_shown = 0;
  guint normal_shown = shown;
  if (has_extended) {
    ext_shown = self->plugin_suggestion_count;
    if (ext_shown > HKRIME_FOOTER_MAX_SUGGESTIONS) ext_shown = HKRIME_FOOTER_MAX_SUGGESTIONS;
    if (normal_shown + ext_shown > 9) {
      normal_shown = (9 > ext_shown) ? (9 - ext_shown) : 0;
    }
  }
  self->ext_normal_shown = normal_shown;
  self->ext_shown = ext_shown;
  guint total_rows = normal_shown + ext_shown;
  if (total_rows > 0 && self->cursor_in_page >= total_rows) {
    self->cursor_in_page = 0;
  }

  ibus_lookup_table_clear(self->table);
  ibus_lookup_table_set_page_size(self->table, ext_shown > 0 ? total_rows : page_size);
  ibus_lookup_table_set_orientation(self->table, g_ibus_hkrime_settings.lookup_table_orientation);

  if (total_rows > 0) {
    const gboolean is_horiz =
        (g_ibus_hkrime_settings.lookup_table_orientation != IBUS_ORIENTATION_VERTICAL);
    const gint cmt_mode = g_ibus_hkrime_settings.comment_mode;
    const float max_inner_w = is_horiz ? 540.0f : 380.0f;
    const float max_item_budget = is_horiz ? 156.0f : 340.0f;
    gboolean show_cmt[9] = {0};
    float total_horiz_w = 12.0f;

    for (guint i = 0; i < normal_shown && i < 9; ++i) {
      const HkCandidate* c = &snap->candidates[self->page_offset + i];
      const char* disp = c->display_text ? c->display_text : "";
      const char* cmt = resolve_candidate_comment(c);
      float text_w = 0.0f;
      for (const char* p = disp; p && *p; p = g_utf8_next_char(p)) {
        gunichar ch = g_utf8_get_char(p);
        text_w += (ch < 0x80) ? 8.5f : 15.0f;
      }
      float cmt_w = 0.0f;
      if (cmt) {
        for (const char* p = cmt; *p; p = g_utf8_next_char(p)) {
          gunichar ch = g_utf8_get_char(p);
          cmt_w += (ch < 0x80) ? 7.0f : 11.5f;
        }
        cmt_w += 8.0f;
      }
      gboolean allow = FALSE;
      if (cmt) {
        if (cmt_mode == COMMENT_MODE_SHOW) allow = TRUE;
        else if (cmt_mode == COMMENT_MODE_AUTO) allow = (text_w + cmt_w <= max_item_budget);
      }
      show_cmt[i] = allow;
      if (is_horiz) {
        total_horiz_w += 28.0f + text_w + (allow ? cmt_w : 0.0f) + (i > 0 ? 6.0f : 0.0f);
      }
    }
    if (is_horiz && cmt_mode == COMMENT_MODE_AUTO && total_horiz_w > max_inner_w) {
      for (guint i = 0; i < normal_shown && i < 9; ++i) show_cmt[i] = FALSE;
    }

    for (guint i = 0; i < normal_shown; ++i) {
      const HkCandidate* c = &snap->candidates[self->page_offset + i];
      const char* raw_disp = c->display_text ? c->display_text : "";
      const char* raw_cmt = resolve_candidate_comment(c);
      const char* cmt = (i < 9 && show_cmt[i] && raw_cmt) ? raw_cmt : NULL;
      gchar* disp = g_strdup(raw_disp);
      gchar* item = cmt ? g_strdup_printf("%s %s", disp, cmt) : g_strdup(disp);
      IBusText* cand_text = ibus_text_new_from_string(item);
      if (cmt) {
        guint dlen = (guint)g_utf8_strlen(disp, -1);
        guint total = (guint)g_utf8_strlen(item, -1);
        ibus_text_append_attribute(cand_text, IBUS_ATTR_TYPE_FOREGROUND,
                                   0x888888, dlen + 1, total);
      }
      g_free(disp);
      g_free(item);
      ibus_lookup_table_append_candidate(self->table, cand_text);
      gchar label_buf[4];
      g_snprintf(label_buf, sizeof(label_buf), "%u", i + 1);
      ibus_lookup_table_set_label(self->table, i, ibus_text_new_from_string(label_buf));
    }
    /* Append ephemeral Extended candidates (full-width rows with badge comment, 1-9 selectable) */
    for (guint j = 0; j < ext_shown; ++j) {
      const guint row = normal_shown + j;
      const char* ext_txt = self->plugin_suggestions[j];
      gchar* badge = self->plugin_badge[0] ? g_strdup_printf("[%s]", self->plugin_badge) : NULL;
      gchar* item = badge ? g_strdup_printf("%s %s", ext_txt, badge) : g_strdup(ext_txt);
      IBusText* cand_text = ibus_text_new_from_string(item);
      if (badge) {
        guint dlen = (guint)g_utf8_strlen(ext_txt, -1);
        guint total = (guint)g_utf8_strlen(item, -1);
        ibus_text_append_attribute(cand_text, IBUS_ATTR_TYPE_FOREGROUND,
                                   0x888888, dlen + 1, total);
      }
      g_free(badge);
      g_free(item);
      ibus_lookup_table_append_candidate(self->table, cand_text);
      gchar label_buf[4];
      g_snprintf(label_buf, sizeof(label_buf), "%u", row + 1);
      ibus_lookup_table_set_label(self->table, row, ibus_text_new_from_string(label_buf));
    }
    ibus_lookup_table_set_cursor_pos(self->table, self->cursor_in_page);
    ibus_engine_update_lookup_table((IBusEngine*)self, self->table, TRUE);
    self->lookup_visible = TRUE;
  } else if (self->lookup_visible) {
    ibus_engine_hide_lookup_table((IBusEngine*)self);
    self->lookup_visible = FALSE;
  }

  ibus_hkrime_update_properties(self, snap, FALSE);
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

static gboolean ibus_hkrime_engine_process_key_event(IBusEngine* engine,
                                                   guint keyval,
                                                   guint keycode,
                                                   guint modifiers) {
  (void)keycode;
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->focused || self->disabled) return FALSE;
  if (!self->session) ibus_hkrime_create_session(self);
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
      hkrime_ibus_log("mode", "shift_toggle ascii=%d was_composing=%d",
                      (int)next_ascii, (int)self->is_composing);
      ibus_hkrime_engine_update(self);
    }
    return FALSE;
  }

  if (!is_release) {
    self->shift_lone_pending = FALSE;
  } else {
    return FALSE;
  }

  uint32_t hk_mods = translate_modifiers(modifiers);
  // Linux zero-terminal-conflict Quick Menu shortcut: F4 or Ctrl+Alt+/
  gboolean is_menu_hotkey =
      (keyval == IBUS_KEY_F4 && !(hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER))) ||
      ((hk_mods & (HK_MOD_CTRL | HK_MOD_ALT)) == (HK_MOD_CTRL | HK_MOD_ALT) &&
       !(hk_mods & (HK_MOD_SHIFT | HK_MOD_SUPER)) &&
       (keyval == IBUS_KEY_slash || keyval == IBUS_KEY_question));
  if (is_menu_hotkey) {
    if (self->menu_open) {
      self->menu_open = FALSE;
      ibus_hkrime_hide_ui(self);
      return TRUE;
    }
    if (!g_ibus_hkrime_settings.quick_menu) {
      return FALSE;
    }
    if (self->is_composing) {
      hk_session_reset(self->session);
      self->is_composing = FALSE;
      self->page_offset = 0;
      self->cursor_in_page = 0;
      clear_limit_notice(self);
    }
    self->menu_open = TRUE;
    self->menu_tab = 0;
    self->menu_cursor = 0;
    self->menu_schema_count = 0;
    render_quick_menu(self);
    return TRUE;
  }

  if (self->menu_open) {
    if (keyval == IBUS_KEY_Escape) {
      self->menu_open = FALSE;
      ibus_hkrime_hide_ui(self);
      return TRUE;
    }
    gboolean tab_prev = (keyval == IBUS_KEY_Left || keyval == IBUS_KEY_bracketleft ||
                         keyval == IBUS_KEY_ISO_Left_Tab ||
                         (keyval == IBUS_KEY_Tab && (hk_mods & HK_MOD_SHIFT)));
    gboolean tab_next = (keyval == IBUS_KEY_Right || keyval == IBUS_KEY_bracketright ||
                         (keyval == IBUS_KEY_Tab && !(hk_mods & HK_MOD_SHIFT)));
    if (tab_prev || tab_next) {
      self->menu_tab = (self->menu_tab + (tab_next ? 1 : 3)) % 4;
      self->menu_cursor = 0;
      render_quick_menu(self);
      return TRUE;
    }
    if (keyval == IBUS_KEY_Down) {
      if (self->menu_count > 0) {
        self->menu_cursor = (self->menu_cursor + 1) % self->menu_count;
        render_quick_menu(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_Up) {
      if (self->menu_count > 0) {
        self->menu_cursor = (self->menu_cursor + self->menu_count - 1) % self->menu_count;
        render_quick_menu(self);
      }
      return TRUE;
    }
    if (keyval == IBUS_KEY_space || keyval == IBUS_KEY_Return || keyval == IBUS_KEY_KP_Enter) {
      activate_quick_menu_item(self, self->menu_cursor, keyval == IBUS_KEY_space);
      return TRUE;
    }
    if (keyval >= '1' && keyval <= '9' && !(hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER | HK_MOD_SHIFT))) {
      guint idx = (guint)(keyval - '1');
      if (idx < self->menu_count) {
        activate_quick_menu_item(self, idx, FALSE);
        return TRUE;
      }
    }
    self->menu_open = FALSE;
    ibus_hkrime_hide_ui(self);
  }

  // Linux zero-terminal-conflict tool panel shortcuts (Ctrl+Alt+ , / . / ; / H)
  if ((hk_mods & (HK_MOD_CTRL | HK_MOD_ALT)) == (HK_MOD_CTRL | HK_MOD_ALT) &&
      !(hk_mods & (HK_MOD_SHIFT | HK_MOD_SUPER))) {
    if (keyval == IBUS_KEY_semicolon || keyval == IBUS_KEY_colon ||
        keyval == IBUS_KEY_h || keyval == IBUS_KEY_H) {
      spawn_handwriting_pad();
      return TRUE;
    }
    if (keyval == IBUS_KEY_comma || keyval == IBUS_KEY_less) {
      spawn_symbols_panel();
      return TRUE;
    }
    if (keyval == IBUS_KEY_period || keyval == IBUS_KEY_greater) {
      spawn_clipboard_panel();
      return TRUE;
    }
  }
  // Shift+Delete / Ctrl+Delete while composing deletes highlighted user candidate.
  if (self->is_composing && keyval == IBUS_KEY_Delete &&
      (hk_mods & (HK_MOD_SHIFT | HK_MOD_CTRL))) {
    uint32_t idx = self->page_offset + self->cursor_in_page;
    const HkSnapshot* snap = hk_session_snapshot(self->session, idx + 1);
    if (snap && idx < snap->num_candidates) {
      const HkCandidate* c = &snap->candidates[idx];
      if (c->reading && c->raw_text &&
          hk_session_delete_candidate(self->session, c->reading, c->raw_text)) {
        self->page_offset = 0;
        self->cursor_in_page = 0;
        ibus_hkrime_engine_update(self);
        return TRUE;
      }
    }
    return TRUE;
  }
  if (hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER)) {
    return FALSE;
  }

  if (self->predict_active && !self->is_composing && !self->menu_open) {
    const gboolean no_mods = !(hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER | HK_MOD_SHIFT));
    const gboolean is_vert =
        (g_ibus_hkrime_settings.lookup_table_orientation != IBUS_ORIENTATION_HORIZONTAL);
    if (keyval == IBUS_KEY_Escape || keyval == IBUS_KEY_BackSpace) {
      clear_predict_state(self);
      ibus_hkrime_hide_ui(self);
      return TRUE;
    }
    if (no_mods && ((is_vert && keyval == IBUS_KEY_Down) || (!is_vert && keyval == IBUS_KEY_Right) ||
                    keyval == IBUS_KEY_Tab)) {
      self->predict_cursor = (self->predict_cursor + 1) % self->predict_count;
      render_predict_panel(self);
      return TRUE;
    }
    if (no_mods && ((is_vert && keyval == IBUS_KEY_Up) || (!is_vert && keyval == IBUS_KEY_Left))) {
      self->predict_cursor = (self->predict_cursor + self->predict_count - 1) % self->predict_count;
      render_predict_panel(self);
      return TRUE;
    }
    if (no_mods && (keyval == IBUS_KEY_space || keyval == IBUS_KEY_Return || keyval == IBUS_KEY_KP_Enter)) {
      commit_predict_item(self, self->predict_cursor);
      return TRUE;
    }
    if (no_mods && keyval >= '1' && keyval <= '5') {
      guint pidx = (guint)(keyval - '1');
      if (pidx < self->predict_count) {
        commit_predict_item(self, pidx);
        return TRUE;
      }
    }
    /* Any other key dismisses Predict cleanly and falls through to normal input */
    clear_predict_state(self);
    ibus_hkrime_hide_ui(self);
  }

  // Aligned with Android: immediate Backspace after an accidental commit triggers
  // Session's atomic UndoLastCommit (rolls back userdb, context, neural cache, and
  // arms pre-commit neural repair inside hkrime-core).
  if (!self->is_composing && keyval == IBUS_KEY_BackSpace &&
      self->last_commit_time_us > 0) {
    hk_session_undo_last_commit(self->session);
    self->last_commit_time_us = 0;
    return FALSE;
  }
  if (!self->is_composing && keyval != IBUS_KEY_BackSpace) {
    self->last_commit_time_us = 0;
  }

  // Aligned with Android Hardware Keyboard Mode (HardwareKeyboardController.kt +
  // UnifiedHardwareCandidateSource):
  // - PageDown / = / ] -> next page; PageUp / - / [ -> prev page
  // - Vertical layout: Up/Down move highlight (cross-page), Left/Right page prev/next
  // - Horizontal layout: Left/Right move highlight (cross-page), Up/Down page prev/next
  // - Space selects highlighted slot; 1-9 selects slot on current page
  if (self->is_composing && !(hk_mods & HK_MOD_SHIFT) &&
      !hk_session_is_awaiting_tone(self->session)) {
    guint page_size = g_hkrime_page_size;
    if (page_size < 3 || page_size > 9) page_size = 5;
    const gboolean is_vertical =
        (g_ibus_hkrime_settings.lookup_table_orientation != IBUS_ORIENTATION_HORIZONTAL);

    // Aligned with Android HardwareKeyboardController & Windows hkrime-win:
    // PageUp/PageDown, -/=, [/], and arrows turn pages while composing (never interrupt with 【】).
    gboolean want_next_page =
        (keyval == IBUS_KEY_Page_Down || keyval == IBUS_KEY_equal ||
         keyval == IBUS_KEY_bracketright ||
         (is_vertical ? (keyval == IBUS_KEY_Right) : (keyval == IBUS_KEY_Down)));
    gboolean minus_for_paging =
        (keyval == IBUS_KEY_minus && !hk_session_uses_key(self->session, '-'));
    gboolean want_prev_page =
        (keyval == IBUS_KEY_Page_Up || minus_for_paging ||
         keyval == IBUS_KEY_bracketleft ||
         (is_vertical ? (keyval == IBUS_KEY_Left) : (keyval == IBUS_KEY_Up)));
    gboolean want_next_cand =
        is_vertical ? (keyval == IBUS_KEY_Down) : (keyval == IBUS_KEY_Right);
    gboolean want_prev_cand =
        is_vertical ? (keyval == IBUS_KEY_Up) : (keyval == IBUS_KEY_Left);

    if (want_next_page) {
      if (self->last_num_candidates > self->page_offset + page_size || self->last_has_more) {
        clear_footer_plugin_state(self);
        self->page_offset += page_size;
        self->cursor_in_page = 0;
        ibus_hkrime_engine_update(self);
      }
      return TRUE;
    }
    if (want_prev_page) {
      if (self->page_offset >= page_size) {
        clear_footer_plugin_state(self);
        self->page_offset -= page_size;
        self->cursor_in_page = 0;
        ibus_hkrime_engine_update(self);
      }
      return TRUE;
    }
    if (want_next_cand) {
      guint avail = (self->last_num_candidates > self->page_offset)
          ? (self->last_num_candidates - self->page_offset)
          : 0;
      guint shown = avail < page_size ? avail : page_size;
      guint total_rows = self->ext_shown > 0 ? (self->ext_normal_shown + self->ext_shown) : shown;
      if (self->cursor_in_page + 1 < total_rows) {
        if (self->ext_shown == 0) clear_footer_plugin_state(self);
        self->cursor_in_page++;
        ibus_hkrime_engine_update(self);
      } else if (self->last_num_candidates > self->page_offset + page_size || self->last_has_more) {
        clear_footer_plugin_state(self);
        self->page_offset += page_size;
        self->cursor_in_page = 0;
        ibus_hkrime_engine_update(self);
      }
      return TRUE;
    }
    if (want_prev_cand) {
      if (self->cursor_in_page > 0) {
        if (self->ext_shown == 0) clear_footer_plugin_state(self);
        self->cursor_in_page--;
        ibus_hkrime_engine_update(self);
      } else if (self->page_offset >= page_size) {
        clear_footer_plugin_state(self);
        self->page_offset -= page_size;
        self->cursor_in_page = page_size - 1;
        ibus_hkrime_engine_update(self);
      }
      return TRUE;
    }
    /* Built-in on-device Smart Compose via Tab while composing (only when predict_mode == "tab"):
       for non-ASCII (Chinese) candidates, dynamically inserts full-sentence completions into
       the current candidate popup; pure-ASCII tool triggers (e.g. ip/mem/bat) fall through
       to the RFC-0003 footer plugin below. */
    if (keyval == IBUS_KEY_Tab &&
        !(hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER | HK_MOD_SHIFT)) &&
        !hk_session_is_awaiting_tone(self->session) &&
        g_strcmp0(g_hkrime_predict_mode, "tab") == 0) {
      const uint32_t active_idx = self->page_offset +
          (self->ext_shown > 0 && self->cursor_in_page >= self->ext_normal_shown
               ? 0 : self->cursor_in_page);
      const HkSnapshot* snap = hk_session_snapshot(self->session, active_idx + 1);
      if (snap && active_idx < snap->num_candidates &&
          snap->candidates[active_idx].raw_text && snap->candidates[active_idx].raw_text[0]) {
        const char* base_text = snap->candidates[active_idx].raw_text;
        gboolean has_non_ascii = FALSE;
        for (const unsigned char* p = (const unsigned char*)base_text; *p; ++p) {
          if (*p >= 0x80) { has_non_ascii = TRUE; break; }
        }
        if (has_non_ascii) {
          const char* items[4] = {NULL};
          const uint32_t n = hk_session_predict_for_text(self->session, base_text, items, 3);
          if (n > 0) {
            self->plugin_pending = FALSE;
            self->plugin_suggestion_count = 0;
            g_strlcpy(self->plugin_badge, "联想", sizeof(self->plugin_badge));
            self->plugin_text[0] = '\0';
            self->plugin_commit_text[0] = '\0';
            for (uint32_t i = 0; i < n && self->plugin_suggestion_count < HKRIME_FOOTER_MAX_SUGGESTIONS; ++i) {
              if (!items[i] || !items[i][0]) continue;
              g_snprintf(self->plugin_suggestions[self->plugin_suggestion_count],
                         sizeof(self->plugin_suggestions[0]), "%s%s", base_text, items[i]);
              self->plugin_suggestion_count++;
            }
            if (self->plugin_suggestion_count > 0) {
              ibus_hkrime_engine_update(self);
              return TRUE;
            }
          }
        }
      }
    }
    /* RFC-0003: Explicit trigger key (default Tab) fires async plugin query and inserts Extended rows */
    if (g_hkrime_footer_plugin.enabled && g_hkrime_footer_plugin.socket_path[0] &&
        !(hk_mods & (HK_MOD_CTRL | HK_MOD_ALT | HK_MOD_SUPER | HK_MOD_SHIFT)) &&
        ((!g_ascii_strcasecmp(g_hkrime_footer_plugin.trigger_key, "tab") &&
          keyval == IBUS_KEY_Tab) ||
         (!g_ascii_strcasecmp(g_hkrime_footer_plugin.trigger_key, "f2") &&
          keyval == IBUS_KEY_F2)) &&
        !hk_session_is_awaiting_tone(self->session)) {
      const uint32_t active_idx = self->page_offset +
          (self->ext_shown > 0 && self->cursor_in_page >= self->ext_normal_shown
               ? 0 : self->cursor_in_page);
      HkCandidateContext ctx = {0};
      if (hk_session_candidate_context(self->session, active_idx, &ctx) && !ctx.is_private) {
        const uint64_t gen = ++self->plugin_req_gen;
        self->plugin_pending = TRUE;
        self->plugin_suggestion_count = 0;
        self->ext_shown = 0;
        g_strlcpy(self->plugin_text, "处理中…", sizeof(self->plugin_text));
        g_strlcpy(self->plugin_badge, "工具", sizeof(self->plugin_badge));
        self->plugin_commit_text[0] = '\0';
        hkrime_footer_plugin_query_async(
            g_hkrime_footer_plugin.socket_path,
            g_hkrime_footer_plugin.timeout_ms,
            gen, &ctx, on_footer_plugin_reply,
            g_object_ref(self), g_object_unref);
        ibus_hkrime_engine_update(self);
        return TRUE;
      }
    }
    /* Space or Return on a highlighted Extended row commits it directly */
    if (self->ext_shown > 0 && self->cursor_in_page >= self->ext_normal_shown &&
        (keyval == IBUS_KEY_space || keyval == IBUS_KEY_Return || keyval == IBUS_KEY_KP_Enter)) {
      commit_extended_candidate(self, self->cursor_in_page - self->ext_normal_shown);
      return TRUE;
    }
    /* Digit keys 1..9: select normal candidate or in-page Extended candidate (reset to 1..page_size on page turn) */
    if (keyval >= '1' && keyval <= '9') {
      guint idx = (guint)(keyval - '1');
      if (self->ext_shown > 0 && idx >= self->ext_normal_shown &&
          idx < self->ext_normal_shown + self->ext_shown) {
        commit_extended_candidate(self, idx - self->ext_normal_shown);
        return TRUE;
      }
      guint max_normal = self->ext_shown > 0 ? self->ext_normal_shown : page_size;
      clear_footer_plugin_state(self);
      if (idx < max_normal) {
        const uint32_t target = self->page_offset + idx;
        const gint64 t0_us = g_get_monotonic_time();
        const bool ok = hk_session_select_candidate(self->session, target);
        const gint64 t1_us = g_get_monotonic_time();
        if (ok) {
          self->page_offset = 0;
          self->cursor_in_page = 0;
          ibus_hkrime_engine_update(self);
        }
        const gint64 t2_us = g_get_monotonic_time();
        hkrime_ibus_log("select", "src=digit idx=%u ok=%d composing=%d sel=%.2f upd=%.2f ms=%.2f",
                        target, (int)ok, (int)self->is_composing,
                        (double)(t1_us - t0_us) / 1000.0,
                        (double)(t2_us - t1_us) / 1000.0,
                        (double)(t2_us - t0_us) / 1000.0);
      }
      return TRUE;
    }
    /* Any other non-modifier composing key clears ephemeral Extended / Footer state */
    if (keyval != IBUS_KEY_Control_L && keyval != IBUS_KEY_Control_R &&
        keyval != IBUS_KEY_Shift_L && keyval != IBUS_KEY_Shift_R &&
        keyval != IBUS_KEY_Alt_L && keyval != IBUS_KEY_Alt_R &&
        keyval != IBUS_KEY_Super_L && keyval != IBUS_KEY_Super_R &&
        keyval != IBUS_KEY_Meta_L && keyval != IBUS_KEY_Meta_R &&
        keyval != IBUS_KEY_Caps_Lock) {
      clear_footer_plugin_state(self);
    }
    if (keyval == IBUS_KEY_space) {
      const uint32_t target = self->page_offset + self->cursor_in_page;
      const gint64 t0_us = g_get_monotonic_time();
      const bool ok = hk_session_select_candidate(self->session, target);
      const gint64 t1_us = g_get_monotonic_time();
      if (ok) {
        self->page_offset = 0;
        self->cursor_in_page = 0;
        ibus_hkrime_engine_update(self);
      }
      const gint64 t2_us = g_get_monotonic_time();
      hkrime_ibus_log("select", "src=space idx=%u ok=%d composing=%d sel=%.2f upd=%.2f ms=%.2f",
                      target, (int)ok, (int)self->is_composing,
                      (double)(t1_us - t0_us) / 1000.0,
                      (double)(t2_us - t1_us) / 1000.0,
                      (double)(t2_us - t0_us) / 1000.0);
      return TRUE;
    }
  }

  // Aligned with Android CompositionInput.MAX_CODE_LENGTH (48) + showLimitNotice (1600ms).
  if (self->is_composing &&
      ((keyval >= 'a' && keyval <= 'z') || keyval == '\'') &&
      !(hk_mods & (HK_MOD_SHIFT | HK_MOD_CAPS))) {
    const HkSnapshot* snap = hk_session_snapshot(self->session, 1);
    const char* raw = (snap && snap->raw_input) ? snap->raw_input : "";
    if (strlen(raw) >= HKRIME_MAX_CODE_LENGTH) {
      show_limit_notice(self);
      return TRUE;
    }
  }

  const gint64 t0_us = g_get_monotonic_time();
  bool handled = hk_session_key_event(self->session, (uint32_t)keyval, hk_mods);
  const gint64 t1_us = g_get_monotonic_time();
  if (handled) {
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_hkrime_engine_update(self);
    const gint64 t2_us = g_get_monotonic_time();
    const double key_ms = (double)(t1_us - t0_us) / 1000.0;
    const double upd_ms = (double)(t2_us - t1_us) / 1000.0;
    hkrime_ibus_log("key", "kv=0x%x mods=0x%x handled=1 composing=%d cands=%u ms=%.2f upd=%.2f",
                    keyval, hk_mods, (int)self->is_composing, self->last_num_candidates,
                    key_ms + upd_ms, upd_ms);
    return TRUE;
  }
  if (keyval >= 0x20 && keyval <= 0x7E) {
    uint32_t fl = hk_session_get_flags(self->session);
    hkrime_ibus_log("key", "kv=0x%x mods=0x%x handled=0 ascii=%d composing=%d",
                    keyval, hk_mods, (int)((fl & HK_FLAG_ASCII_MODE) != 0), (int)self->is_composing);
  }
  // Aligned with Android HardwareKeyboardController: if a printable ASCII key
  // passes through (e.g., CapsLock uppercase), clear any stale composition cleanly.
  if (self->is_composing && keyval >= 0x20 && keyval <= 0x7E) {
    hk_session_reset(self->session);
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_hkrime_engine_update(self);
  }
  return FALSE;
}

static volatile gint g_async_flush_running = 0;
static GThread* flush_thread = NULL;

void ibus_hkrime_finish_flush(void) {
  if (flush_thread) {
    g_thread_join(flush_thread);
    flush_thread = NULL;
  }
}

static gpointer async_engine_flush_thread(gpointer data) {
  HkEngine* eng = (HkEngine*)data;
  if (eng) hk_engine_flush(eng);
  g_atomic_int_set(&g_async_flush_running, 0);
  return NULL;
}

static gboolean focus_out_boundary_cb(gpointer user_data) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)user_data;
  self->focus_out_boundary_timer = 0;
  if (self->focused) return G_SOURCE_REMOVE;
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  if (g_hk_engine && g_atomic_int_compare_and_exchange(&g_async_flush_running, 0, 1)) {
    // Keep the eviction deadline. idle_trim_cb already retries during flush.
    ibus_hkrime_finish_flush();
    flush_thread = g_thread_new("hkrime-flush", async_engine_flush_thread, g_hk_engine);
  }
  self->last_focus_id[0] = '\0';
  return G_SOURCE_REMOVE;
}

static void cancel_focus_out_boundary(IBusHkrimeEngine* self) {
  if (self->focus_out_boundary_timer) {
    g_source_remove(self->focus_out_boundary_timer);
    self->focus_out_boundary_timer = 0;
  }
}

static void ibus_hkrime_engine_focus_out(IBusEngine* engine);

static void ibus_hkrime_engine_focus_in(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (current_engine && current_engine != self && current_engine->focused)
    ibus_hkrime_engine_focus_out((IBusEngine*)current_engine);
  current_engine = self;
  self->focused = TRUE;
  const gboolean had_pending_out = (self->focus_out_boundary_timer != 0);
  cancel_focus_out_boundary(self);
  const gboolean switched_client =
      had_pending_out && self->has_focus_id && self->last_focus_id[0] != '\0' &&
      strcmp(self->last_focus_id, self->active_focus_id) != 0;
  if (switched_client && self->session) {
    hk_session_editor_boundary(self->session);
  }
  if (self->has_focus_id) {
    g_strlcpy(self->last_focus_id, self->active_focus_id, sizeof(self->last_focus_id));
  }
  hkrime_ibus_log("focus", "focus_in id=%s disabled=%d flicker=%d switched=%d",
                  self->has_focus_id ? self->active_focus_id : "(none)",
                  (int)self->disabled, (int)(had_pending_out && !switched_client),
                  (int)switched_client);
  if (self->disabled) return;
  self->props_initialized = FALSE;
  if (!self->session) {
    ibus_hkrime_create_session(self);
  } else {
    if (g_hkrime_default_schema[0] != '\0' &&
        strcmp(self->current_schema, g_hkrime_default_schema) != 0 &&
        hkrime_schema_enabled(g_hkrime_default_schema)) {
      if (hk_session_select_schema(self->session, g_hkrime_default_schema)) {
        g_strlcpy(self->current_schema, g_hkrime_default_schema, sizeof(self->current_schema));
        self->page_offset = 0;
        self->cursor_in_page = 0;
        refresh_idle_trim_schedule(TRUE);
      } else {
        request_redeploy();
      }
    }
    // Keep persistent prefs (traditional / emoji / english_mix / etc.) in sync across engine instances
    hkrime_apply_preferences(self->session, self->current_schema);
  }
  ibus_engine_register_properties(engine, self->props);
  if (self->auto_private) {
    clear_pending_commit();
  } else if (g_pending_hw_commit && !g_pending_hw_timer) {
    // Wait for the target's Wayland content type. Focus loss cancels delivery.
    g_pending_hw_timer = g_timeout_add(120, flush_pending_hw_commit_cb, self);
  }
  ibus_hkrime_engine_update(self);
}

static void ibus_hkrime_engine_focus_out(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  hkrime_ibus_log("focus", "focus_out id=%s was_composing=%d",
                  self->has_focus_id ? self->active_focus_id : "(none)", (int)self->is_composing);
  if (self->has_focus_id) {
    g_strlcpy(self->last_focus_id, self->active_focus_id, sizeof(self->last_focus_id));
  }
  if (current_engine == self && g_pending_hw_timer) clear_pending_commit();
  self->focused = FALSE;
  self->has_focus_id = FALSE;
  self->active_focus_id[0] = '\0';
  self->auto_private = FALSE;
  self->shift_lone_pending = FALSE;
  self->last_commit_time_us = 0;
  self->is_composing = FALSE;
  self->page_offset = 0;
  self->cursor_in_page = 0;
  self->menu_open = FALSE;
  clear_limit_notice(self);
  if (self->session) {
    // Clear any uncommitted composing buffer immediately so a quick FocusOut->FocusIn
    // never resurrects stale preedit/candidates, while preserving preceding_text_ and
    // undo context until the debounce timer confirms a real focus loss.
    hk_session_reset(self->session);
  }
  ibus_hkrime_hide_ui(self);
  // Debounce editor_boundary + flush so 1ms Wayland focus_out->focus_in flickers
  // within the same client do not wipe preceding context or thrash disk I/O.
  cancel_focus_out_boundary(self);
  self->focus_out_boundary_timer =
      g_timeout_add(HKRIME_FOCUS_DEBOUNCE_MS, focus_out_boundary_cb, self);
}

#if IBUS_CHECK_VERSION(1, 5, 29)
static void ibus_hkrime_engine_focus_in_id(IBusEngine* engine,
                                           const gchar* object_path,
                                           const gchar* client) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  // FocusInId(new) may arrive before FocusOutId(old).
  if (self->focused && self->has_focus_id && g_strcmp0(self->active_focus_id, object_path))
    ibus_hkrime_engine_focus_out(engine);
  self->has_focus_id = (object_path && *object_path);
  if (self->has_focus_id) {
    g_strlcpy(self->active_focus_id, object_path, sizeof(self->active_focus_id));
  } else {
    self->active_focus_id[0] = '\0';
  }
  hkrime_ibus_log("focus", "focus_in_id path=%s client=%s",
                  object_path ? object_path : "(null)", client ? client : "(null)");
  ibus_hkrime_engine_focus_in(engine);
}

static void ibus_hkrime_engine_focus_out_id(IBusEngine* engine,
                                            const gchar* object_path) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  // Wayland text-input-v3 can deliver stale focus_out_id(old_client) AFTER focus_in_id(new_client).
  // Ignore mismatched focus_out_id so the newly focused client never loses focus or its candidate popup.
  if (self->has_focus_id && object_path && *object_path &&
      strcmp(self->active_focus_id, object_path) != 0) {
    hkrime_ibus_log("focus", "focus_out_id IGNORED stale=%s active=%s",
                    object_path, self->active_focus_id);
    return;
  }
  hkrime_ibus_log("focus", "focus_out_id path=%s", object_path ? object_path : "(null)");
  ibus_hkrime_engine_focus_out(engine);
}
#endif

static void ibus_hkrime_engine_set_cursor_location(IBusEngine* engine,
                                                   gint x, gint y, gint w, gint h) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (self->is_composing) {
    hkrime_ibus_log("cursor", "rect=(%d,%d %dx%d) focused=%d", x, y, w, h, (int)self->focused);
  }
}

static void ibus_hkrime_engine_reset(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  self->is_composing = FALSE;
  self->last_commit_time_us = 0;
  self->page_offset = 0;
  self->cursor_in_page = 0;
  self->menu_open = FALSE;
  clear_limit_notice(self);
  ibus_hkrime_hide_ui(self);
}

static void ibus_hkrime_engine_set_content_type(IBusEngine* engine,
                                              guint purpose,
                                              guint hints) {
  (void)hints;
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  self->auto_private = (purpose == IBUS_INPUT_PURPOSE_PASSWORD ||
                        purpose == IBUS_INPUT_PURPOSE_PIN);
  if (self == current_engine && self->auto_private) clear_pending_commit();
  if (self->session) {
    gboolean priv = self->auto_private || self->manual_private;
    hk_session_set_flags(self->session, HK_FLAG_PRIVATE_MODE,
                         priv ? HK_FLAG_PRIVATE_MODE : 0);
  }
}

static void ibus_hkrime_engine_enable(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->disabled) return;
  self->disabled = FALSE;
  if (self->focused) ibus_hkrime_engine_focus_in(engine);
}

static void ibus_hkrime_engine_disable(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (self == current_engine) clear_pending_commit();
  self->disabled = TRUE;
  self->is_composing = FALSE;
  self->last_commit_time_us = 0;
  self->menu_open = FALSE;
  self->shift_lone_pending = FALSE;
  self->page_offset = 0;
  self->cursor_in_page = 0;
  cancel_focus_out_boundary(self);
  clear_limit_notice(self);
  clear_footer_plugin_state(self);
  if (self->session) {
    hk_session_editor_boundary(self->session);
  }
  if (g_hk_engine) {
    hk_engine_flush(g_hk_engine);
  }
  ibus_hkrime_hide_ui(self);
}

static void ibus_hkrime_engine_page_up(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible || self->menu_open) return;
  guint page_size = g_hkrime_page_size;
  if (self->page_offset >= page_size) {
    clear_footer_plugin_state(self);
    self->page_offset -= page_size;
    self->cursor_in_page = 0;
    ibus_hkrime_engine_update(self);
  }
}

static void ibus_hkrime_engine_page_down(IBusEngine* engine) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible || self->menu_open) return;
  guint page_size = g_hkrime_page_size;
  if (self->last_num_candidates <= self->page_offset + page_size && !self->last_has_more)
    return;
  clear_footer_plugin_state(self);
  self->page_offset += page_size;
  self->cursor_in_page = 0;
  ibus_hkrime_engine_update(self);
}

static void ibus_hkrime_engine_candidate_clicked(IBusEngine* engine,
                                               guint index,
                                               guint button,
                                               guint state) {
  (void)button;
  (void)state;
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->focused || self->disabled || !self->lookup_visible) return;
  if (self->menu_open) {
    activate_quick_menu_item(self, index, FALSE);
    return;
  }
  if (self->predict_active && index < self->predict_count) {
    commit_predict_item(self, index);
    return;
  }
  if (self->ext_shown > 0 && index >= self->ext_normal_shown &&
      index < self->ext_normal_shown + self->ext_shown) {
    commit_extended_candidate(self, index - self->ext_normal_shown);
    return;
  }
  guint max_normal = self->ext_shown > 0 ? self->ext_normal_shown : g_hkrime_page_size;
  clear_footer_plugin_state(self);
  if (!self->session || index >= max_normal ||
      self->page_offset + index >= self->last_num_candidates) return;
  const uint32_t target = self->page_offset + index;
  const gint64 t0_us = g_get_monotonic_time();
  const bool ok = hk_session_select_candidate(self->session, target);
  const gint64 t1_us = g_get_monotonic_time();
  if (ok) {
    self->page_offset = 0;
    self->cursor_in_page = 0;
    ibus_hkrime_engine_update(self);
  }
  const gint64 t2_us = g_get_monotonic_time();
  hkrime_ibus_log("select", "src=click idx=%u ok=%d composing=%d sel=%.2f upd=%.2f ms=%.2f",
                  target, (int)ok, (int)self->is_composing,
                  (double)(t1_us - t0_us) / 1000.0,
                  (double)(t2_us - t1_us) / 1000.0,
                  (double)(t2_us - t0_us) / 1000.0);
}

static gboolean deploy_pending = FALSE;
static guint g_idle_trim_timer = 0;

void ibus_hkrime_cancel_idle_trim(void) {
  if (g_idle_trim_timer) {
    g_source_remove(g_idle_trim_timer);
    g_idle_trim_timer = 0;
  }
}

static void schedule_idle_trim_delay(uint64_t delay_ms);

static gboolean idle_trim_cb(gpointer user_data) {
  (void)user_data;
  g_idle_trim_timer = 0;
  if (!g_hk_engine) return G_SOURCE_REMOVE;
  // Defer eviction while async flush or engine deployment is in flight.
  if (g_atomic_int_get(&g_async_flush_running) || deploy_pending) {
    schedule_idle_trim_delay(500);
    return G_SOURCE_REMOVE;
  }
  HkTrimResult tr = {0};
  if (hk_engine_trim_idle(g_hk_engine, false, &tr)) {
    hkrime_ibus_log("evict",
                    "released=%u unmapped_dicts=%u unloaded_models=%u active=%u idle=%u next_ms=%llu",
                    tr.released_cache_refs, tr.unmapped_dicts, tr.unloaded_models,
                    tr.still_referenced, tr.remaining_idle,
                    (unsigned long long)tr.next_trim_delay_ms);
    if (tr.released_cache_refs > 0) {
      malloc_trim(0);
    }
  }
  if (tr.next_trim_delay_ms > 0) {
    schedule_idle_trim_delay(tr.next_trim_delay_ms);
  }
  return G_SOURCE_REMOVE;
}

static void schedule_idle_trim_delay(uint64_t delay_ms) {
  ibus_hkrime_cancel_idle_trim();
  if (delay_ms == 0 || !g_hk_engine) return;
  guint ms = (delay_ms > (uint64_t)G_MAXUINT) ? G_MAXUINT : (guint)delay_ms;
  g_idle_trim_timer = g_timeout_add(ms, idle_trim_cb, NULL);
}

static void refresh_idle_trim_schedule(gboolean trim_excess_now) {
  if (!g_hk_engine) {
    ibus_hkrime_cancel_idle_trim();
    return;
  }
  if (g_atomic_int_get(&g_async_flush_running) || deploy_pending) {
    HkResourceStats st = {0};
    if (hk_engine_resource_stats(g_hk_engine, &st) && st.next_trim_delay_ms > 0) {
      schedule_idle_trim_delay(500);
    }
    return;
  }
  if (trim_excess_now) {
    HkTrimResult tr = {0};
    if (hk_engine_trim_idle(g_hk_engine, false, &tr)) {
      hkrime_ibus_log("evict",
                      "released=%u unmapped_dicts=%u unloaded_models=%u active=%u idle=%u next_ms=%llu",
                      tr.released_cache_refs, tr.unmapped_dicts, tr.unloaded_models,
                      tr.still_referenced, tr.remaining_idle,
                      (unsigned long long)tr.next_trim_delay_ms);
    }
    schedule_idle_trim_delay(tr.next_trim_delay_ms);
  } else {
    HkResourceStats st = {0};
    if (hk_engine_resource_stats(g_hk_engine, &st)) {
      schedule_idle_trim_delay(st.next_trim_delay_ms);
    }
  }
}

static void destroy_staged_engine(gpointer data) {
  hk_engine_destroy(data);
}

static void prepare_worker(GTask* task, gpointer source, gpointer dir, GCancellable* cancel) {
  (void)source;
  (void)cancel;
  GError* error = NULL;
  HkEngine* next = ibus_hkrime_prepare_engine(dir, TRUE, &error);
  if (next) g_task_return_pointer(task, next, destroy_staged_engine);
  else g_task_return_error(task, error);
}

// Only the GLib main loop touches existing sessions. The worker has prepared
// metadata and files, but has not read user dictionaries or learning caches.
static gboolean publish_when_idle(gpointer data) {
  HkEngine* next = data;
  if (g_atomic_int_get(&g_async_flush_running)) return G_SOURCE_CONTINUE;
  for (guint i = 0; g_active_engines && i < g_active_engines->len; ++i) {
    IBusHkrimeEngine* eng = g_ptr_array_index(g_active_engines, i);
    if (eng->is_composing || eng->menu_open) return G_SOURCE_CONTINUE;
  }
  ibus_hkrime_cancel_idle_trim();
  ibus_hkrime_finish_flush();
  HkEngine* old = g_hk_engine;
  gboolean ok = !old || hk_engine_flush(old);
  const guint count = g_active_engines ? g_active_engines->len : 0;
  HkSession** staged = g_new0(HkSession*, count);
  if (ok) {
    g_hk_engine = next;
    ibus_hkrime_load_settings();
    // Preflight every active target before detaching a single old session.
    for (guint i = 0; g_active_engines && i < g_active_engines->len; ++i) {
      IBusHkrimeEngine* eng = g_ptr_array_index(g_active_engines, i);
      const char* target = hkrime_schema_enabled(eng->current_schema)
          ? eng->current_schema : g_hkrime_default_schema;
      staged[i] = *target ? hk_session_create(next, target) : NULL;
      if (!staged[i]) { ok = FALSE; break; }
      hkrime_apply_preferences(staged[i], target);
    }
    if (!ok) {
      g_hk_engine = old;
      ibus_hkrime_load_settings();
    }
  }
  if (ok) {
    for (guint i = 0; g_active_engines && i < g_active_engines->len; ++i) {
      IBusHkrimeEngine* eng = g_ptr_array_index(g_active_engines, i);
      uint32_t ascii = eng->session ? hk_session_get_flags(eng->session) & HK_FLAG_ASCII_MODE : 0;
      hk_session_destroy(eng->session);
      eng->session = staged[i];
      if (!hkrime_schema_enabled(eng->current_schema))
        g_strlcpy(eng->current_schema, g_hkrime_default_schema, sizeof(eng->current_schema));
      eng->page_offset = 0;
      eng->cursor_in_page = 0;
      uint32_t priv = (eng->auto_private || eng->manual_private) ? HK_FLAG_PRIVATE_MODE : 0;
      hk_session_set_flags(eng->session, HK_FLAG_PRIVATE_MODE | HK_FLAG_ASCII_MODE, priv | ascii);
      eng->props_initialized = FALSE;
      eng->last_commit_time_us = 0;
      if (eng->focused && !eng->disabled) ibus_hkrime_engine_update(eng);
    }
    hk_engine_destroy(old);
  } else {
    for (guint i = 0; i < count; ++i) hk_session_destroy(staged[i]);
    hk_engine_destroy(next);
  }
  g_free(staged);
#ifdef __GLIBC__
  // The two generations overlap only at publication. Release old arena pages
  // once per maintenance operation, never in the keystroke/focus path.
  malloc_trim(0);
#endif
  deploy_pending = FALSE;
  refresh_idle_trim_schedule(FALSE);
  ibus_hkrime_notify(ok ? HKRIME_UPDATE_SUCCESS : HKRIME_UPDATE_FAILURE);
  return G_SOURCE_REMOVE;
}

static void prepared_cb(GObject* source, GAsyncResult* result, gpointer data) {
  (void)source;
  (void)data;
  GError* error = NULL;
  HkEngine* next = g_task_propagate_pointer(G_TASK(result), &error);
  if (!next) {
    g_warning("Dictionary maintenance failed: %s", error->message);
    g_clear_error(&error);
    deploy_pending = FALSE;
    ibus_hkrime_notify(HKRIME_UPDATE_FAILURE);
    return;
  }
  g_timeout_add(100, publish_when_idle, next);
}

static void request_redeploy(void) {
  if (deploy_pending) return;
  deploy_pending = TRUE;
  ibus_hkrime_notify(HKRIME_UPDATE_START);
  GTask* task = g_task_new(NULL, NULL, prepared_cb, NULL);
  g_task_set_task_data(task, g_strdup(hkrime_user_data_dir()), g_free);
  g_task_run_in_thread(task, prepare_worker);
  g_object_unref(task);
}

static void ibus_hkrime_engine_property_activate(IBusEngine* engine,
                                               const gchar* prop_name,
                                               guint prop_state) {
  IBusHkrimeEngine* self = (IBusHkrimeEngine*)engine;
  if (!self->session) ibus_hkrime_create_session(self);

  if (g_str_has_prefix(prop_name, "Schema:") && self->session) {
    if (prop_state != PROP_STATE_CHECKED) return;
    const char* sid = prop_name + 7;
    hkrime_ibus_log("prop", "schema_activate sid=%s cur=%s", sid, self->current_schema);
    if (*sid && strcmp(self->current_schema, sid) != 0) {
      if (hk_session_select_schema(self->session, sid)) {
        g_strlcpy(self->current_schema, sid, sizeof(self->current_schema));
        hkrime_apply_preferences(self->session, sid);
        hkrime_remember_schema(sid);
        self->page_offset = 0;
        self->cursor_in_page = 0;
        refresh_idle_trim_schedule(TRUE);
      } else {
        request_redeploy();
      }
    }
    self->props_initialized = FALSE;
    const HkSnapshot* snap = hk_session_snapshot(self->session, 0);
    ibus_hkrime_update_properties(self, snap, TRUE);
    if (self->focused) ibus_hkrime_engine_update(self);
    return;
  }

  if (!g_strcmp0(prop_name, "InputMode") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    hk_session_set_flags(self->session, HK_FLAG_ASCII_MODE,
                         (f & HK_FLAG_ASCII_MODE) ? 0 : HK_FLAG_ASCII_MODE);
    self->props_initialized = FALSE;
    ibus_hkrime_update_properties(self, hk_session_snapshot(self->session, 0), TRUE);
    if (self->focused) ibus_hkrime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "ScriptConvert") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    gboolean next = !(f & HK_FLAG_TRADITIONAL);
    hk_session_set_flags(self->session, HK_FLAG_TRADITIONAL, next ? HK_FLAG_TRADITIONAL : 0);
    hkrime_save_input_bool("traditional", next);
    self->props_initialized = FALSE;
    ibus_hkrime_update_properties(self, hk_session_snapshot(self->session, 0), TRUE);
    if (self->focused) ibus_hkrime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "EmojiFilter") && self->session) {
    uint32_t f = hk_session_get_flags(self->session);
    gboolean next = !(f & HK_FLAG_EMOJI);
    hk_session_set_flags(self->session, HK_FLAG_EMOJI, next ? HK_FLAG_EMOJI : 0);
    hkrime_save_input_bool("emoji", next);
    self->props_initialized = FALSE;
    ibus_hkrime_update_properties(self, hk_session_snapshot(self->session, 0), TRUE);
    if (self->focused) ibus_hkrime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "PrivateMode") && self->session) {
    self->manual_private = !self->manual_private;
    gboolean priv = self->auto_private || self->manual_private;
    hk_session_set_flags(self->session, HK_FLAG_PRIVATE_MODE,
                         priv ? HK_FLAG_PRIVATE_MODE : 0);
    self->props_initialized = FALSE;
    ibus_hkrime_update_properties(self, hk_session_snapshot(self->session, 0), TRUE);
    if (self->focused) ibus_hkrime_engine_update(self);
  } else if (!g_strcmp0(prop_name, "Handwriting")) {
    spawn_handwriting_pad();
  } else if (!g_strcmp0(prop_name, "Symbols")) {
    spawn_symbols_panel();
  } else if (!g_strcmp0(prop_name, "Clipboard")) {
    spawn_clipboard_panel();
  } else if (!g_strcmp0(prop_name, "Preferences")) {
    spawn_setup_window();
  } else if (!g_strcmp0(prop_name, "deploy")) {
    request_redeploy();
  } else if (!g_strcmp0(prop_name, "sync")) {
    if (g_hk_engine) {
      gboolean ok = FALSE;
      if (g_ibus_hkrime_settings.sync_dir[0] != '\0') {
        const char* dev = g_ibus_hkrime_settings.device_id[0]
                              ? g_ibus_hkrime_settings.device_id
                              : g_get_host_name();
        ok = hk_engine_sync_dir(g_hk_engine, g_ibus_hkrime_settings.sync_dir, dev);
      } else {
        ok = hk_engine_flush(g_hk_engine);
      }
      ibus_hkrime_notify(ok ? HKRIME_UPDATE_SUCCESS : HKRIME_UPDATE_FAILURE);
    }
  }
}

static void ibus_hkrime_engine_init(IBusHkrimeEngine* self) {
  if (!g_active_engines) g_active_engines = g_ptr_array_new();
  g_ptr_array_add(g_active_engines, self);
  ibus_hkrime_create_session(self);
  if (!current_engine) current_engine = self;

  self->table = ibus_lookup_table_new(g_hkrime_page_size, 0, TRUE, FALSE);
  g_object_ref_sink(self->table);

  self->props = ibus_prop_list_new();
  g_object_ref_sink(self->props);

  IBusProperty* prop;
  prop = ibus_property_new("InputMode", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("中文"),
                           IBUS_HKRIME_ICONS_DIR "/zh.png",
                           ibus_text_new_from_static_string("中 ↔ A"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("SchemaMenu", PROP_TYPE_MENU,
                           ibus_text_new_from_static_string("切换方案"),
                           NULL,
                           ibus_text_new_from_static_string("快捷切换输入方案"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED,
                           build_schema_sub_props(self));
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("Handwriting", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("手写输入"),
                           IBUS_HKRIME_ICONS_DIR "/pen.png",
                           ibus_text_new_from_static_string("手写板 (Ctrl+Alt+; / Ctrl+Alt+H)"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("Symbols", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("符号与表情"),
                           NULL,
                           ibus_text_new_from_static_string("符号与表情面板 (Ctrl+Alt+,)"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("Clipboard", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("剪切板历史"),
                           NULL,
                           ibus_text_new_from_static_string("剪切板历史面板 (Ctrl+Alt+.)"),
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

  prop = ibus_property_new("PrivateMode", PROP_TYPE_TOGGLE,
                           ibus_text_new_from_static_string("无痕模式"),
                           NULL, ibus_text_new_from_static_string("开启后不记录用户词库、神经学习与个人语料"),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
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
                           IBUS_HKRIME_ICONS_DIR "/reload.png",
                           ibus_text_new_from_static_string(_("Deploy")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);

  prop = ibus_property_new("sync", PROP_TYPE_NORMAL,
                           ibus_text_new_from_static_string("同步"),
                           IBUS_HKRIME_ICONS_DIR "/sync.png",
                           ibus_text_new_from_static_string(_("Sync data")),
                           TRUE, TRUE, PROP_STATE_UNCHECKED, NULL);
  ibus_prop_list_append(self->props, prop);
}

static void ibus_hkrime_engine_destroy(IBusHkrimeEngine* self) {
  if (g_active_engines) g_ptr_array_remove_fast(g_active_engines, self);
  if (current_engine == self) {
    clear_pending_commit();
    current_engine = NULL;
  }
  cancel_focus_out_boundary(self);
  clear_limit_notice(self);
  clear_footer_plugin_state(self);
  if (self->session) {
    hk_session_destroy(self->session);
    self->session = NULL;
    refresh_idle_trim_schedule(TRUE);
  }
  if (self->table) {
    g_object_unref(self->table);
    self->table = NULL;
  }
  if (self->props) {
    g_object_unref(self->props);
    self->props = NULL;
  }
  ((IBusObjectClass*)ibus_hkrime_engine_parent_class)->destroy((IBusObject*)self);
}

static void ibus_hkrime_engine_class_init(IBusHkrimeEngineClass* klass) {
  IBusObjectClass* ibus_object_class = IBUS_OBJECT_CLASS(klass);
  IBusEngineClass* engine_class = IBUS_ENGINE_CLASS(klass);

  ibus_object_class->destroy = (IBusObjectDestroyFunc)ibus_hkrime_engine_destroy;
  engine_class->process_key_event = ibus_hkrime_engine_process_key_event;
  engine_class->focus_in = ibus_hkrime_engine_focus_in;
  engine_class->focus_out = ibus_hkrime_engine_focus_out;
#if IBUS_CHECK_VERSION(1, 5, 29)
  engine_class->focus_in_id = ibus_hkrime_engine_focus_in_id;
  engine_class->focus_out_id = ibus_hkrime_engine_focus_out_id;
#endif
  engine_class->set_cursor_location = ibus_hkrime_engine_set_cursor_location;
  engine_class->reset = ibus_hkrime_engine_reset;
  engine_class->enable = ibus_hkrime_engine_enable;
  engine_class->disable = ibus_hkrime_engine_disable;
  engine_class->property_activate = ibus_hkrime_engine_property_activate;
  engine_class->candidate_clicked = ibus_hkrime_engine_candidate_clicked;
  engine_class->page_up = ibus_hkrime_engine_page_up;
  engine_class->page_down = ibus_hkrime_engine_page_down;
  engine_class->set_content_type = ibus_hkrime_engine_set_content_type;
}

static void schema_method(GDBusConnection* connection, const gchar* sender,
                          const gchar* path, const gchar* interface, const gchar* method,
                          GVariant* params, GDBusMethodInvocation* call, gpointer data) {
  (void)connection;
  (void)sender;
  (void)path;
  (void)interface;
  (void)data;
  IBusHkrimeEngine* self = current_engine;
  if (!self || self->disabled || !g_hk_engine) {
    g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_BUSY,
                                                  "输入引擎尚未就绪");
    return;
  }
  if (!self->session) ibus_hkrime_create_session(self);
  if (!self->session) {
    g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                  "无法创建会话");
    return;
  }

  if (!strcmp(method, "RecognizeHandwriting")) {
    GVariantIter* pts_iter = NULL;
    GVariantIter* lens_iter = NULL;
    guint32 max_cands = 10;
    g_variant_get(params, "(adauu)", &pts_iter, &lens_iter, &max_cands);
    if (max_cands == 0) max_cands = 10;
    if (max_cands > 32) max_cands = 32;

    gsize n_pts = g_variant_iter_n_children(pts_iter);
    gsize n_strokes = g_variant_iter_n_children(lens_iter);
    float* xy = g_new0(float, n_pts > 0 ? n_pts : 1);
    uint32_t* slens = g_new0(uint32_t, n_strokes > 0 ? n_strokes : 1);
    gdouble dval = 0.0;
    gsize idx = 0;
    while (g_variant_iter_loop(pts_iter, "d", &dval) && idx < n_pts) {
      xy[idx++] = (float)dval;
    }
    guint32 uval = 0;
    idx = 0;
    guint64 total_pairs = 0;
    while (g_variant_iter_loop(lens_iter, "u", &uval) && idx < n_strokes) {
      slens[idx++] = (uint32_t)uval;
      total_pairs += uval;
    }
    g_variant_iter_free(pts_iter);
    g_variant_iter_free(lens_iter);

    HkHandwriting* hw = ibus_hkrime_get_handwriting();
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssd)"));
    // Bounds check: prevent heap over-read on xy if sum(slens) * 2 > n_pts.
    if (hw && n_strokes > 0 && n_pts >= 2 && (n_pts % 2 == 0) &&
        total_pairs > 0 && total_pairs <= (guint64)(n_pts / 2)) {
      HkHwCandidate cands[32];
      memset(cands, 0, sizeof(cands));
      uint32_t got = hk_hw_recognize_with_session(
          hw, self->session, xy, slens, (uint32_t)n_strokes, max_cands, cands);
      for (uint32_t i = 0; i < got; ++i) {
        const char* txt = cands[i].text ? cands[i].text : "";
        const char* rdg = (self->session && *txt)
                              ? hk_session_query_text_reading(self->session, txt)
                              : "";
        if (!rdg) rdg = "";
        g_variant_builder_add(&builder, "(ssd)", txt, rdg, (gdouble)cands[i].score);
      }
    }
    g_free(xy);
    g_free(slens);
    g_dbus_method_invocation_return_value(call, g_variant_new("(a(ssd))", &builder));
    return;
  }

  if (!strcmp(method, "QueueCommit")) {
    const char* text = NULL;
    g_variant_get(params, "(&s)", &text);
    // QueueCommit is called by standalone GTK4 tool windows (e.g. hkrime-symbols)
    // which hold Wayland focus while clicked; always queue for flush on target focus_in
    // so we never accidentally commit back into the tool's own search entry.
    if (text && *text && !self->auto_private) {
      if (g_pending_hw_commit &&
          g_get_monotonic_time() - g_pending_hw_commit_time_us > HKRIME_PENDING_COMMIT_TTL_US)
        clear_pending_commit();
      gsize add_len = strlen(text);
      gsize cur_len = g_pending_hw_commit ? strlen(g_pending_hw_commit) : 0;
      if (cur_len + add_len <= HKRIME_MAX_PENDING_COMMIT_BYTES) {
        if (cur_len > 0) {
          gchar* joined = g_strconcat(g_pending_hw_commit, text, NULL);
          g_free(g_pending_hw_commit);
          g_pending_hw_commit = joined;
        } else {
          g_clear_pointer(&g_pending_hw_commit, g_free);
          g_pending_hw_commit = g_strdup(text);
        }
        g_pending_hw_commit_time_us = g_get_monotonic_time();
      }
    }
    g_dbus_method_invocation_return_value(call, g_variant_new("(b)", FALSE));
    return;
  }

  if (!strcmp(method, "SyncNow")) {
    const char* sdir = NULL;
    const char* dev = NULL;
    g_variant_get(params, "(&s&s)", &sdir, &dev);
    const char* target_dir = (sdir && *sdir) ? sdir : g_ibus_hkrime_settings.sync_dir;
    const char* target_dev = (dev && *dev) ? dev
        : (g_ibus_hkrime_settings.device_id[0] ? g_ibus_hkrime_settings.device_id : g_get_host_name());
    gboolean ok = FALSE;
    if (target_dir && *target_dir) {
      hkrime_set_style("sync_dir", target_dir);
      if (target_dev && *target_dev) hkrime_set_style("device_id", target_dev);
      ok = hk_engine_sync_dir(g_hk_engine, target_dir, target_dev);
    } else {
      ok = hk_engine_flush(g_hk_engine);
    }
    g_dbus_method_invocation_return_value(call, g_variant_new("(b)", ok));
    return;
  }

  if (!strcmp(method, "ClearPendingCommit")) {
    clear_pending_commit();
    g_dbus_method_invocation_return_value(call, NULL);
    return;
  }

  if (!strcmp(method, "CommitHandwriting")) {
    const char* text = NULL;
    g_variant_get(params, "(&s)", &text);
    gboolean immediate = FALSE;
    if (text && *text && !self->auto_private) {
      if (self->focused && !self->disabled) {
        if (self->session) {
          if (self->is_composing) {
            hk_session_reset(self->session);
            self->is_composing = FALSE;
            ibus_hkrime_hide_ui(self);
          }
          hk_session_editor_boundary(self->session);
        }
        IBusText* itext = ibus_text_new_from_string(text);
        ibus_engine_commit_text((IBusEngine*)self, itext);
        immediate = TRUE;
      } else {
        g_clear_pointer(&g_pending_hw_commit, g_free);
        g_pending_hw_commit = g_strndup(text, HKRIME_MAX_PENDING_COMMIT_BYTES);
        g_pending_hw_commit_time_us = g_get_monotonic_time();
        immediate = FALSE;
      }
    }
    g_dbus_method_invocation_return_value(call, g_variant_new("(b)", immediate));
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
        request_redeploy();
        g_dbus_method_invocation_return_error_literal(call, G_IO_ERROR, G_IO_ERROR_FAILED,
                                                      "切换方案失败");
        return;
      }
      g_strlcpy(self->current_schema, id, sizeof(self->current_schema));
      hkrime_apply_preferences(self->session, id);
      hkrime_remember_schema(id);
      self->page_offset = 0;
      self->cursor_in_page = 0;
      refresh_idle_trim_schedule(TRUE);
      ibus_hkrime_hide_ui(self);
      ibus_hkrime_engine_update(self);
    }
  }

  uint32_t flags = hk_session_get_flags(self->session);
  g_dbus_method_invocation_return_value(
      call, g_variant_new("(sbb)", self->current_schema,
                          (flags & HK_FLAG_GRAMMAR) != 0,
                          (flags & HK_FLAG_NEURAL_MANDARIN) != 0));
}

void ibus_hkrime_register_schemas(GDBusConnection* bus) {
  static const GDBusInterfaceVTable vtable = { .method_call = schema_method };
  const char* xml =
      "<node><interface name='im.hkrime.Hkrime.Schemas'>"
      "<method name='Current'><arg type='s' direction='out'/>"
      "<arg type='b' direction='out'/><arg type='b' direction='out'/></method>"
      "<method name='Select'><arg type='s' direction='in'/><arg type='s' direction='out'/>"
      "<arg type='b' direction='out'/><arg type='b' direction='out'/></method>"
      "<method name='RecognizeHandwriting'>"
      "<arg type='ad' direction='in'/><arg type='au' direction='in'/><arg type='u' direction='in'/>"
      "<arg type='a(ssd)' direction='out'/></method>"
      "<method name='CommitHandwriting'>"
      "<arg type='s' direction='in'/><arg type='b' direction='out'/></method>"
      "<method name='QueueCommit'>"
      "<arg type='s' direction='in'/><arg type='b' direction='out'/></method>"
      "<method name='ClearPendingCommit'/>"
      "<method name='SyncNow'>"
      "<arg type='s' direction='in'/><arg type='s' direction='in'/>"
      "<arg type='b' direction='out'/></method>"
      "</interface></node>";
  GError* error = NULL;
  GDBusNodeInfo* info = g_dbus_node_info_new_for_xml(xml, &error);
  if (!info || !g_dbus_connection_register_object(bus, "/im/hkrime/Hkrime/Schemas",
                                                  info->interfaces[0], &vtable, NULL, NULL, &error)) {
    g_warning("Could not register schema controls: %s", error ? error->message : "unknown");
    if (error) g_error_free(error);
  }
  if (info) g_dbus_node_info_unref(info);
}
