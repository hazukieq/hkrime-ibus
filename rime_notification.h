#ifndef IBUS_RIME_NOTIFICATION_H
#define IBUS_RIME_NOTIFICATION_H

// Call on the GLib main loop. The deployer also reports user data sync here.
typedef enum {
  RIME_UPDATE_START,
  RIME_UPDATE_SUCCESS,
  RIME_UPDATE_FAILURE
} RimeUpdate;

void ibus_rime_notify(RimeUpdate update);

#endif
