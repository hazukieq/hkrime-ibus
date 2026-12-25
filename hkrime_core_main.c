// hkrime-ibus program entry backed by zero-dependency hkrime-core C API

#include "hkrime_config.h"
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <glib.h>
#include <glib-object.h>
#include <glib/gstdio.h>
#include <ibus.h>
#include "hkrime/core_c_api.h"
#include "hkrime_notification.h"
#include "hkrime_engine.h"
#include "hkrime_settings.h"

HkEngine* g_hk_engine = NULL;
static HkHandwriting* g_hk_hw = NULL;
static gchar* g_user_data_dir = NULL;

static gchar* build_ibus_hkrime_user_data_dir(void) {
  return g_build_filename(g_get_user_config_dir(), "ibus", "hkrime", NULL);
}

HkHandwriting* ibus_hkrime_get_handwriting(void) {
  if (g_hk_hw) return g_hk_hw;
  if (!g_user_data_dir) {
    g_user_data_dir = build_ibus_hkrime_user_data_dir();
  }
  gchar* user_model = g_build_filename(g_user_data_dir, "models", "hkhw.bin", NULL);
  if (g_file_test(user_model, G_FILE_TEST_IS_REGULAR)) {
    g_hk_hw = hk_hw_open(user_model);
  }
  g_free(user_model);
  if (!g_hk_hw) {
    gchar* shared_model = g_build_filename(IBUS_HKRIME_SHARED_DATA_DIR, "models", "hkhw.bin", NULL);
    if (g_file_test(shared_model, G_FILE_TEST_IS_REGULAR)) {
      g_hk_hw = hk_hw_open(shared_model);
    }
    g_free(shared_model);
  }
  return g_hk_hw;
}

void ibus_hkrime_start(gboolean full_check) {
  if (!g_user_data_dir) {
    g_user_data_dir = build_ibus_hkrime_user_data_dir();
    if (!g_file_test(g_user_data_dir, G_FILE_TEST_IS_DIR)) {
      g_mkdir_with_parents(g_user_data_dir, 0700);
    }
  }
  if (!g_hk_engine) {
    g_hk_engine = hk_engine_create(g_user_data_dir, g_user_data_dir);
  }
  if (g_hk_engine) {
    if (full_check) ibus_hkrime_notify(HKRIME_UPDATE_START);
    gboolean ok = hk_engine_deploy(g_hk_engine, full_check ? true : false);
    if (full_check) {
      ibus_hkrime_notify(ok ? HKRIME_UPDATE_SUCCESS : HKRIME_UPDATE_FAILURE);
    }
    if (ok) {
      ibus_hkrime_load_settings();
    } else {
      g_warning("hkrime-core deploy failed");
    }
  }
}

void ibus_hkrime_stop(void) {
  if (g_hk_hw) {
    hk_hw_close(g_hk_hw);
    g_hk_hw = NULL;
  }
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

static IBusEngine* create_engine_cb(IBusFactory* factory,
                                    const gchar* engine_name,
                                    gpointer user_data) {
  (void)factory;
  IBusBus* bus = (IBusBus*)user_data;
  if (!engine_name || strcmp(engine_name, "hkrime") != 0) return NULL;
  static guint engine_seq = 0;
  gchar* path = g_strdup_printf("/org/freedesktop/IBus/Engine/hkrime/%u", ++engine_seq);
  IBusEngine* engine = (IBusEngine*)g_object_new(
      IBUS_TYPE_HKRIME_ENGINE,
      "engine-name", engine_name,
      "object-path", path,
      "connection", ibus_bus_get_connection(bus),
#if IBUS_CHECK_VERSION(1, 5, 29)
      "has-focus-id", TRUE,
#endif
      NULL);
  g_free(path);
  return engine;
}

static void hkrime_with_ibus(void) {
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

#if IBUS_CHECK_VERSION(1, 5, 29)
  g_signal_connect(factory, "create-engine", G_CALLBACK(create_engine_cb), bus);
#else
  ibus_factory_add_engine(factory, "hkrime", IBUS_TYPE_HKRIME_ENGINE);
#endif
  if (!ibus_bus_request_name(bus, "im.hkrime.Hkrime", 0)) {
    g_error("error requesting bus name");
    exit(1);
  }

  ibus_hkrime_start(FALSE);
  ibus_hkrime_register_schemas(ibus_bus_get_connection(bus));
  ibus_main();

  ibus_hkrime_stop();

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
  hkrime_with_ibus();
  return 0;
}
