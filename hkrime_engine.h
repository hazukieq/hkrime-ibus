#ifndef IBUS_HKRIME_ENGINE_H_
#define IBUS_HKRIME_ENGINE_H_

#include <ibus.h>
#include "hkrime/core_c_api.h"

#define IBUS_TYPE_HKRIME_ENGINE \
        (ibus_hkrime_engine_get_type())

HkEngine* ibus_hkrime_prepare_engine(const gchar* dir, gboolean force, GError** error);
void ibus_hkrime_finish_flush(void);
void ibus_hkrime_cancel_idle_trim(void);
GType ibus_hkrime_engine_get_type(void);
void ibus_hkrime_register_schemas(GDBusConnection* bus);

#endif  // IBUS_HKRIME_ENGINE_H_
