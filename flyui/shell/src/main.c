/*
 * flyui-shell — barra superior do FlyOS.
 *
 * A barra não faz polling de swaymsg/pactl. Ela mantém uma conexão com o
 * FlyCore (Unix Domain Socket, JSON por linha) e atualiza somente o widget
 * cujo estado mudou. O relógio é agendado para o próximo minuto.
 */
#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <glib-unix.h>
#include <gtk/gtk.h>
#include <gtk-layer-shell.h>
#include <json-c/json.h>

#define BAR_HEIGHT 38
#define WORKSPACES 5
#define RECONNECT_MS 2000
#define MAX_LINE (64 * 1024)

typedef struct {
    GtkWidget *window;
    GtkWidget *clock;
    GtkWidget *monitor_button;
    GtkWidget *monitor_box;
    GtkWidget *monitor_label;
    GtkWidget *battery_box;
    GtkWidget *battery_icon;
    GtkWidget *battery_label;
    GtkWidget *volume_button;
    GtkWidget *volume_icon;
    GtkWidget *network_button;
    GtkWidget *network_icon;
    GtkWidget *workspace_buttons[WORKSPACES];
    char css_path[512];

    int fd;
    guint in_watch;
    guint out_watch;
    guint reconnect_id;
    guint clock_timer;
    gboolean connected;
    gboolean shutting_down;
    guint next_id;
    GByteArray *inbuf;
    GString *outbuf;
    gsize out_offset;

    int battery_state; /* -1 oculto, 0 visível */
    int battery_percent;
    gboolean battery_charging;
    char power_profile[32];

    int volume_state;
    int volume;
    gboolean muted;

    int net_state;
    char net_iface[64];
    char net_type[16];
    int net_signal;
    gboolean net_online;

    int ws_state[WORKSPACES];
    gboolean monitor_valid;
    char monitor_text[80];

    char clock_text[64];
    char clock_tip[256];
} FlyUI;

static FlyUI ui = { .fd = -1, .battery_state = -1, .volume_state = -1,
                    .net_state = -1 };

static gboolean json_get_int64(struct json_object *obj, const char *key,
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
    return FALSE;
}

