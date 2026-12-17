// ibus-rime program entry (customized hkrime librime engine)

#include "rime_config.h"
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <signal.h>
#include <glib.h>
#include <glib-object.h>
#include <glib/gstdio.h>
#include <ibus.h>
#include "rime_notification.h"
#include <rime_api.h>
#include "rime_engine.h"
#include "rime_settings.h"

#define _(x) (x)

#define DISTRIBUTION_NAME _("Rime")
#define DISTRIBUTION_CODE_NAME "ibus-rime"
#define DISTRIBUTION_VERSION IBUS_RIME_VERSION

extern void hkrime_register_modules(const char* user_data_dir);
extern void hkrime_on_editor_boundary(void);
extern void hkrime_apply_desktop_options(RimeApi* api, RimeSessionId session_id);

RimeApi *rime_api = NULL;

static gchar* build_ibus_rime_user_data_dir(void) {
  return g_build_filename(g_get_user_config_dir(), "ibus", "hkrime", NULL);
}

static gboolean handle_deploy(gpointer data) {
  RimeUpdate update = GPOINTER_TO_INT(data);
  if (update == RIME_UPDATE_SUCCESS)
    ibus_rime_load_settings();
  else if (update == RIME_UPDATE_FAILURE)
    g_warning("hkrime maintenance failed. Check /tmp/rime.ibus.ERROR");
  ibus_rime_notify(update);
  return G_SOURCE_REMOVE;
}

static gboolean apply_desktop_options_idle(gpointer data) {
  RimeSessionId session_id = (RimeSessionId)(uintptr_t)data;
  if (rime_api && session_id && rime_api->find_session(session_id)) {
    hkrime_on_editor_boundary();
    hkrime_apply_desktop_options(rime_api, session_id);
  }
  return G_SOURCE_REMOVE;
}

static void notification_handler(void* context_object,
                                 RimeSessionId session_id,
                                 const char* message_type,
                                 const char* message_value) {
  if (message_type && !strcmp(message_type, "schema") && session_id) {
    // 避開 librime Service::Notify 非遞歸鎖，投遞到 GLib 主循環下一幀同步濾鏡選項
    g_idle_add(apply_desktop_options_idle, (gpointer)(uintptr_t)session_id);
    return;
  }
  // librime runs maintenance on its worker thread. Serialize settings
  // changes and notification timers with the engine's UI callbacks.
  if (g_strcmp0(message_type, "deploy") == 0) {
    if (g_strcmp0(message_value, "start") == 0)
      g_idle_add(handle_deploy, GINT_TO_POINTER(RIME_UPDATE_START));
    else if (g_strcmp0(message_value, "success") == 0)
      g_idle_add(handle_deploy, GINT_TO_POINTER(RIME_UPDATE_SUCCESS));
    else if (g_strcmp0(message_value, "failure") == 0)
      g_idle_add(handle_deploy, GINT_TO_POINTER(RIME_UPDATE_FAILURE));
  }
}

static void fill_traits(RimeTraits *traits) {
  traits->shared_data_dir = IBUS_RIME_SHARED_DATA_DIR;
  traits->distribution_name = DISTRIBUTION_NAME;
  traits->distribution_code_name = DISTRIBUTION_CODE_NAME;
  traits->distribution_version = DISTRIBUTION_VERSION;
  traits->app_name = "rime.ibus";
}

void ibus_rime_start(gboolean full_check) {
  gchar *user_data_dir = build_ibus_rime_user_data_dir();
  if (!g_file_test(user_data_dir, G_FILE_TEST_IS_DIR)) {
    g_mkdir_with_parents(user_data_dir, 0700);
  }
  RIME_STRUCT(RimeTraits, ibus_rime_traits);
  fill_traits(&ibus_rime_traits);
  ibus_rime_traits.user_data_dir = user_data_dir;

  rime_api->initialize(&ibus_rime_traits);
  hkrime_register_modules(user_data_dir);
  rime_api->start_maintenance((Bool)full_check);
  /* Always check ibus_rime.yaml + ibus_rime.custom.yaml timestamps so
   * preferences edited via ibus-setup-rime take effect immediately on restart
   * without requiring a full schema deployment. */
  rime_api->deploy_config_file("ibus_rime.yaml", "config_version");
  g_free(user_data_dir);
}

void ibus_rime_stop() {
  if (rime_api) {
    rime_api->finalize();
  }
}

static void ibus_disconnect_cb(IBusBus *bus, gpointer user_data) {
  g_debug("bus disconnected");
  ibus_quit();
}

static void rime_with_ibus() {
  ibus_init();
  IBusBus *bus = ibus_bus_new();
  g_object_ref_sink(bus);

  if (!ibus_bus_is_connected(bus)) {
    g_warning("not connected to ibus");
    exit(0);
  }

  g_signal_connect(bus, "disconnected", G_CALLBACK(ibus_disconnect_cb), NULL);

  IBusFactory *factory = ibus_factory_new(ibus_bus_get_connection(bus));
  g_object_ref_sink(factory);

  ibus_factory_add_engine(factory, "rime", IBUS_TYPE_RIME_ENGINE);
  if (!ibus_bus_request_name(bus, "im.rime.Rime", 0)) {
    g_error("error requesting bus name");
    exit(1);
  }

  rime_api->set_notification_handler(notification_handler, NULL);

  RIME_STRUCT(RimeTraits, ibus_rime_traits);
  fill_traits(&ibus_rime_traits);
  rime_api->setup(&ibus_rime_traits);

  gboolean full_check = FALSE;
  ibus_rime_start(full_check);
  ibus_rime_load_settings();

  ibus_rime_register_schemas(ibus_bus_get_connection(bus));
  ibus_main();

  ibus_rime_stop();

  g_object_unref(factory);
  g_object_unref(bus);
}

static void sigterm_cb(int sig) {
  ibus_quit();
}

int main(gint argc, gchar** argv) {
  signal(SIGTERM, sigterm_cb);
  signal(SIGINT, sigterm_cb);

  rime_api = rime_get_api();
  rime_with_ibus();
  return 0;
}
