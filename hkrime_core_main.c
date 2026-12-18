// hkrime-ibus program entry backed by zero-dependency hkrime-core C API

#include "rime_config.h"
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <glib.h>
#include <glib-object.h>
#include <glib/gstdio.h>
#include <ibus.h>
#include "hkrime/core_c_api.h"
#include "rime_notification.h"
#include "rime_engine.h"
#include "rime_settings.h"

HkEngine* g_hk_engine = NULL;
static gchar* g_user_data_dir = NULL;

static gchar* build_ibus_rime_user_data_dir(void) {
  return g_build_filename(g_get_user_config_dir(), "ibus", "hkrime", NULL);
}

void ibus_rime_start(gboolean full_check) {
  if (!g_user_data_dir) {
    g_user_data_dir = build_ibus_rime_user_data_dir();
    if (!g_file_test(g_user_data_dir, G_FILE_TEST_IS_DIR)) {
      g_mkdir_with_parents(g_user_data_dir, 0700);
    }
  }
  if (!g_hk_engine) {
    g_hk_engine = hk_engine_create(g_user_data_dir, g_user_data_dir);
  }
  if (g_hk_engine) {
    if (full_check) ibus_rime_notify(RIME_UPDATE_START);
    gboolean ok = hk_engine_deploy(g_hk_engine, full_check ? true : false);
    if (full_check) {
      ibus_rime_notify(ok ? RIME_UPDATE_SUCCESS : RIME_UPDATE_FAILURE);
    }
    if (ok) {
      ibus_rime_load_settings();
    } else {
      g_warning("hkrime-core deploy failed");
    }
  }
}

void ibus_rime_stop(void) {
  if (g_hk_engine) {
    hk_engine_flush(g_hk_engine);
    hk_engine_destroy(g_hk_engine);
    g_hk_engine = NULL;
  }
  g_clear_pointer(&g_user_data_dir, g_free);
}

static void ibus_disconnect_cb(IBusBus* bus, gpointer user_data) {
  (void)bus;
  (void)user_data;
  ibus_quit();
}

static void rime_with_ibus(void) {
  ibus_init();
  IBusBus* bus = ibus_bus_new();
  g_object_ref_sink(bus);

  if (!ibus_bus_is_connected(bus)) {
    g_warning("not connected to ibus");
    exit(0);
  }

  g_signal_connect(bus, "disconnected", G_CALLBACK(ibus_disconnect_cb), NULL);

  IBusFactory* factory = ibus_factory_new(ibus_bus_get_connection(bus));
  g_object_ref_sink(factory);

  ibus_factory_add_engine(factory, "rime", IBUS_TYPE_RIME_ENGINE);
  if (!ibus_bus_request_name(bus, "im.rime.Rime", 0)) {
    g_error("error requesting bus name");
    exit(1);
  }

  ibus_rime_start(FALSE);
  ibus_rime_register_schemas(ibus_bus_get_connection(bus));
  ibus_main();

  ibus_rime_stop();

  g_object_unref(factory);
  g_object_unref(bus);
}

static void sigterm_cb(int sig) {
  (void)sig;
  ibus_quit();
}

int main(gint argc, gchar** argv) {
  (void)argc;
  (void)argv;
  signal(SIGTERM, sigterm_cb);
  signal(SIGINT, sigterm_cb);
  hk_set_log_level(2);  // WARN
  rime_with_ibus();
  return 0;
}
