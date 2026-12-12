/*
 * module_power.c — FlyPower: bateria, alimentação e perfis de energia.
 *
 * A leitura é feita em /sys/class/power_supply. Os perfis usam D-Bus com o
 * power-profiles-daemon; quando ele não existe, o perfil é apenas lido de
 * /sys/firmware/acpi/platform_profile (sem escrita privilegiada).
 */
#include "flycore.h"
#include "util.h"

#include <gio/gio.h>
#include <string.h>

#define PPD_BUS "net.hadess.PowerProfiles"
#define PPD_PATH "/net/hadess/PowerProfiles"
#define PPD_IFACE "net.hadess.PowerProfiles"

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    char *fingerprint;
    guint timer;
    GDBusProxy *proxy;
} Power;

typedef struct {
    gboolean have_battery;
    int percent;
    char status[32];
    char name[64];
    gboolean ac_online;
    double power_w;
    double energy_wh;
} BatteryInfo;

static gboolean power_refresh(gpointer data);

static void read_battery(BatteryInfo *info)
{
    memset(info, 0, sizeof *info);
    info->percent = -1;

    GDir *dir = g_dir_open("/sys/class/power_supply", 0, NULL);
    if (!dir)
        return;

    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        char path[512];
        char type[32] = {0};

        g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", name);
        if (!fly_read_file(path, type, sizeof type))
            continue;

        if (g_strcmp0(type, "Battery") == 0) {
            if (info->have_battery)
                continue;
            info->have_battery = TRUE;
            g_strlcpy(info->name, name, sizeof info->name);

            g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/capacity", name);
            info->percent = fly_read_int(path, -1);
            if (info->percent < 0) {
                g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/energy_now", name);
                gint64 now = fly_read_int64(path, -1);
                g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/energy_full", name);
                gint64 full = fly_read_int64(path, -1);
                if (now >= 0 && full > 0)
                    info->percent = (int)((now * 100) / full);
            }

            g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/status", name);
            if (!fly_read_file(path, info->status, sizeof info->status))
                g_strlcpy(info->status, "Unknown", sizeof info->status);

            g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/power_now", name);
            gint64 power_uw = fly_read_int64(path, -1);
            if (power_uw > 0)
                info->power_w = (double)power_uw / 1000000.0;

            g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/energy_now", name);
            gint64 energy_uw = fly_read_int64(path, -1);
            if (energy_uw > 0)
                info->energy_wh = (double)energy_uw / 1000000.0;
        } else {
            g_snprintf(path, sizeof path, "/sys/class/power_supply/%s/online", name);
            if (fly_read_int(path, 0) > 0)
                info->ac_online = TRUE;
        }
    }
    g_dir_close(dir);
}

static char *sysfs_profile(void)
{
    char *value = fly_read_string("/sys/firmware/acpi/platform_profile");
    if (value && (*value == '\0')) {
        g_free(value);
        return NULL;
    }
    return value;
}

static struct json_object *sysfs_profile_choices(void)
{
    struct json_object *array = json_object_new_array();
    char *value = fly_read_string("/sys/firmware/acpi/platform_profile_choices");
    if (!value)
        return array;

    char **parts = g_strsplit_set(value, " \t", -1);
    for (int i = 0; parts[i]; i++) {
        if (parts[i][0] != '\0')
            json_object_array_add(array, json_object_new_string(parts[i]));
    }
    g_strfreev(parts);
    g_free(value);
    return array;
}

static void ppd_profile(Power *p, char *out, size_t out_size,
                        struct json_object **profiles)
{
    out[0] = '\0';
    *profiles = NULL;

