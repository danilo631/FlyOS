/*
 * protocol.h — utilidades comuns do protocolo FlyCore.
 */
#ifndef FLYCORE_PROTOCOL_H
#define FLYCORE_PROTOCOL_H

#include <glib.h>
#include <json-c/json.h>

/* Resolve o socket: argumento > FLYCORE_SOCKET > XDG_RUNTIME_DIR > /tmp. */
char *fly_socket_path(const char *override_path);

gboolean fly_json_get_int64(struct json_object *obj, const char *key,
                            gint64 *out);
gboolean fly_json_get_bool(struct json_object *obj, const char *key,
                           gboolean *out);
const char *fly_json_get_string(struct json_object *obj, const char *key);

/* Serializa em uma linha, incluindo o '\n' final. */
char *fly_json_to_line(struct json_object *obj);

#endif /* FLYCORE_PROTOCOL_H */