static gboolean json_get_bool(struct json_object *obj, const char *key,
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

static const char *json_get_string(struct json_object *obj, const char *key)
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

static void client_disconnect(void);

static void spawn(const char *command)
{
    GError *error = NULL;
    if (!g_spawn_command_line_async(command, &error)) {
        g_warning("falha ao executar '%s': %s", command,
                  error ? error->message : "erro desconhecido");
        g_clear_error(&error);
    }
}

static char *flyui_socket_path(void)
{
    const char *env = g_getenv("FLYCORE_SOCKET");
    if (env && *env)
        return g_strdup(env);
    const char *runtime = g_getenv("XDG_RUNTIME_DIR");
    if (runtime && *runtime)
        return g_build_filename(runtime, "flycore.sock", NULL);
    return g_strdup_printf("%s/flycore-%u.sock", g_get_tmp_dir(),
                           (unsigned)getuid());
}

static int flush_output(void)
{
    if (ui.fd < 0)
        return -1;
    while (ui.out_offset < ui.outbuf->len) {
        ssize_t n = send(ui.fd, ui.outbuf->str + ui.out_offset,
                         ui.outbuf->len - ui.out_offset, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                return 0;
            return -1;
        }
        if (n == 0)
            return -1;
        ui.out_offset += (gsize)n;
    }
    g_string_truncate(ui.outbuf, 0);
    ui.out_offset = 0;
    return 1;
}

static gboolean on_writable(gint fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    (void)data;
    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        ui.out_watch = 0;
        client_disconnect();
        return G_SOURCE_REMOVE;
    }
    int status = flush_output();
    if (status == 1) {
        ui.out_watch = 0;
        return G_SOURCE_REMOVE;
    }
    if (status < 0) {
        ui.out_watch = 0;
        client_disconnect();
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void queue_line(const char *line)
{
    if (!ui.connected || ui.fd < 0 || !line)
        return;
    g_string_append(ui.outbuf, line);
    if (ui.out_watch != 0)
        return;
    int status = flush_output();
    if (status == 0)
        ui.out_watch = g_unix_fd_add(ui.fd, G_IO_OUT | G_IO_HUP | G_IO_ERR,
                                     on_writable, NULL);
    else if (status < 0)
        client_disconnect();
}

static void queue_json(struct json_object *obj)
{
    char *line = json_object_to_json_string_ext(
        obj, JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
    if (line) {
        char *with_newline = g_strdup_printf("%s\n", line);
        queue_line(with_newline);
        g_free(with_newline);
    }
    json_object_put(obj);
}

static guint next_id(void)
{
    if (++ui.next_id == 0)
        ui.next_id = 1;
    return ui.next_id;
}

static struct json_object *request_new(const char *cmd)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "v", json_object_new_int(1));
    json_object_object_add(root, "id", json_object_new_int((gint)next_id()));
    json_object_object_add(root, "cmd", json_object_new_string(cmd));
    return root;
}

static void send_command(const char *module, const char *action,
                         struct json_object *arg)
{
    if (!ui.connected)
        return;
    struct json_object *request = request_new(module);
    json_object_object_add(request, "action", json_object_new_string(action));
    if (arg)
        json_object_object_add(request, "arg", arg);
    queue_json(request);
}

static void subscribe_core(void)
{
    struct json_object *request = request_new("subscribe");
    struct json_object *events = json_object_new_array();
    const char *names[] = { "monitor", "power", "net", "audio", "sway", NULL };
    for (int i = 0; names[i]; i++)
        json_object_array_add(events, json_object_new_string(names[i]));
    json_object_object_add(request, "events", events);
    queue_json(request);
}

static gboolean reconnect_core(gpointer data);

static void schedule_reconnect(void)
{
    if (ui.shutting_down || ui.reconnect_id != 0)
        return;
    ui.reconnect_id = g_timeout_add(RECONNECT_MS, reconnect_core, NULL);
}

static void reset_status_widgets(void)
{
    if (ui.battery_box)
        gtk_widget_set_visible(ui.battery_box, FALSE);
    if (ui.monitor_button)
        gtk_widget_set_visible(ui.monitor_button, FALSE);
    if (ui.volume_button)
        gtk_widget_set_visible(ui.volume_button, FALSE);
    if (ui.network_button) {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.network_icon),
                                     "network-offline-symbolic",
                                     GTK_ICON_SIZE_MENU);
        gtk_widget_set_tooltip_text(ui.network_button, "FlyCore desconectado");
    }
    ui.battery_state = -1;
    ui.volume_state = -1;
    ui.net_state = -1;
    ui.monitor_valid = FALSE;
    for (int i = 0; i < WORKSPACES; i++)
        ui.ws_state[i] = -1;
}

static void client_disconnect(void)
{
    if (ui.in_watch) {
        g_source_remove(ui.in_watch);
        ui.in_watch = 0;
    }
    if (ui.out_watch) {
        g_source_remove(ui.out_watch);
        ui.out_watch = 0;
    }
    if (ui.fd >= 0) {
        close(ui.fd);
        ui.fd = -1;
    }
    ui.connected = FALSE;
    if (ui.inbuf)
        g_byte_array_set_size(ui.inbuf, 0);
    if (ui.outbuf)
        g_string_truncate(ui.outbuf, 0);
    ui.out_offset = 0;
    /* Durante o encerramento a árvore GTK já pode ter sido destruída. */
    if (!ui.shutting_down)
        reset_status_widgets();
    schedule_reconnect();
}