    if (p->proxy) {
        GVariant *active = g_dbus_proxy_get_cached_property(p->proxy, "ActiveProfile");
        if (active && g_variant_is_of_type(active, G_VARIANT_TYPE_STRING))
            g_strlcpy(out, g_variant_get_string(active, NULL), out_size);
        if (active)
            g_variant_unref(active);

        GVariant *list = g_dbus_proxy_get_cached_property(p->proxy, "Profiles");
        if (list && g_variant_is_of_type(list, G_VARIANT_TYPE("aa{sv}"))) {
            *profiles = json_object_new_array();
            GVariantIter iter;
            GVariant *dict;
            g_variant_iter_init(&iter, list);
            while ((dict = g_variant_iter_next_value(&iter)) != NULL) {
                GVariant *value = g_variant_lookup_value(dict, "Profile",
                                                         G_VARIANT_TYPE_STRING);
                if (value) {
                    json_object_array_add(*profiles,
                                          json_object_new_string(g_variant_get_string(value, NULL)));
                    g_variant_unref(value);
                }
                g_variant_unref(dict);
            }
        }
        if (list)
            g_variant_unref(list);
    }

    if (out[0] == '\0') {
        char *profile = sysfs_profile();
        if (profile) {
            g_strlcpy(out, profile, out_size);
            g_free(profile);
        }
    }
    if (!*profiles)
        *profiles = sysfs_profile_choices();
}

static struct json_object *power_build(Power *p)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "available", json_object_new_boolean(TRUE));

    BatteryInfo battery;
    read_battery(&battery);
    json_object_object_add(root, "battery",
                           json_object_new_boolean(battery.have_battery));
    json_object_object_add(root, "ac_online",
                           json_object_new_boolean(battery.ac_online));
    if (battery.have_battery) {
        json_object_object_add(root, "percent",
                               json_object_new_int(battery.percent));
        json_object_object_add(root, "status",
                               json_object_new_string(battery.status));
        json_object_object_add(root, "device",
                               json_object_new_string(battery.name));
        if (battery.power_w > 0.0)
            json_object_object_add(root, "power_w",
                                   json_object_new_double(battery.power_w));
        if (battery.energy_wh > 0.0)
            json_object_object_add(root, "energy_wh",
                                   json_object_new_double(battery.energy_wh));
    }

    char profile[64];
    struct json_object *profiles = NULL;
    ppd_profile(p, profile, sizeof profile, &profiles);
    json_object_object_add(root, "profile",
                           json_object_new_string(profile));
    json_object_object_add(root, "profiles",
                           profiles ? profiles : json_object_new_array());
    json_object_object_add(root, "profile_service",
                           json_object_new_boolean(p->proxy != NULL));
    return root;
}

static gboolean power_refresh(gpointer data)
{
    Power *p = data;
    struct json_object *snap = power_build(p);
    char *fingerprint = g_strdup(json_object_to_json_string_ext(
        snap, JSON_C_TO_STRING_PLAIN));
    if (g_strcmp0(fingerprint, p->fingerprint) != 0) {
        g_free(p->fingerprint);
        p->fingerprint = fingerprint;
        if (p->snap)
            json_object_put(p->snap);
        p->snap = snap;
        fly_bus_emit(p->bus, "power", json_object_get(snap));
    } else {
        g_free(fingerprint);
        json_object_put(snap);
    }
    return G_SOURCE_CONTINUE;
}

static void on_ppd_properties(GDBusProxy *proxy, GVariant *changed,
                              GStrv invalidated, gpointer data)
{
    (void)proxy;
    (void)changed;
    (void)invalidated;
    power_refresh(data);
}

static void on_profile_set(GObject *source, GAsyncResult *res, gpointer data)
{
    (void)data;
    GError *error = NULL;
    GVariant *reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), res, &error);
    if (!reply) {
        g_warning("falha ao definir perfil de energia: %s",
                  error ? error->message : "erro desconhecido");
        g_clear_error(&error);
        return;
    }
    g_variant_unref(reply);
}

