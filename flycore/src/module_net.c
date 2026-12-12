/*
 * module_net.c — FlyNet: interfaces, endereços, rota padrão e conectividade.
 *
 * Usa getifaddrs + sysfs/procfs. O GNetworkMonitor (netlink) avisa quando a
 * conectividade muda; o restante é amostrado a cada 5 s e só é publicado se
 * o estado realmente mudou.
 */
#include "flycore.h"
#include "util.h"

#include <arpa/inet.h>
#include <gio/gio.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <string.h>
#include <sys/socket.h>

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    char *fingerprint;
    guint timer;
    GNetworkMonitor *gmon;
    gulong gmon_signal;
} Net;

typedef struct {
    char name[IFNAMSIZ];
    gboolean wireless;
    gboolean up;
    char state[32];
    struct json_object *addresses;
} IfaceInfo;

static void iface_info_free(gpointer data)
{
    IfaceInfo *info = data;
    if (info->addresses)
        json_object_put(info->addresses);
    g_free(info);
}

static gboolean net_refresh(gpointer data);

static gboolean is_virtual(const char *name)
{
    static const char *prefixes[] = {
        "lo", "docker", "veth", "virbr", "br-", "tun", "tap", "wg",
        "vnet", "macvtap", "zt", "tailscale", NULL
    };
    for (int i = 0; prefixes[i]; i++) {
        if (g_str_has_prefix(name, prefixes[i]))
            return TRUE;
    }
    return FALSE;
}

static gboolean iface_is_wireless(const char *name)
{
    if (g_str_has_prefix(name, "wl"))
        return TRUE;
    char path[256];
    g_snprintf(path, sizeof path, "/sys/class/net/%s/wireless", name);
    return g_file_test(path, G_FILE_TEST_IS_DIR);
}

static void add_address(IfaceInfo *info, int family, const char *address)
{
    if (!address || !*address)
        return;
    struct json_object *entry = json_object_new_object();
    json_object_object_add(entry, "family",
                           json_object_new_string(family == AF_INET ? "ipv4" : "ipv6"));
    json_object_object_add(entry, "address", json_object_new_string(address));
    json_object_array_add(info->addresses, entry);
}

static char *default_iface(void)
{
    char *contents = NULL;
    if (!g_file_get_contents("/proc/net/route", &contents, NULL, NULL))
        return NULL;

    char *result = NULL;
    char **lines = g_strsplit(contents, "\n", -1);
    for (int i = 1; lines[i]; i++) {
        char iface[IFNAMSIZ] = {0};
        unsigned dest = 0, gateway = 0, flags = 0;
        if (sscanf(lines[i], "%15s %x %x %x", iface, &dest, &gateway, &flags) < 4)
            continue;
        if (dest == 0 && (flags & 0x2)) {
            result = g_strdup(iface);
            break;
        }
    }
    g_strfreev(lines);
    g_free(contents);
    return result;
}

static int wireless_signal(const char *iface)
{
    char *contents = NULL;
    if (!g_file_get_contents("/proc/net/wireless", &contents, NULL, NULL))
        return -1;

    int signal = -1;
    char **lines = g_strsplit(contents, "\n", -1);
    for (int i = 2; lines[i]; i++) {
        char name[IFNAMSIZ] = {0};
        double quality = 0.0;
        if (sscanf(lines[i], " %15[^:]: %*d %lf", name, &quality) == 2 &&
            g_strcmp0(name, iface) == 0) {
            signal = (int)quality;
            break;
        }
    }
    g_strfreev(lines);
    g_free(contents);
    return signal;
}