static void apply_sway(struct json_object *data)
{
    struct json_object *workspaces = data;
    if (json_object_is_type(data, json_type_object)) {
        if (!json_object_object_get_ex(data, "workspaces", &workspaces))
            return;
    }
    if (!json_object_is_type(workspaces, json_type_array))
        return;

    int next[WORKSPACES] = {0};
    size_t length = json_object_array_length(workspaces);
    for (size_t i = 0; i < length; i++) {
        struct json_object *ws = json_object_array_get_idx(workspaces, i);
        gint64 number = 0;
        if (!json_get_int64(ws, "num", &number))
            continue;
        if (number < 1 || number > WORKSPACES)
            continue;
        gboolean focused = FALSE, visible = FALSE;
        json_get_bool(ws, "focused", &focused);
        json_get_bool(ws, "visible", &visible);
        next[number - 1] = focused ? 2 : (visible ? 1 : 0);
    }

    for (int i = 0; i < WORKSPACES; i++) {
        if (next[i] == ui.ws_state[i])
            continue;
        GtkStyleContext *context =
            gtk_widget_get_style_context(ui.workspace_buttons[i]);
        gboolean active = next[i] == 2;
        gboolean visible = next[i] >= 1;
        if (active != gtk_style_context_has_class(context, "active")) {
            if (active)
                gtk_style_context_add_class(context, "active");
            else
                gtk_style_context_remove_class(context, "active");
        }
        if (visible != gtk_style_context_has_class(context, "visible")) {
            if (visible)
                gtk_style_context_add_class(context, "visible");
            else
                gtk_style_context_remove_class(context, "visible");
        }
        ui.ws_state[i] = next[i];
    }
}

static const char *battery_icon(int percent, gboolean charging)
{
    if (charging)
        return "battery-good-charging-symbolic";
    if (percent >= 90)
        return "battery-full-symbolic";
    if (percent >= 55)
        return "battery-good-symbolic";
    if (percent >= 30)
        return "battery-caution-symbolic";
    if (percent >= 10)
        return "battery-low-symbolic";
    return "battery-empty-symbolic";
}

static void apply_power(struct json_object *data)
{
    gboolean has_battery = FALSE;
    json_get_bool(data, "battery", &has_battery);
    if (!has_battery) {
        if (ui.battery_state != -1) {
            gtk_widget_set_visible(ui.battery_box, FALSE);
            ui.battery_state = -1;
        }
        return;
    }

    gint64 percent = -1;
    if (!json_get_int64(data, "percent", &percent) || percent < 0 ||
        percent > 100) {
        if (ui.battery_state != -1) {
            gtk_widget_set_visible(ui.battery_box, FALSE);
            ui.battery_state = -1;
        }
        return;
    }

    const char *status = json_get_string(data, "status");
    gboolean charging = status &&
        (strstr(status, "Charging") || strstr(status, "Full"));
    const char *profile = json_get_string(data, "profile");
    g_strlcpy(ui.power_profile, profile ? profile : "", sizeof ui.power_profile);

    if (ui.battery_state != 0 || percent != ui.battery_percent ||
        charging != ui.battery_charging) {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.battery_icon),
                                     battery_icon((int)percent, charging),
                                     GTK_ICON_SIZE_MENU);
        char label[16];
        g_snprintf(label, sizeof label, "%d%%", (int)percent);
        gtk_label_set_text(GTK_LABEL(ui.battery_label), label);
        ui.battery_percent = (int)percent;
        ui.battery_charging = charging;
        ui.battery_state = 0;
        gtk_widget_set_visible(ui.battery_box, TRUE);
    }

    char tip[160];
    if (ui.power_profile[0])
        g_snprintf(tip, sizeof tip, "Bateria %d%% — %s\nPerfil: %s",
                   (int)percent, status ? status : "desconhecido",
                   ui.power_profile);
    else
        g_snprintf(tip, sizeof tip, "Bateria %d%% — %s", (int)percent,
                   status ? status : "desconhecido");
    gtk_widget_set_tooltip_text(ui.battery_box, tip);
}

static const char *volume_icon(int volume, gboolean muted)
{
    if (muted || volume == 0)
        return "audio-volume-muted-symbolic";
    if (volume < 34)
        return "audio-volume-low-symbolic";
    if (volume < 67)
        return "audio-volume-medium-symbolic";
    return "audio-volume-high-symbolic";
}

