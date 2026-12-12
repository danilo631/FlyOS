/*
 * bus.c — barramento interno do FlyCore.
 */
#include "flycore.h"

struct FlyBus {
    FlyModule *modules[FLYCORE_MAX_MODULES];
    int count;
    gboolean started;
    FlyEmitFunc emit;
    gpointer emit_data;
};

FlyBus *fly_bus_new(void)
{
    FlyBus *bus = g_new0(FlyBus, 1);
    return bus;
}

void fly_bus_free(FlyBus *bus)
{
    if (!bus)
        return;
    fly_bus_stop(bus);
    for (int i = 0; i < bus->count; i++)
        g_free(bus->modules[i]);
    g_free(bus);
}

gboolean fly_bus_add(FlyBus *bus, FlyModule *module)
{
    g_return_val_if_fail(bus != NULL, FALSE);
    g_return_val_if_fail(module != NULL && module->name != NULL, FALSE);

    if (bus->count >= FLYCORE_MAX_MODULES)
        return FALSE;
    if (fly_bus_find(bus, module->name) != NULL)
        return FALSE;
    bus->modules[bus->count++] = module;
    return TRUE;
}

FlyModule *fly_bus_find(FlyBus *bus, const char *name)
{
    g_return_val_if_fail(bus != NULL && name != NULL, NULL);
    for (int i = 0; i < bus->count; i++) {
        if (g_strcmp0(bus->modules[i]->name, name) == 0)
            return bus->modules[i];
    }
    return NULL;
}

int fly_bus_index(FlyBus *bus, const char *name)
{
    g_return_val_if_fail(bus != NULL && name != NULL, -1);
    for (int i = 0; i < bus->count; i++) {
        if (g_strcmp0(bus->modules[i]->name, name) == 0)
            return i;
    }
    return -1;
}

gboolean fly_bus_start(FlyBus *bus, GError **error)
{
    g_return_val_if_fail(bus != NULL, FALSE);
    if (bus->started)
        return TRUE;

    for (int i = 0; i < bus->count; i++) {
        FlyModule *m = bus->modules[i];
        GError *local = NULL;
        if (!m->start || !m->start(m, bus, &local)) {
            if (local) {
                g_warning("módulo %s indisponível: %s", m->name, local->message);
                g_error_free(local);
            } else {
                g_warning("módulo %s indisponível", m->name);
            }
            /*
             * Módulos são opcionais por contrato: o sistema continua útil
             * mesmo sem áudio, Sway ou power-profiles-daemon.
             */
        }
    }
    bus->started = TRUE;
    return TRUE;
}

void fly_bus_stop(FlyBus *bus)
{
    if (!bus || !bus->started)
        return;
    for (int i = 0; i < bus->count; i++) {
        FlyModule *m = bus->modules[i];
        if (m->stop)
            m->stop(m);
    }
    bus->started = FALSE;
}

void fly_bus_set_emit(FlyBus *bus, FlyEmitFunc emit, gpointer userdata)
{
    g_return_if_fail(bus != NULL);
    bus->emit = emit;
    bus->emit_data = userdata;
}

void fly_bus_emit(FlyBus *bus, const char *module, struct json_object *data)
{
    if (!bus || !module || !data) {
        if (data)
            json_object_put(data);
        return;
    }
    if (bus->emit)
        bus->emit(bus, module, data, bus->emit_data);
    json_object_put(data);
}

struct json_object *fly_bus_snapshot(FlyBus *bus)
{
    g_return_val_if_fail(bus != NULL, json_object_new_object());

    struct json_object *root = json_object_new_object();
    for (int i = 0; i < bus->count; i++) {
        FlyModule *m = bus->modules[i];
        struct json_object *snap = m->snapshot ? m->snapshot(m) : NULL;
        json_object_object_add(root, m->name,
                               snap ? snap : json_object_new_object());
    }
    return root;
}
