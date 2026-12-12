/*
 * protocol.c — resolução de socket e leitura defensiva de JSON.
 */
#include "protocol.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

char *fly_socket_path(const char *override_path)
{
    if (override_path && *override_path)
        return g_strdup(override_path);

    const char *env = g_getenv("FLYCORE_SOCKET");
    if (env && *env)
        return g_strdup(env);

    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime)
        return g_build_filename(runtime, "flycore.sock", NULL);

    return g_strdup_printf("%s/flycore-%u.sock", g_get_tmp_dir(),
                           (unsigned)getuid());
}

gboolean fly_json_get_int64(struct json_object *obj, const char *key,
                            gint64 *out)
{
    if (!obj || !key || !out || !json_object_is_type(obj, json_type_object))
        return FALSE;

    struct json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || !value)
        return FALSE;

    if (json_object_is_type(value, json_type_int)) {
        *out = json_object_get_int64(value);
        return TRUE;
    }
    if (json_object_is_type(value, json_type_double)) {
        *out = (gint64)json_object_get_double(value);
        return TRUE;
    }
    if (json_object_is_type(value, json_type_string)) {
        const char *text = json_object_get_string(value);
        char *end = NULL;
        errno = 0;
        long long parsed = strtoll(text, &end, 10);
        if (errno == 0 && end != text && *end == '\0') {
            *out = (gint64)parsed;
            return TRUE;
        }
    }
    return FALSE;
}

gboolean fly_json_get_bool(struct json_object *obj, const char *key,
                           gboolean *out)
{
    if (!obj || !key || !out || !json_object_is_type(obj, json_type_object))
        return FALSE;

    struct json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || !value)
        return FALSE;
    if (!json_object_is_type(value, json_type_boolean))
        return FALSE;

    *out = json_object_get_boolean(value) ? TRUE : FALSE;
    return TRUE;
}

const char *fly_json_get_string(struct json_object *obj, const char *key)
{
    if (!obj || !key || !json_object_is_type(obj, json_type_object))
        return NULL;

    struct json_object *value = NULL;
    if (!json_object_object_get_ex(obj, key, &value) || !value)
        return NULL;
    if (!json_object_is_type(value, json_type_string))
        return NULL;
    return json_object_get_string(value);
}

char *fly_json_to_line(struct json_object *obj)
{
    if (!obj)
        return NULL;
    const char *plain = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    if (!plain)
        return NULL;
    return g_strdup_printf("%s\n", plain);
}
