/*
 * module_monitor.c — FlyMonitor: CPU, memória, disco, carga e temperatura.
 *
 * Lê apenas /proc e /sys. Não executa comandos externos e não mantém
 * threads: a atualização acontece no loop principal do FlyCore a cada 2 s.
 */
#include "flycore.h"
#include "util.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    guint timer;
    guint64 prev_total;
    guint64 prev_idle;
    gboolean have_cpu;
} Monitor;

static gboolean monitor_tick(gpointer data);

static void read_cpu(Monitor *m, guint64 *total_out, guint64 *idle_out)
{
    char buf[512];
    if (!fly_read_file("/proc/stat", buf, sizeof buf)) {
        *total_out = 0;
        *idle_out = 0;
        return;
    }

    char *line = buf;
    if (strncmp(line, "cpu ", 4) != 0) {
        *total_out = 0;
        *idle_out = 0;
        return;
    }

    unsigned long long values[8] = {0};
    int parsed = sscanf(line + 4, "%llu %llu %llu %llu %llu %llu %llu %llu",
                        &values[0], &values[1], &values[2], &values[3],
                        &values[4], &values[5], &values[6], &values[7]);
    if (parsed < 4) {
        *total_out = 0;
        *idle_out = 0;
        return;
    }

    guint64 total = 0;
    for (int i = 0; i < parsed && i < 8; i++)
        total += values[i];
    *total_out = total;
    *idle_out = values[3] + (parsed > 4 ? values[4] : 0);
}

static double read_load(int which)
{
    double load[3] = {0.0, 0.0, 0.0};
    char buf[128];
    if (!fly_read_file("/proc/loadavg", buf, sizeof buf))
        return 0.0;
    if (sscanf(buf, "%lf %lf %lf", &load[0], &load[1], &load[2]) < 3)
        return 0.0;
    if (which < 0 || which > 2)
        return 0.0;
    return load[which];
}

static void read_mem(guint64 *total, guint64 *available,
                     guint64 *swap_total, guint64 *swap_free)
{
    *total = *available = *swap_total = *swap_free = 0;
    char *contents = NULL;
    gsize length = 0;
    if (!g_file_get_contents("/proc/meminfo", &contents, &length, NULL))
        return;

    char **lines = g_strsplit(contents, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        guint64 kb = 0;
        if (sscanf(lines[i], "MemTotal: %" G_GUINT64_FORMAT " kB", &kb) == 1)
            *total = kb * 1024;
        else if (sscanf(lines[i], "MemAvailable: %" G_GUINT64_FORMAT " kB", &kb) == 1)
            *available = kb * 1024;
        else if (sscanf(lines[i], "SwapTotal: %" G_GUINT64_FORMAT " kB", &kb) == 1)
            *swap_total = kb * 1024;
        else if (sscanf(lines[i], "SwapFree: %" G_GUINT64_FORMAT " kB", &kb) == 1)
            *swap_free = kb * 1024;
    }
    g_strfreev(lines);
    g_free(contents);
}

static int count_processes(void)
{
    DIR *dir = opendir("/proc");
    if (!dir)
        return 0;

    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        if (name[0] < '0' || name[0] > '9')
            continue;
        gboolean numeric = TRUE;
        for (const char *p = name; *p; p++) {
            if (*p < '0' || *p > '9') {
                numeric = FALSE;
                break;
            }
        }
        if (numeric)
            count++;
    }
    closedir(dir);
    return count;
}

static double read_temperature(void)
{
    GDir *dir = g_dir_open("/sys/class/thermal", 0, NULL);
    if (!dir)
        return -1.0;

    double hottest = -1.0;
    const char *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        if (!g_str_has_prefix(name, "thermal_zone"))
            continue;
        char path[512];
        g_snprintf(path, sizeof path, "/sys/class/thermal/%s/temp", name);
        gint64 milli = fly_read_int64(path, G_MININT64);
        if (milli == G_MININT64)
            continue;
        double celsius = (double)milli / 1000.0;
        if (celsius > 200.0) /* alguns firmware expõem décimos de grau */
            celsius /= 10.0;
        if (celsius > hottest)
            hottest = celsius;
    }
    g_dir_close(dir);
    return hottest;
}

static double read_uptime(void)
{
    char buf[128];
    if (!fly_read_file("/proc/uptime", buf, sizeof buf))
        return 0.0;
    double uptime = 0.0;
    if (sscanf(buf, "%lf", &uptime) != 1)
        return 0.0;
    return uptime;
}

