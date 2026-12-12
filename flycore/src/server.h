#ifndef FLYCORE_SERVER_H
#define FLYCORE_SERVER_H

#include "flycore.h"

typedef struct FlyServer FlyServer;

FlyServer *fly_server_new(FlyBus *bus, const char *socket_path, GError **error);
void fly_server_free(FlyServer *server);

/* Publica um evento para os clientes inscritos. `data` é emprestado. */
void fly_server_broadcast(FlyServer *server, const char *event,
                          struct json_object *data);

#endif /* FLYCORE_SERVER_H */