static void apply_audio(struct json_object *data)
{
    gboolean available = FALSE;
    json_get_bool(data, "available", &available);
    if (!available) {
        if (ui.volume_state != -1) {
            gtk_widget_set_visible(ui.volume_button, FALSE);
            ui.volume_state = -1;
        }
        return;
    }

    gint64 volume = 0;
    if (!json_get_int64(data, "volume", &volume))
        return;
    gboolean muted = FALSE;
    json_get_bool(data, "muted", &muted);

    if (ui.volume_state != 0 || volume != ui.volume || muted != ui.muted) {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.volume_icon),
                                     volume_icon((int)volume, muted),
                                     GTK_ICON_SIZE_MENU);
        char tip[96];
        if (muted)
            g_snprintf(tip, sizeof tip, "Áudio mudo (%d%%) — clique para ativar",
                       (int)volume);
        else
            g_snprintf(tip, sizeof tip, "Volume %d%% — clique para silenciar",
                       (int)volume);
        gtk_widget_set_tooltip_text(ui.volume_button, tip);
        ui.volume = (int)volume;
        ui.muted = muted;
        ui.volume_state = 0;
        gtk_widget_set_visible(ui.volume_button, TRUE);
    }
}

static void apply_net(struct json_object *data)
{
    const char *iface = json_get_string(data, "default_iface");
    const char *type = json_get_string(data, "type");
    gboolean online = FALSE;
    json_get_bool(data, "online", &online);
    gint64 signal = -1;
    json_get_int64(data, "signal", &signal);

    const char *new_iface = iface ? iface : "";
    const char *new_type = type ? type : "";
    int new_signal = (int)signal;
    if (ui.net_state != -1 && g_strcmp0(new_iface, ui.net_iface) == 0 &&
        g_strcmp0(new_type, ui.net_type) == 0 &&
        new_signal == ui.net_signal && online == ui.net_online)
        return;

    g_strlcpy(ui.net_iface, new_iface, sizeof ui.net_iface);
    g_strlcpy(ui.net_type, new_type, sizeof ui.net_type);
    ui.net_signal = new_signal;
    ui.net_online = online;

    char tip[160];
    if (new_iface[0] == '\0') {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.network_icon),
                                     "network-offline-symbolic",
                                     GTK_ICON_SIZE_MENU);
        g_snprintf(tip, sizeof tip, "Sem conexão — clique para configurar");
        ui.net_state = 1;
    } else {
        gboolean wifi = g_strcmp0(new_type, "wifi") == 0;
        const char *icon = !online ? "network-offline-symbolic"
            : (wifi ? "network-wireless-symbolic" : "network-wired-symbolic");
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.network_icon), icon,
                                     GTK_ICON_SIZE_MENU);
        if (wifi && new_signal >= 0)
            g_snprintf(tip, sizeof tip, "Wi-Fi %s — sinal %d%%%s", new_iface,
                       new_signal, online ? "" : " (sem internet)");
        else
            g_snprintf(tip, sizeof tip, "Rede %s%s", new_iface,
                       online ? "" : " (sem internet)");
        ui.net_state = 2;
    }
    gtk_widget_set_tooltip_text(ui.network_button, tip);
}

static void format_bytes(guint64 bytes, char *out, size_t size)
{
    static const char *units[] = { "B", "KiB", "MiB", "GiB", "TiB" };
    double value = (double)bytes;
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        unit++;
    }
    g_snprintf(out, size, "%.1f %s", value, units[unit]);
}