static struct json_object *monitor_build(Monitor *m)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "available", json_object_new_boolean(TRUE));

    guint64 total = 0, idle = 0;
    read_cpu(m, &total, &idle);
    double cpu = 0.0;
    if (m->have_cpu && total > m->prev_total) {
        guint64 dtotal = total - m->prev_total;
        guint64 didle = idle >= m->prev_idle ? idle - m->prev_idle : 0;
        if (dtotal > 0)
            cpu = 100.0 * (double)(dtotal - MIN(didle, dtotal)) / (double)dtotal;
        if (cpu < 0.0)
            cpu = 0.0;
        if (cpu > 100.0)
            cpu = 100.0;
    }
    m->prev_total = total;
    m->prev_idle = idle;
    m->have_cpu = TRUE;
    json_object_object_add(root, "cpu_percent",
                           json_object_new_double(cpu));

    json_object_object_add(root, "load1", json_object_new_double(read_load(0)));
    json_object_object_add(root, "load5", json_object_new_double(read_load(1)));
    json_object_object_add(root, "load15", json_object_new_double(read_load(2)));

    guint64 mem_total = 0, mem_available = 0, swap_total = 0, swap_free = 0;
    read_mem(&mem_total, &mem_available, &swap_total, &swap_free);
    json_object_object_add(root, "mem_total",
                           json_object_new_int64((gint64)mem_total));
    json_object_object_add(root, "mem_available",
                           json_object_new_int64((gint64)mem_available));
    json_object_object_add(root, "mem_used",
                           json_object_new_int64((gint64)(mem_total >= mem_available
                                                              ? mem_total - mem_available
                                                              : 0)));
    json_object_object_add(root, "swap_total",
                           json_object_new_int64((gint64)swap_total));
    json_object_object_add(root, "swap_free",
                           json_object_new_int64((gint64)swap_free));

    struct statvfs fs;
    if (statvfs("/", &fs) == 0) {
        guint64 total_bytes = (guint64)fs.f_blocks * fs.f_frsize;
        guint64 free_bytes = (guint64)fs.f_bavail * fs.f_frsize;
        json_object_object_add(root, "disk_total",
                               json_object_new_int64((gint64)total_bytes));
        json_object_object_add(root, "disk_free",
                               json_object_new_int64((gint64)free_bytes));
        json_object_object_add(root, "disk_used",
                               json_object_new_int64((gint64)(total_bytes - free_bytes)));
    }

    json_object_object_add(root, "processes",
                           json_object_new_int(count_processes()));

    double temp = read_temperature();
    if (temp >= 0.0)
        json_object_object_add(root, "temperature_c",
                               json_object_new_double(temp));

    json_object_object_add(root, "uptime_s",
                           json_object_new_double(read_uptime()));
    json_object_object_add(root, "timestamp_ms",
                           json_object_new_int64((gint64)fly_now_ms()));
    return root;
}

static gboolean monitor_tick(gpointer data)
{
    Monitor *m = data;
    struct json_object *snap = monitor_build(m);
    if (m->snap)
        json_object_put(m->snap);
    m->snap = snap;
    fly_bus_emit(m->bus, "monitor", json_object_get(snap));
    return G_SOURCE_CONTINUE;
}

static gboolean monitor_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Monitor *m = (Monitor *)self;
    m->bus = bus;
    m->snap = json_object_new_object();
    json_object_object_add(m->snap, "available", json_object_new_boolean(TRUE));
    monitor_tick(m);
    m->timer = g_timeout_add_seconds(2, monitor_tick, m);
    return TRUE;
}

static void monitor_stop(FlyModule *self)
{
    Monitor *m = (Monitor *)self;
    if (m->timer) {
        g_source_remove(m->timer);
        m->timer = 0;
    }
    if (m->snap) {
        json_object_put(m->snap);
        m->snap = NULL;
    }
}

static struct json_object *monitor_snapshot(FlyModule *self)
{
    Monitor *m = (Monitor *)self;
    return m->snap ? json_object_get(m->snap) : json_object_new_object();
}

static gboolean monitor_command(FlyModule *self, const char *action,
                                struct json_object *arg,
                                struct json_object **result, GError **error)
{
    (void)self;
    (void)arg;
    (void)result;
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                "monitor não aceita o comando '%s'", action ? action : "");
    return FALSE;
}

FlyModule *fly_monitor_module_new(void)
{
    Monitor *m = g_new0(Monitor, 1);
    m->base.name = "monitor";
    m->base.start = monitor_start;
    m->base.stop = monitor_stop;
    m->base.snapshot = monitor_snapshot;
    m->base.command = monitor_command;
    return &m->base;
}