static struct json_object *net_build(Net *n)
{
    (void)n;
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "available", json_object_new_boolean(TRUE));

    GHashTable *table = g_hash_table_new_full(g_str_hash, g_str_equal,
                                              g_free, iface_info_free);
    struct ifaddrs *ifas = NULL;
    if (getifaddrs(&ifas) == 0) {
        for (struct ifaddrs *ifa = ifas; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_name || is_virtual(ifa->ifa_name))
                continue;
            IfaceInfo *info = g_hash_table_lookup(table, ifa->ifa_name);
            if (!info) {
                info = g_new0(IfaceInfo, 1);
                g_strlcpy(info->name, ifa->ifa_name, sizeof info->name);
                info->wireless = iface_is_wireless(ifa->ifa_name);
                info->up = (ifa->ifa_flags & IFF_UP) != 0;
                info->addresses = json_object_new_array();
                char path[256];
                g_snprintf(path, sizeof path, "/sys/class/net/%s/operstate",
                           ifa->ifa_name);
                char state[32] = {0};
                if (fly_read_file(path, state, sizeof state))
                    g_strlcpy(info->state, state, sizeof info->state);
                g_hash_table_insert(table, g_strdup(ifa->ifa_name), info);
            }
            if (!ifa->ifa_addr)
                continue;
            if (ifa->ifa_addr->sa_family == AF_INET) {
                char buf[INET_ADDRSTRLEN] = {0};
                struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
                if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof buf))
                    add_address(info, AF_INET, buf);
            } else if (ifa->ifa_addr->sa_family == AF_INET6) {
                char buf[INET6_ADDRSTRLEN] = {0};
                struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)ifa->ifa_addr;
                if (inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof buf) &&
                    !g_str_has_prefix(buf, "fe80:"))
                    add_address(info, AF_INET6, buf);
            }
        }
        freeifaddrs(ifas);
    }

    char *def = default_iface();
    json_object_object_add(root, "default_iface",
                           def ? json_object_new_string(def)
                               : json_object_new_string(""));
    json_object_object_add(root, "type", json_object_new_string(""));

    guint iface_count = 0;
    struct json_object *interfaces = json_object_new_array();
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, table);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        IfaceInfo *info = value;
        struct json_object *entry = json_object_new_object();
        json_object_object_add(entry, "name", json_object_new_string(info->name));
        json_object_object_add(entry, "type",
                               json_object_new_string(info->wireless ? "wifi" : "ethernet"));
        json_object_object_add(entry, "up", json_object_new_boolean(info->up));
        json_object_object_add(entry, "state", json_object_new_string(info->state));
        json_object_object_add(entry, "addresses",
                               json_object_get(info->addresses));
        json_object_array_add(interfaces, entry);
        iface_count++;
    }

    if (def) {
        IfaceInfo *info = g_hash_table_lookup(table, def);
        if (info) {
            json_object_object_add(root, "type",
                                   json_object_new_string(info->wireless ? "wifi" : "ethernet"));
            if (info->wireless) {
                int signal = wireless_signal(def);
                if (signal >= 0)
                    json_object_object_add(root, "signal",
                                           json_object_new_int(signal));
            }
        }
    }

    json_object_object_add(root, "interfaces", interfaces);
    json_object_object_add(root, "interface_count",
                           json_object_new_int((gint)iface_count));

    GNetworkConnectivity connectivity = G_NETWORK_CONNECTIVITY_LOCAL;
    if (n->gmon)
        connectivity = g_network_monitor_get_connectivity(n->gmon);
    const char *connectivity_name = "unknown";
    switch (connectivity) {
    case G_NETWORK_CONNECTIVITY_FULL:
        connectivity_name = "full";
        break;
    case G_NETWORK_CONNECTIVITY_LIMITED:
        connectivity_name = "limited";
        break;
    case G_NETWORK_CONNECTIVITY_PORTAL:
        connectivity_name = "portal";
        break;
    case G_NETWORK_CONNECTIVITY_LOCAL:
        connectivity_name = "local";
        break;
    default:
        break;
    }
    json_object_object_add(root, "connectivity",
                           json_object_new_string(connectivity_name));
    json_object_object_add(root, "online",
                           json_object_new_boolean(connectivity == G_NETWORK_CONNECTIVITY_FULL ||
                                                   connectivity == G_NETWORK_CONNECTIVITY_LIMITED));

    g_hash_table_destroy(table);
    g_free(def);
    return root;
}

static gboolean net_refresh(gpointer data)
{
    Net *n = data;
    struct json_object *snap = net_build(n);
    char *fingerprint = g_strdup(json_object_to_json_string_ext(
        snap, JSON_C_TO_STRING_PLAIN));
    gboolean changed = g_strcmp0(fingerprint, n->fingerprint) != 0;
    if (changed) {
        g_free(n->fingerprint);
        n->fingerprint = fingerprint;
        if (n->snap)
            json_object_put(n->snap);
        n->snap = snap;
        fly_bus_emit(n->bus, "net", json_object_get(snap));
    } else {
        g_free(fingerprint);
        json_object_put(snap);
    }
    return G_SOURCE_CONTINUE;
}

static void on_network_changed(GNetworkMonitor *monitor, gboolean available,
                               gpointer data)
{
    (void)monitor;
    (void)available;
    net_refresh(data);
}

static gboolean net_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Net *n = (Net *)self;
    n->bus = bus;
    n->snap = json_object_new_object();
    json_object_object_add(n->snap, "available", json_object_new_boolean(FALSE));
    n->fingerprint = g_strdup("");
    n->gmon = g_network_monitor_get_default();
    if (n->gmon) {
        n->gmon_signal = g_signal_connect(n->gmon, "network-changed",
                                          G_CALLBACK(on_network_changed), n);
    }
    net_refresh(n);
    n->timer = g_timeout_add_seconds(5, net_refresh, n);
    return TRUE;
}

static void net_stop(FlyModule *self)
{
    Net *n = (Net *)self;
    if (n->timer) {
        g_source_remove(n->timer);
        n->timer = 0;
    }
    if (n->gmon && n->gmon_signal) {
        g_signal_handler_disconnect(n->gmon, n->gmon_signal);
        n->gmon_signal = 0;
    }
    if (n->snap) {
        json_object_put(n->snap);
        n->snap = NULL;
    }
    g_free(n->fingerprint);
    n->fingerprint = NULL;
}

static struct json_object *net_snapshot(FlyModule *self)
{
    Net *n = (Net *)self;
    return n->snap ? json_object_get(n->snap) : json_object_new_object();
}

static gboolean net_command(FlyModule *self, const char *action,
                            struct json_object *arg,
                            struct json_object **result, GError **error)
{
    (void)self;
    (void)arg;
    (void)result;
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                "net não aceita o comando '%s'", action ? action : "");
    return FALSE;
}

FlyModule *fly_net_module_new(void)
{
    Net *n = g_new0(Net, 1);
    n->base.name = "net";
    n->base.start = net_start;
    n->base.stop = net_stop;
    n->base.snapshot = net_snapshot;
    n->base.command = net_command;
    return &n->base;
}
