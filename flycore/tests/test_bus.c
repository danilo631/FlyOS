#include "flycore.h"

#include <glib.h>
#include <string.h>

typedef struct {
    FlyModule base;
    int starts;
    int stops;
    struct json_object *snap;
} Fake;

static gboolean fake_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)bus;
    (void)error;
    Fake *fake = (Fake *)self;
    fake->starts++;
    return TRUE;
}

static void fake_stop(FlyModule *self)
{
    Fake *fake = (Fake *)self;
    fake->stops++;
}

static struct json_object *fake_snapshot(FlyModule *self)
{
    Fake *fake = (Fake *)self;
    return json_object_get(fake->snap);
}

static gboolean fake_command(FlyModule *self, const char *action,
                             struct json_object *arg,
                             struct json_object **result, GError **error)
{
    (void)self;
    (void)arg;
    if (g_strcmp0(action, "fail") == 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "falha simulada");
        return FALSE;
    }
    if (result) {
        struct json_object *ok = json_object_new_object();
        json_object_object_add(ok, "action", json_object_new_string(action));
        *result = ok;
    }
    return TRUE;
}

static int emitted;
static char *last_event;

static void on_emit(FlyBus *bus, const char *module, struct json_object *data,
                    gpointer userdata)
{
    (void)bus;
    (void)data;
    (void)userdata;
    emitted++;
    g_free(last_event);
    last_event = g_strdup(module);
}

int main(void)
{
    FlyBus *bus = fly_bus_new();
    Fake *fake = g_new0(Fake, 1);
    fake->snap = json_object_new_object();
    json_object_object_add(fake->snap, "valor", json_object_new_int(7));
    fake->base.name = "fake";
    fake->base.start = fake_start;
    fake->base.stop = fake_stop;
    fake->base.snapshot = fake_snapshot;
    fake->base.command = fake_command;

    g_assert_true(fly_bus_add(bus, &fake->base));
    g_assert_false(fly_bus_add(bus, &fake->base));
    g_assert_true(fly_bus_find(bus, "fake") == &fake->base);
    g_assert_cmpint(fly_bus_index(bus, "fake"), ==, 0);
    g_assert_null(fly_bus_find(bus, "ausente"));

    g_assert_true(fly_bus_start(bus, NULL));
    g_assert_cmpint(fake->starts, ==, 1);

    struct json_object *snapshot = fly_bus_snapshot(bus);
    struct json_object *fake_snapshot_obj = NULL;
    g_assert_true(json_object_object_get_ex(snapshot, "fake", &fake_snapshot_obj));
    struct json_object *value = NULL;
    g_assert_true(json_object_object_get_ex(fake_snapshot_obj, "valor", &value));
    g_assert_cmpint(json_object_get_int(value), ==, 7);
    json_object_put(snapshot);

    fly_bus_set_emit(bus, on_emit, NULL);
    struct json_object *event = json_object_new_object();
    fly_bus_emit(bus, "fake", event);
    g_assert_cmpint(emitted, ==, 1);
    g_assert_cmpstr(last_event, ==, "fake");
    g_free(last_event);
    last_event = NULL;

    struct json_object *result = NULL;
    GError *error = NULL;
    g_assert_true(fly_bus_find(bus, "fake")->command(&fake->base, "ok", NULL,
                                                     &result, &error));
    g_assert_nonnull(result);
    json_object_put(result);
    g_assert_false(fly_bus_find(bus, "fake")->command(&fake->base, "fail", NULL,
                                                      &result, &error));
    g_assert_nonnull(error);
    g_error_free(error);

    fly_bus_stop(bus);
    g_assert_cmpint(fake->stops, ==, 1);
    fly_bus_free(bus);
    g_print("test_bus: OK\n");
    return 0;
}