static void apply_monitor(struct json_object *data)
{
    gboolean available = FALSE;
    json_get_bool(data, "available", &available);
    if (!available) {
        if (ui.monitor_valid) {
            gtk_widget_set_visible(ui.monitor_button, FALSE);
            ui.monitor_valid = FALSE;
        }
        return;
    }

    double cpu = 0.0;
    struct json_object *value = NULL;
    if (json_object_object_get_ex(data, "cpu_percent", &value))
        cpu = json_object_get_double(value);
    gint64 used = 0, total = 0;
    json_get_int64(data, "mem_used", &used);
    json_get_int64(data, "mem_total", &total);

    char used_text[32] = "?", total_text[32] = "?";
    format_bytes((guint64)(used > 0 ? used : 0), used_text, sizeof used_text);
    format_bytes((guint64)(total > 0 ? total : 0), total_text, sizeof total_text);

    char text[80];
    g_snprintf(text, sizeof text, "CPU %.0f%%  %s/%s", cpu, used_text, total_text);
    if (!ui.monitor_valid || g_strcmp0(text, ui.monitor_text) != 0) {
        gtk_label_set_text(GTK_LABEL(ui.monitor_label), text);
        g_strlcpy(ui.monitor_text, text, sizeof ui.monitor_text);
        ui.monitor_valid = TRUE;
        gtk_widget_set_visible(ui.monitor_button, TRUE);
    }

    char tip[320];
    double load1 = 0.0, load5 = 0.0;
    if (json_object_object_get_ex(data, "load1", &value))
        load1 = json_object_get_double(value);
    if (json_object_object_get_ex(data, "load5", &value))
        load5 = json_object_get_double(value);
    gint64 processes = 0;
    json_get_int64(data, "processes", &processes);
    gint64 free_disk = 0;
    json_get_int64(data, "disk_free", &free_disk);
    char disk_text[32];
    format_bytes((guint64)(free_disk > 0 ? free_disk : 0), disk_text,
                 sizeof disk_text);

    double temperature = -1.0;
    if (json_object_object_get_ex(data, "temperature_c", &value))
        temperature = json_object_get_double(value);
    if (temperature >= 0.0)
        g_snprintf(tip, sizeof tip,
                   "CPU %.0f%% · carga %.2f / %.2f\nRAM %s de %s\n"
                   "Disco livre %s · %d processos\nTemperatura %.1f °C",
                   cpu, load1, load5, used_text, total_text, disk_text,
                   (int)processes, temperature);
    else
        g_snprintf(tip, sizeof tip,
                   "CPU %.0f%% · carga %.2f / %.2f\nRAM %s de %s\n"
                   "Disco livre %s · %d processos",
                   cpu, load1, load5, used_text, total_text, disk_text,
                   (int)processes);
    gtk_widget_set_tooltip_text(ui.monitor_button, tip);
}

static void handle_event(const char *event, struct json_object *data)
{
    if (!data)
        return;
    if (g_strcmp0(event, "sway") == 0)
        apply_sway(data);
    else if (g_strcmp0(event, "power") == 0)
        apply_power(data);
    else if (g_strcmp0(event, "audio") == 0)
        apply_audio(data);
    else if (g_strcmp0(event, "net") == 0)
        apply_net(data);
    else if (g_strcmp0(event, "monitor") == 0)
        apply_monitor(data);
}

static void handle_response(struct json_object *root)
{
    gboolean ok = TRUE;
    json_get_bool(root, "ok", &ok);
    if (!ok) {
        const char *error = json_get_string(root, "error");
        g_warning("FlyCore: %s", error ? error : "comando rejeitado");
    }
}

static void handle_line(const char *line)
{
    struct json_object *root = json_tokener_parse(line);
    if (!root || !json_object_is_type(root, json_type_object)) {
        if (root)
            json_object_put(root);
        g_debug("FlyUI: linha JSON inválida");
        return;
    }

    const char *event = json_get_string(root, "event");
    if (event) {
        struct json_object *data = NULL;
        json_object_object_get_ex(root, "data", &data);
        handle_event(event, data);
    } else {
        struct json_object *ok = NULL;
        if (json_object_object_get_ex(root, "ok", &ok))
            handle_response(root);
    }
    json_object_put(root);
}

