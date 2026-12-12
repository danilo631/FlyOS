/*
 * flycore.h — interfaces internas do FlyCore.
 *
 * O FlyCore é um daemon de sessão. Cada módulo é um arquivo independente,
 * com estado próprio e uma interface pequena (start/stop/snapshot/command).
 * Os módulos não conhecem sockets nem JSON-RPC: apenas publicam snapshots
 * imutáveis no barramento interno.
 */
#ifndef FLYCORE_H
#define FLYCORE_H

#include <glib.h>
#include <gio/gio.h>
#include <json-c/json.h>

#define FLYCORE_PROTOCOL_VERSION 1
#define FLYCORE_MAX_MESSAGE (64 * 1024)
#define FLYCORE_MAX_MODULES 8

typedef struct FlyBus FlyBus;
typedef struct FlyModule FlyModule;

/* Callback de publicação. Recebe o objeto emprestado e não deve retê-lo. */
typedef void (*FlyEmitFunc)(FlyBus *bus, const char *module,
                            struct json_object *data, gpointer userdata);

struct FlyModule {
    const char *name;
    gpointer state;
    gboolean (*start)(FlyModule *self, FlyBus *bus, GError **error);
    void (*stop)(FlyModule *self);
    struct json_object *(*snapshot)(FlyModule *self);
    gboolean (*command)(FlyModule *self, const char *action,
                        struct json_object *arg,
                        struct json_object **result, GError **error);
};

FlyBus *fly_bus_new(void);
void fly_bus_free(FlyBus *bus);

gboolean fly_bus_add(FlyBus *bus, FlyModule *module);
FlyModule *fly_bus_find(FlyBus *bus, const char *name);
int fly_bus_index(FlyBus *bus, const char *name);
gboolean fly_bus_start(FlyBus *bus, GError **error);
void fly_bus_stop(FlyBus *bus);
void fly_bus_set_emit(FlyBus *bus, FlyEmitFunc emit, gpointer userdata);

/* Assume a posse de `data`. */
void fly_bus_emit(FlyBus *bus, const char *module, struct json_object *data);

/* Objeto novo com um snapshot de cada módulo. */
struct json_object *fly_bus_snapshot(FlyBus *bus);

FlyModule *fly_monitor_module_new(void);
FlyModule *fly_power_module_new(void);
FlyModule *fly_net_module_new(void);
FlyModule *fly_audio_module_new(void);
FlyModule *fly_sway_module_new(void);
FlyModule *fly_mind_module_new(void);

#endif /* FLYCORE_H */
