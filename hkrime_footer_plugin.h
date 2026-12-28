#pragma once

#include <glib.h>
#include <stdint.h>
#include "hkrime/core_c_api.h"

G_BEGIN_DECLS

typedef struct HkrimeFooterPluginConfig {
  gboolean enabled;
  char socket_path[512];
  char trigger_key[32];
  guint timeout_ms;
  gboolean allow_commit;
} HkrimeFooterPluginConfig;

#define HKRIME_FOOTER_MAX_SUGGESTIONS 5

typedef void (*HkrimeFooterPluginCallback)(gpointer user_data,
                                           uint64_t req_generation,
                                           gboolean ok,
                                           const char* text,
                                           const char* badge,
                                           const char* commit_text,
                                           const char* const* suggestions,
                                           guint num_suggestions);

/* Launches a non-blocking Unix Domain Socket NDJSON-RPC 2.0 `footer.query` call.
   Caller owns a ref on `user_data` if it is a GObject and should pass `destroy_notify`
   (e.g. g_object_unref) so destruction mid-flight is memory-safe. */
gboolean hkrime_footer_plugin_query_async(const char* socket_path,
                                          guint timeout_ms,
                                          uint64_t req_generation,
                                          const HkCandidateContext* ctx,
                                          HkrimeFooterPluginCallback cb,
                                          gpointer user_data,
                                          GDestroyNotify destroy_notify);

G_END_DECLS