static gboolean on_readable(gint fd, GIOCondition condition, gpointer data)
{
    (void)fd;
    (void)data;
    if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
        ui.in_watch = 0;
        client_disconnect();
        return G_SOURCE_REMOVE;
    }

    guint8 buffer[4096];
    for (;;) {
        ssize_t n = recv(ui.fd, buffer, sizeof buffer, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            ui.in_watch = 0;
            client_disconnect();
            return G_SOURCE_REMOVE;
        }
        if (n == 0) {
            ui.in_watch = 0;
            client_disconnect();
            return G_SOURCE_REMOVE;
        }
        g_byte_array_append(ui.inbuf, buffer, (guint)n);
        if (ui.inbuf->len > MAX_LINE * 2) {
            ui.in_watch = 0;
            client_disconnect();
            return G_SOURCE_REMOVE;
        }
    }

    for (;;) {
        guint8 *newline = memchr(ui.inbuf->data, '\n', ui.inbuf->len);
        if (!newline)
            break;
        gsize length = (gsize)(newline - ui.inbuf->data);
        if (length > MAX_LINE) {
            ui.in_watch = 0;
            client_disconnect();
            return G_SOURCE_REMOVE;
        }
        char *line = g_strndup((const char *)ui.inbuf->data, length);
        g_byte_array_remove_range(ui.inbuf, 0, (guint)(length + 1));
        g_strchomp(line);
        if (*line)
            handle_line(line);
        g_free(line);
    }
    return G_SOURCE_CONTINUE;
}

static gboolean reconnect_core(gpointer data)
{
    (void)data;
    ui.reconnect_id = 0;
    if (ui.shutting_down || ui.connected)
        return G_SOURCE_REMOVE;

    char *path = flyui_socket_path();
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        g_free(path);
        schedule_reconnect();
        return G_SOURCE_REMOVE;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    if (strlen(path) >= sizeof addr.sun_path) {
        close(fd);
        g_free(path);
        schedule_reconnect();
        return G_SOURCE_REMOVE;
    }
    g_strlcpy(addr.sun_path, path, sizeof addr.sun_path);
    int rc = connect(fd, (struct sockaddr *)&addr, sizeof addr);
    g_free(path);
    if (rc < 0) {
        close(fd);
        g_debug("FlyUI: FlyCore ainda não disponível");
        schedule_reconnect();
        return G_SOURCE_REMOVE;
    }

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);

    ui.fd = fd;
    ui.connected = TRUE;
    ui.next_id = 0;
    if (ui.inbuf)
        g_byte_array_set_size(ui.inbuf, 0);
    if (ui.outbuf) {
        g_string_truncate(ui.outbuf, 0);
        ui.out_offset = 0;
    }
    ui.in_watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
                                on_readable, NULL);
    subscribe_core();
    g_message("FlyUI conectada ao FlyCore");
    return G_SOURCE_REMOVE;
}

static void on_launcher_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    spawn("flyui-wofi --show drun");
}

static void on_power_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    spawn("flyui-power-menu");
}

static void on_volume_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    if (ui.connected)
        send_command("audio", "toggle-mute", NULL);
    else
        spawn("pactl set-sink-mute @DEFAULT_SINK@ toggle");
}

static void on_network_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    spawn("foot -e nmtui");
}

static void on_monitor_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    (void)data;
    spawn("foot -e htop");
}

static void on_workspace_clicked(GtkButton *button, gpointer data)
{
    (void)button;
    int number = GPOINTER_TO_INT(data);
    char command[64];
    if (ui.connected) {
        struct json_object *request = request_new("sway");
        json_object_object_add(request, "action",
                               json_object_new_string("workspace"));
        json_object_object_add(request, "arg", json_object_new_int(number));
        queue_json(request);
    } else {
        g_snprintf(command, sizeof command, "swaymsg workspace number %d", number);
        spawn(command);
    }
}

static gboolean update_clock(gpointer data)
{
    (void)data;
    time_t now = time(NULL);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    char line[64];
    char tip[256];
    strftime(line, sizeof line, "%a %e %b  %H:%M", &tm_now);
    strftime(tip, sizeof tip, "%A, %e %B %Y", &tm_now);

    if (g_strcmp0(line, ui.clock_text) != 0) {
        gtk_label_set_text(GTK_LABEL(ui.clock), line);
        g_strlcpy(ui.clock_text, line, sizeof ui.clock_text);
    }
    if (g_strcmp0(tip, ui.clock_tip) != 0) {
        gtk_widget_set_tooltip_text(ui.clock, tip);
        g_strlcpy(ui.clock_tip, tip, sizeof ui.clock_tip);
    }

    int next = 60 - tm_now.tm_sec;
    if (next < 1)
        next = 1;
    ui.clock_timer = g_timeout_add_seconds((guint)next, update_clock, NULL);
    return G_SOURCE_REMOVE;
}

