#pragma once

#include <glib.h>
#include "hkrime/core_c_api.h"

G_BEGIN_DECLS
extern guint g_hkrime_page_size;
extern char g_hkrime_default_schema[128];
void hkrime_read_preferences(HkEngine* engine);
gboolean hkrime_schema_enabled(const char* id);
guint hkrime_enabled_schema_count(void);
const char* hkrime_enabled_schema_id(guint index);
void hkrime_apply_preferences(HkSession* session, const char* id);
void hkrime_remember_schema(const char* id);
void hkrime_set_style(const char* name, const char* value);
G_END_DECLS