static gboolean profile_is_known(Power *p, const char *name)
{
    GVariant *list = p->proxy
        ? g_dbus_proxy_get_cached_property(p->proxy, "Profiles")
        : NULL;
    gboolean found = FALSE;
    if (list && g_variant_is_of_type(list, G_VARIANT_TYPE("aa{sv}"))) {
        GVariantIter iter;
        GVariant *dict;
        g_variant_iter_init(&iter, list);
        while ((dict = g_variant_iter_next_value(&iter)) != NULL) {
            GVariant *value = g_variant_lookup_value(dict, "Profile",
                                                     G_VARIANT_TYPE_STRING);
            if (value) {
                if (g_strcmp0(g_variant_get_string(value, NULL), name) == 0)
                    found = TRUE;
                g_variant_unref(value);
            }
            g_variant_unref(dict);
            if (found)
                break;
        }
    }
    if (list)
        g_variant_unref(list);
    if (found)
        return TRUE;

    struct json_object *choices = sysfs_profile_choices();
    for (size_t i = 0; i < json_object_array_length(choices); i++) {
        struct json_object *item = json_object_array_get_idx(choices, i);
        if (g_strcmp0(json_object_get_string(item), name) == 0) {
            found = TRUE;
            break;
        }
    }
    json_object_put(choices);
    return found;
}

static gboolean power_command(FlyModule *self, const char *action,
                              struct json_object *arg,
                              struct json_object **result, GError **error)
{
    Power *p = (Power *)self;
    if (g_strcmp0(action, "set-profile") != 0 && g_strcmp0(action, "profile") != 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "power não aceita o comando '%s'", action ? action : "");
        return FALSE;
    }
    if (!p->proxy) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "power-profiles-daemon indisponível");
        return FALSE;
    }

    const char *name = NULL;
    if (arg && json_object_is_type(arg, json_type_string))
        name = json_object_get_string(arg);
    else if (arg)
        name = fly_json_get_string(arg, "profile");
    if (!name || !*name) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "perfil vazio");
        return FALSE;
    }
    if (!profile_is_known(p, name)) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                    "perfil desconhecido: %s", name);
        return FALSE;
    }

    g_dbus_proxy_call(p->proxy, "org.freedesktop.DBus.Properties.Set",
                      g_variant_new("(ssv)", PPD_IFACE, "ActiveProfile",
                                    g_variant_new_string(name)),
                      G_DBUS_CALL_FLAGS_NONE, 3000, NULL,
                      on_profile_set, p);
    if (result) {
        struct json_object *ok = json_object_new_object();
        json_object_object_add(ok, "profile", json_object_new_string(name));
        json_object_object_add(ok, "pending", json_object_new_boolean(TRUE));
        *result = ok;
    }
    return TRUE;
}

static gboolean power_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Power *p = (Power *)self;
    p->bus = bus;
    p->snap = json_object_new_object();
    json_object_object_add(p->snap, "available", json_object_new_boolean(FALSE));
    p->fingerprint = g_strdup("");

    GError *local = NULL;
    p->proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, NULL,
        PPD_BUS, PPD_PATH, PPD_IFACE, NULL, &local);
    if (!p->proxy) {
        g_debug("power-profiles-daemon indisponível: %s",
                local ? local->message : "sem barramento de sistema");
        g_clear_error(&local);
    } else {
        g_signal_connect(p->proxy, "g-properties-changed",
                         G_CALLBACK(on_ppd_properties), p);
    }

    power_refresh(p);
    p->timer = g_timeout_add_seconds(15, power_refresh, p);
    return TRUE;
}

static void power_stop(FlyModule *self)
{
    Power *p = (Power *)self;
    if (p->timer) {
        g_source_remove(p->timer);
        p->timer = 0;
    }
    if (p->proxy) {
        g_signal_handlers_disconnect_by_data(p->proxy, p);
        g_object_unref(p->proxy);
        p->proxy = NULL;
    }
    if (p->snap) {
        json_object_put(p->snap);
        p->snap = NULL;
    }
    g_free(p->fingerprint);
    p->fingerprint = NULL;
}

static struct json_object *power_snapshot(FlyModule *self)
{
    Power *p = (Power *)self;
    return p->snap ? json_object_get(p->snap) : json_object_new_object();
}

FlyModule *fly_power_module_new(void)
{
    Power *p = g_new0(Power, 1);
    p->base.name = "power";
    p->base.start = power_start;
    p->base.stop = power_stop;
    p->base.snapshot = power_snapshot;
    p->base.command = power_command;
    return &p->base;
}