static GtkWidget *icon_button(const char *icon, const char *tooltip,
                              GCallback callback)
{
    GtkWidget *button = gtk_button_new();
    GtkWidget *image = gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_MENU);
    gtk_image_set_pixel_size(GTK_IMAGE(image), 15);
    gtk_button_set_image(GTK_BUTTON(button), image);
    gtk_button_set_always_show_image(GTK_BUTTON(button), TRUE);
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    gtk_widget_set_can_focus(button, FALSE);
    gtk_widget_set_tooltip_text(button, tooltip);
    if (callback)
        g_signal_connect(button, "clicked", callback, NULL);
    return button;
}

static void load_css(void)
{
    GtkCssProvider *provider = gtk_css_provider_new();
    GError *error = NULL;
    const char *env_css = g_getenv("FLYUI_CSS");

    if (env_css && *env_css)
        g_strlcpy(ui.css_path, env_css, sizeof ui.css_path);
    else
        g_strlcpy(ui.css_path, "/usr/share/flyui/flyui-shell.css",
                  sizeof ui.css_path);

    gtk_css_provider_load_from_path(provider, ui.css_path, &error);
    if (error) {
        g_warning("CSS '%s' não carregado: %s", ui.css_path, error->message);
        g_error_free(error);
    }
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

static GtkWidget *build_monitor_button(void)
{
    ui.monitor_button = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(ui.monitor_button), GTK_RELIEF_NONE);
    gtk_widget_set_can_focus(ui.monitor_button, FALSE);
    gtk_widget_set_tooltip_text(ui.monitor_button, "Monitor do sistema");
    g_signal_connect(ui.monitor_button, "clicked",
                     G_CALLBACK(on_monitor_clicked), NULL);

    ui.monitor_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.monitor_box),
                                "metric");
    GtkWidget *icon = gtk_image_new_from_icon_name(
        "utilities-system-monitor-symbolic", GTK_ICON_SIZE_MENU);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 14);
    ui.monitor_label = gtk_label_new("");
    gtk_style_context_add_class(
        gtk_widget_get_style_context(ui.monitor_label), "metric-label");
    gtk_box_pack_start(GTK_BOX(ui.monitor_box), icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui.monitor_box), ui.monitor_label, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(ui.monitor_button), ui.monitor_box);
    return ui.monitor_button;
}

static GtkWidget *build_bar(void)
{
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *left = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    GtkWidget *center = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    GtkWidget *right = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);

    gtk_style_context_add_class(gtk_widget_get_style_context(bar), "bar");
    gtk_widget_set_margin_start(bar, 10);
    gtk_widget_set_margin_end(bar, 10);

    gtk_box_pack_start(GTK_BOX(left), icon_button(
        "view-app-grid-symbolic", "Aplicativos (Super + Espaço)",
        G_CALLBACK(on_launcher_clicked)), FALSE, FALSE, 0);

    for (int i = 0; i < WORKSPACES; i++) {
        char label[4];
        g_snprintf(label, sizeof label, "%d", i + 1);
        GtkWidget *button = gtk_button_new_with_label(label);
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        gtk_widget_set_can_focus(button, FALSE);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "ws");
        g_signal_connect(button, "clicked", G_CALLBACK(on_workspace_clicked),
                         GINT_TO_POINTER(i + 1));
        ui.workspace_buttons[i] = button;
        ui.ws_state[i] = -1;
        gtk_box_pack_start(GTK_BOX(left), button, FALSE, FALSE, 0);
    }

    ui.clock = gtk_label_new("--:--");
    gtk_widget_set_size_request(ui.clock, 190, -1);
    gtk_label_set_xalign(GTK_LABEL(ui.clock), 0.5);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.clock), "clock");
    gtk_box_pack_start(GTK_BOX(center), ui.clock, TRUE, TRUE, 0);

    ui.network_button = icon_button("network-offline-symbolic", "Rede",
                                    G_CALLBACK(on_network_clicked));
    ui.network_icon = gtk_button_get_image(GTK_BUTTON(ui.network_button));
    gtk_box_pack_end(GTK_BOX(right), ui.network_button, FALSE, FALSE, 0);

    ui.volume_button = icon_button("audio-volume-high-symbolic", "Volume",
                                   G_CALLBACK(on_volume_clicked));
    ui.volume_icon = gtk_button_get_image(GTK_BUTTON(ui.volume_button));
    gtk_box_pack_end(GTK_BOX(right), ui.volume_button, FALSE, FALSE, 0);

    ui.battery_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.battery_box),
                                "status");
    ui.battery_icon = gtk_image_new_from_icon_name("battery-good-symbolic",
                                                   GTK_ICON_SIZE_MENU);
    gtk_image_set_pixel_size(GTK_IMAGE(ui.battery_icon), 15);
    ui.battery_label = gtk_label_new("");
    gtk_style_context_add_class(
        gtk_widget_get_style_context(ui.battery_label), "status-label");
    gtk_box_pack_start(GTK_BOX(ui.battery_box), ui.battery_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui.battery_box), ui.battery_label, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(right), ui.battery_box, FALSE, FALSE, 0);

    gtk_box_pack_end(GTK_BOX(right), build_monitor_button(), FALSE, FALSE, 0);

    gtk_box_pack_end(GTK_BOX(right), icon_button(
        "system-shutdown-symbolic", "Energia", G_CALLBACK(on_power_clicked)),
        FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(bar), left, FALSE, FALSE, 0);
    gtk_box_set_center_widget(GTK_BOX(bar), center);
    gtk_box_pack_end(GTK_BOX(bar), right, FALSE, FALSE, 0);
    return bar;
}

