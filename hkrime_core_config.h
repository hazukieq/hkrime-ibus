#pragma once

#include <glib.h>
#include "hkrime/core_c_api.h"
#include "hkrime_footer_plugin.h"

G_BEGIN_DECLS
extern guint g_hkrime_page_size;
extern char g_hkrime_default_schema[128];
extern char g_hkrime_predict_mode[16];
extern HkrimeFooterPluginConfig g_hkrime_footer_plugin;
const char* hkrime_user_data_dir(void);
void hkrime_read_preferences(HkEngine* engine);
gboolean hkrime_schema_enabled(const char* id);
guint hkrime_enabled_schema_count(void);
const char* hkrime_enabled_schema_id(guint index);
void hkrime_apply_preferences(HkSession* session, const char* id);
void hkrime_remember_schema(const char* id);
void hkrime_set_style(const char* name, const char* value);
void hkrime_save_peripheral_pref(const char* key, const char* value);
void hkrime_save_input_bool(const char* key, gboolean value);
void hkrime_save_input_str(const char* key, const char* value);
void hkrime_set_schema_enabled(const char* id, gboolean enabled);
G_END_DECLS
