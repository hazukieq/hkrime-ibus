#include "rime_notification.h"
#include <gio/gio.h>

#define NOTIFICATIONS "org.freedesktop.Notifications"

// Keep at most one call in flight so a fast completion can replace its
// progress banner even when the notification server is slow to reply.
static guint progress_timer;
static guint progress_id;
static gboolean sending;
static gboolean pending;
static RimeUpdate latest;

static void send_latest(void);

static void sent(GObject *source, GAsyncResult *result, gpointer data) {
  GError *error = NULL;
  GVariant *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source),
                                                  result, &error);
  progress_id = 0;
  if (reply) {
    if (GPOINTER_TO_INT(data) == RIME_UPDATE_START)
      g_variant_get(reply, "(u)", &progress_id);
    g_variant_unref(reply);
  } else {
    g_debug("Desktop notification unavailable: %s", error->message);
    g_error_free(error);
  }
  sending = FALSE;
  if (pending)
    send_latest();
}

static void bus_ready(GObject *source, GAsyncResult *result, gpointer data) {
  GError *error = NULL;
  GDBusConnection *bus = g_bus_get_finish(result, &error);
  pending = FALSE;
  if (!bus) {
    g_debug("Session bus unavailable: %s", error->message);
    g_error_free(error);
    sending = FALSE;
    progress_id = 0;
    return;
  }

  const gboolean failed = latest == RIME_UPDATE_FAILURE;
  const gboolean working = latest == RIME_UPDATE_START;
  const char *title = failed ? "输入法更新失败" :
                      working ? "正在更新输入法…" : "输入法已就绪";
  const char *body = failed ? "请检查方案和词典配置。错误日志：/tmp/rime.ibus.ERROR" :
                     working ? "正在处理配置和用户数据，请稍候。" : "";
  GVariantBuilder hints;
  g_variant_builder_init(&hints, G_VARIANT_TYPE_VARDICT);
  g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("ibus-setup-rime"));
  g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(working ? 0 : 1));
  g_variant_builder_add(&hints, "{sv}", "transient", g_variant_new_boolean(!failed));
  g_variant_builder_add(&hints, "{sv}", "suppress-sound", g_variant_new_boolean(!failed));
  g_dbus_connection_call(bus, NOTIFICATIONS, "/org/freedesktop/Notifications",
      NOTIFICATIONS, "Notify",
      g_variant_new("(susssasa{sv}i)", "hkrime", progress_id, "hkrime",
                    title, body, NULL, &hints, failed ? -1 : working ? 8000 : 2000),
      G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
      sent, GINT_TO_POINTER(latest));
  g_object_unref(bus);
}

static void send_latest(void) {
  pending = TRUE;
  if (sending)
    return;
  sending = TRUE;
  g_bus_get(G_BUS_TYPE_SESSION, NULL, bus_ready, NULL);
}

static gboolean show_progress(gpointer data) {
  progress_timer = 0;
  latest = RIME_UPDATE_START;
  send_latest();
  return G_SOURCE_REMOVE;
}

void ibus_rime_notify(RimeUpdate update) {
  g_clear_handle_id(&progress_timer, g_source_remove);
  if (update == RIME_UPDATE_START) {
    progress_timer = g_timeout_add(800, show_progress, NULL);
    return;
  }
  latest = update;
  send_latest();
}
