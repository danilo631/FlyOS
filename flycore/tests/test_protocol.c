#include "protocol.h"

#include <glib.h>
#include <string.h>

static void test_socket_path(void)
{
    gchar *path = fly_socket_path("/tmp/explicito.sock");
    g_assert_cmpstr(path, ==, "/tmp/explicito.sock");
    g_free(path);

    g_setenv("FLYCORE_SOCKET", "/tmp/ambiente.sock", TRUE);
    path = fly_socket_path(NULL);
    g_assert_cmpstr(path, ==, "/tmp/ambiente.sock");
    g_free(path);
    g_unsetenv("FLYCORE_SOCKET");

    g_setenv("XDG_RUNTIME_DIR", "/tmp/runtime-flyos", TRUE);
    path = fly_socket_path(NULL);
    g_assert_cmpstr(path, ==, "/tmp/runtime-flyos/flycore.sock");
    g_free(path);
    g_unsetenv("XDG_RUNTIME_DIR");
}

static void test_json_getters(void)
{
    const char *text =
        "{\"inteiro\":42,\"texto_num\":\"7\",\"real\":3.9,"
        "\"texto\":\"flyos\",\"booleano\":true,\"nulo\":null}";
    struct json_object *obj = json_tokener_parse(text);
    g_assert_nonnull(obj);

    gint64 value = 0;
    g_assert_true(fly_json_get_int64(obj, "inteiro", &value));
    g_assert_cmpint(value, ==, 42);
    g_assert_true(fly_json_get_int64(obj, "texto_num", &value));
    g_assert_cmpint(value, ==, 7);
    g_assert_true(fly_json_get_int64(obj, "real", &value));
    g_assert_cmpint(value, ==, 3);
    g_assert_false(fly_json_get_int64(obj, "texto", &value));
    g_assert_false(fly_json_get_int64(obj, "ausente", &value));

    gboolean flag = FALSE;
    g_assert_true(fly_json_get_bool(obj, "booleano", &flag));
    g_assert_true(flag);
    g_assert_false(fly_json_get_bool(obj, "texto", &flag));

    g_assert_cmpstr(fly_json_get_string(obj, "texto"), ==, "flyos");
    g_assert_null(fly_json_get_string(obj, "inteiro"));
    g_assert_null(fly_json_get_string(obj, "ausente"));

    json_object_put(obj);
}

static void test_line_serialization(void)
{
    struct json_object *obj = json_object_new_object();
    json_object_object_add(obj, "msg", json_object_new_string("ok"));
    char *line = fly_json_to_line(obj);
    g_assert_nonnull(line);
    g_assert_true(g_str_has_suffix(line, "\n"));

    char *trimmed = g_strdup(line);
    g_strchomp(trimmed);
    struct json_object *parsed = json_tokener_parse(trimmed);
    g_assert_nonnull(parsed);
    g_assert_cmpstr(fly_json_get_string(parsed, "msg"), ==, "ok");
    json_object_put(parsed);
    g_free(trimmed);
    g_free(line);
    json_object_put(obj);
}

int main(void)
{
    test_socket_path();
    test_json_getters();
    test_line_serialization();
    g_print("test_protocol: OK\n");
    return 0;
}
