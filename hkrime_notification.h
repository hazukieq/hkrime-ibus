#ifndef IBUS_HKRIME_NOTIFICATION_H_
#define IBUS_HKRIME_NOTIFICATION_H_

// Call on the GLib main loop. The deployer also reports user data sync here.
typedef enum {
  HKRIME_UPDATE_START,
  HKRIME_UPDATE_SUCCESS,
  HKRIME_UPDATE_FAILURE
} HkrimeUpdate;

void ibus_hkrime_notify(HkrimeUpdate update);

#endif  // IBUS_HKRIME_NOTIFICATION_H_