static gboolean on_quit_signal(gpointer data)
{
    (void)data;
    ui.shutting_down = TRUE;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

static void cleanup(void)
{
    ui.shutting_down = TRUE;
    client_disconnect();
    if (ui.clock_timer) {
        g_source_remove(ui.clock_timer);
        ui.clock_timer = 0;
    }
    if (ui.inbuf)
        g_byte_array_free(ui.inbuf, TRUE);
    if (ui.outbuf)
        g_string_free(ui.outbuf, TRUE);
    ui.inbuf = NULL;
    ui.outbuf = NULL;
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    gtk_init(&argc, &argv);
    g_set_prgname("flyui-shell");

    ui.inbuf = g_byte_array_new();
    ui.outbuf = g_string_new(NULL);

    ui.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_decorated(GTK_WINDOW(ui.window), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(ui.window), FALSE);
    gtk_widget_set_size_request(ui.window, -1, BAR_HEIGHT);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.window), "flyui");

    if (!gtk_layer_is_supported()) {
        g_printerr("flyui-shell: wlr-layer-shell não suportado neste compositor\n");
        return 1;
    }

    gtk_layer_init_for_window(GTK_WINDOW(ui.window));
    gtk_layer_set_namespace(GTK_WINDOW(ui.window), "flyui-shell");
    gtk_layer_set_layer(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_LAYER_TOP);
    gtk_layer_set_anchor(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
    gtk_layer_set_anchor(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
    gtk_layer_set_margin(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_EDGE_LEFT, 8);
    gtk_layer_set_margin(GTK_WINDOW(ui.window), GTK_LAYER_SHELL_EDGE_RIGHT, 8);
    gtk_layer_set_exclusive_zone(GTK_WINDOW(ui.window), BAR_HEIGHT);
    gtk_layer_set_keyboard_mode(GTK_WINDOW(ui.window),
                                GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);

    load_css();
    gtk_container_add(GTK_CONTAINER(ui.window), build_bar());
    g_signal_connect(ui.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    gtk_widget_show_all(ui.window);
    gtk_widget_set_visible(ui.battery_box, FALSE);
    gtk_widget_set_visible(ui.volume_button, FALSE);
    gtk_widget_set_visible(ui.monitor_button, FALSE);

    update_clock(NULL);
    g_unix_signal_add(SIGINT, on_quit_signal, NULL);
    g_unix_signal_add(SIGTERM, on_quit_signal, NULL);
    reconnect_core(NULL);

    gtk_main();
    cleanup();
    return 0;
}
