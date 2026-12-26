// hkrime-ibus program entry backed by zero-dependency hkrime-core C API

#include "hkrime_config.h"
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <glib.h>
#include <glib-object.h>
#include <glib/gstdio.h>
#include <ibus.h>
#include "hkrime/core_c_api.h"
#include "hkrime_core_config.h"
#include "hkrime_notification.h"
#include "hkrime_engine.h"
#include "hkrime_settings.h"

HkEngine* g_hk_engine = NULL;
static HkHandwriting* g_hk_hw = NULL;
static gchar* g_user_data_dir = NULL;

static gchar* build_ibus_hkrime_user_data_dir(void) {
  return g_strdup(hkrime_user_data_dir());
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

// A short-lived process owns the builder heap. It never opens learning data.
static int prepare_dictionaries(const gchar* dir, gboolean force) {
  if (g_mkdir_with_parents(dir, 0700) != 0) return EXIT_FAILURE;
  gchar* path = g_build_filename(dir, ".build.lock", NULL);
  int fd = g_open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  g_free(path);
  if (fd < 0) return EXIT_FAILURE;
  gboolean ok = flock(fd, LOCK_EX) == 0 && hk_prepare_dictionaries(dir, dir, force);
  close(fd);
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static void apply_idle_eviction_policy(HkEngine* eng) {
  if (!eng) return;
  HkIdleEvictionConfig cfg = {
    .enabled = true,
    .max_idle_schemas = 1u,
    .idle_ttl_ms = 60000u,
  };
  const gchar* env_en = g_getenv("HKRIME_IDLE_EVICTION");
  if (env_en && (*env_en == '0' || g_ascii_strcasecmp(env_en, "false") == 0 ||
                 g_ascii_strcasecmp(env_en, "off") == 0)) {
    cfg.enabled = false;
  }
  const gchar* env_max = g_getenv("HKRIME_MAX_IDLE_SCHEMAS");
  if (env_max && *env_max) {
    char* end = NULL;
    unsigned long v = strtoul(env_max, &end, 10);
    if (end && *end == '\0' && v <= 64ul) cfg.max_idle_schemas = (uint32_t)v;
  }
  const gchar* env_ttl = g_getenv("HKRIME_IDLE_TTL_MS");
  if (env_ttl && *env_ttl) {
    char* end = NULL;
    unsigned long long v = strtoull(env_ttl, &end, 10);
    if (end && *end == '\0') cfg.idle_ttl_ms = (uint64_t)v;
  }
  hk_engine_set_idle_eviction(eng, &cfg);
}

HkEngine* ibus_hkrime_prepare_engine(const gchar* dir, gboolean force, GError** error) {
  GSubprocess* child = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, error, "/proc/self/exe",
                                       force ? "--rebuild-dicts" : "--prepare-dicts", dir, NULL);
  if (!child) return NULL;
  gboolean ok = g_subprocess_wait_check(child, NULL, error);
  g_object_unref(child);
  if (!ok) return NULL;
  HkEngine* next = hk_engine_create(dir, dir);
  if (!next) {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to create engine");
    return NULL;
  }
  apply_idle_eviction_policy(next);
  if (!hk_engine_open_prepared(next, NULL)) {
    hk_engine_destroy(next);
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Failed to read prepared catalog");
    return NULL;
  }
  return next;
}

static void ibus_hkrime_start(void) {
  g_user_data_dir = build_ibus_hkrime_user_data_dir();
  GError* error = NULL;
  g_hk_engine = ibus_hkrime_prepare_engine(g_user_data_dir, FALSE, &error);
  if (!g_hk_engine) {
    g_warning("hkrime-core startup failed: %s", error->message);
    g_clear_error(&error);
    return;
  }
  ibus_hkrime_load_settings();
}

void ibus_hkrime_stop(void) {
  ibus_hkrime_cancel_idle_trim();
  ibus_hkrime_finish_flush();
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

  ibus_hkrime_start();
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
  if (argc == 3 && (g_str_equal(argv[1], "--prepare-dicts") ||
                    g_str_equal(argv[1], "--rebuild-dicts"))) {
    return prepare_dictionaries(argv[2], g_str_equal(argv[1], "--rebuild-dicts"));
  }
  signal(SIGTERM, sigterm_cb);
  signal(SIGINT, sigterm_cb);
  hk_set_log_level(2);  // WARN
  hkrime_with_ibus();
  return 0;
}
