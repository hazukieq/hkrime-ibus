#ifndef IBUS_HKRIME_ENGINE_H_
#define IBUS_HKRIME_ENGINE_H_

#include <ibus.h>

#define IBUS_TYPE_HKRIME_ENGINE \
        (ibus_hkrime_engine_get_type())

GType ibus_hkrime_engine_get_type(void);
void ibus_hkrime_register_schemas(GDBusConnection* bus);

#endif  // IBUS_HKRIME_ENGINE_H_
