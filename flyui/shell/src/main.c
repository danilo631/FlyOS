/*
 * flyui-shell — barra superior do FlyOS.
 *
 * Uma barra GTK3 sobre wlr-layer-shell (Sway): lançador, espaços de trabalho,
 * relógio, rede, volume, bateria e menu de energia. Sem Electron, sem daemon
 * JavaScript, sem telemetria: um único binário C.
 */
#define _GNU_SOURCE

#include <ctype.h>
#include <dirent.h>
#include <glob.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <gtk/gtk.h>
#include <gtk-layer-shell.h>
#include <json-c/json.h>

#define BAR_HEIGHT 38
#define WORKSPACES 5

typedef struct {
    GtkWidget *window;
    GtkWidget *clock;
    GtkWidget *battery_box;
    GtkWidget *battery_icon;
    GtkWidget *battery_label;
    GtkWidget *volume_button;
    GtkWidget *volume_icon;
    GtkWidget *network_button;
    GtkWidget *network_icon;
    GtkWidget *workspace_buttons[WORKSPACES];
    char css_path[512];
} FlyUI;

static FlyUI ui;

static void spawn(const char *command)
{
    GError *error = NULL;
    if (!g_spawn_command_line_async(command, &error)) {
        g_warning("falha ao executar '%s': %s", command, error->message);
        g_error_free(error);
    }
}

static gboolean run_sync(const char *command, char **output)
{
    GError *error = NULL;
    gboolean ok = g_spawn_command_line_sync(command, output, NULL, NULL, &error);
    if (!ok && error) {
        g_debug("comando falhou: %s", error->message);
        g_error_free(error);
    }
    return ok;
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

static void on_launcher_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    spawn("flyui-wofi --show drun");
}

static void on_power_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    spawn("flyui-power-menu");
}

static void on_volume_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    spawn("pactl set-sink-mute @DEFAULT_SINK@ toggle");
}

static void on_network_clicked(GtkButton *button, gpointer data)
{
    (void)button; (void)data;
    spawn("foot -e nmtui");
}

static void on_workspace_clicked(GtkButton *button, gpointer data)
{
    int number = GPOINTER_TO_INT(data);
    char command[64];
    (void)button;
    g_snprintf(command, sizeof command, "swaymsg workspace number %d", number);
    spawn(command);
}

static gboolean update_clock(gpointer data)
{
    (void)data;
    time_t now = time(NULL);
    struct tm tm_now;
    char line[128];
    char tip[256];

    localtime_r(&now, &tm_now);
    strftime(line, sizeof line, "%a %e %b  %H:%M", &tm_now);
    strftime(tip, sizeof tip, "%A, %e %B %Y", &tm_now);
    gtk_label_set_text(GTK_LABEL(ui.clock), line);
    gtk_widget_set_tooltip_text(ui.clock, tip);
    return G_SOURCE_CONTINUE;
}

static void update_workspaces(void)
{
    char *out = NULL;
    if (!run_sync("swaymsg -t get_workspaces 2>/dev/null", &out) || !out)
        return;

    json_object *root = json_tokener_parse(out);
    g_free(out);
    if (!root || !json_object_is_type(root, json_type_array)) {
        if (root) json_object_put(root);
        return;
    }

    GtkStyleContext *contexts[WORKSPACES];
    for (int i = 0; i < WORKSPACES; i++) {
        contexts[i] = gtk_widget_get_style_context(ui.workspace_buttons[i]);
        gtk_style_context_remove_class(contexts[i], "active");
        gtk_style_context_remove_class(contexts[i], "visible");
    }

    int length = (int)json_object_array_length(root);
    for (int i = 0; i < length; i++) {
        json_object *ws = json_object_array_get_idx(root, i);
        json_object *jnum = NULL, *jfocused = NULL, *jvisible = NULL;
        if (!json_object_object_get_ex(ws, "num", &jnum))
            continue;
        int num = json_object_get_int(jnum);
        if (num < 1 || num > WORKSPACES)
            continue;
        if (json_object_object_get_ex(ws, "focused", &jfocused) &&
            json_object_get_boolean(jfocused))
            gtk_style_context_add_class(contexts[num - 1], "active");
        else if (json_object_object_get_ex(ws, "visible", &jvisible) &&
                 json_object_get_boolean(jvisible))
            gtk_style_context_add_class(contexts[num - 1], "visible");
    }
    json_object_put(root);
}

static gboolean refresh_workspaces(gpointer data)
{
    (void)data;
    update_workspaces();
    return G_SOURCE_CONTINUE;
}

static void refresh_battery(void)
{
    glob_t paths;
    int percent = -1;
    gboolean charging = FALSE;

    if (glob("/sys/class/power_supply/BAT*", 0, NULL, &paths) == 0) {
        for (size_t i = 0; i < paths.gl_pathc && percent < 0; i++) {
            char file[512];
            FILE *fp;
            int value;

            g_snprintf(file, sizeof file, "%s/capacity", paths.gl_pathv[i]);
            fp = fopen(file, "r");
            if (fp) {
                if (fscanf(fp, "%d", &value) == 1 && value >= 0 && value <= 100)
                    percent = value;
                fclose(fp);
            }

            g_snprintf(file, sizeof file, "%s/status", paths.gl_pathv[i]);
            fp = fopen(file, "r");
            if (fp) {
                char status[32] = {0};
                if (fgets(status, sizeof status, fp) &&
                    (strstr(status, "Charging") || strstr(status, "Full")))
                    charging = TRUE;
                fclose(fp);
            }
        }
        globfree(&paths);
    }

    if (percent < 0) {
        gtk_widget_set_visible(ui.battery_box, FALSE);
        return;
    }

    const char *icon;
    if (charging)
        icon = "battery-good-charging-symbolic";
    else if (percent >= 90)
        icon = "battery-full-symbolic";
    else if (percent >= 55)
        icon = "battery-good-symbolic";
    else if (percent >= 30)
        icon = "battery-caution-symbolic";
    else if (percent >= 10)
        icon = "battery-low-symbolic";
    else
        icon = "battery-empty-symbolic";

    gtk_image_set_from_icon_name(GTK_IMAGE(ui.battery_icon), icon, GTK_ICON_SIZE_MENU);
    char label[16];
    g_snprintf(label, sizeof label, "%d%%", percent);
    gtk_label_set_text(GTK_LABEL(ui.battery_label), label);
    gtk_widget_set_visible(ui.battery_box, TRUE);
}

static void refresh_volume(void)
{
    char *out = NULL;
    if (!run_sync("pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null", &out) || !out) {
        gtk_widget_set_visible(ui.volume_button, FALSE);
        return;
    }

    char *percent_sign = strchr(out, '%');
    if (!percent_sign) {
        g_free(out);
        gtk_widget_set_visible(ui.volume_button, FALSE);
        return;
    }
    char *start = percent_sign;
    while (start > out && isdigit((unsigned char)start[-1]))
        start--;
    int volume = atoi(start);
    g_free(out);

    const char *icon;
    if (volume == 0)
        icon = "audio-volume-muted-symbolic";
    else if (volume < 34)
        icon = "audio-volume-low-symbolic";
    else if (volume < 67)
        icon = "audio-volume-medium-symbolic";
    else
        icon = "audio-volume-high-symbolic";

    gtk_image_set_from_icon_name(GTK_IMAGE(ui.volume_icon), icon, GTK_ICON_SIZE_MENU);
    char tip[64];
    g_snprintf(tip, sizeof tip, "Volume %d%%", volume);
    gtk_widget_set_tooltip_text(ui.volume_button, tip);
    gtk_widget_set_visible(ui.volume_button, TRUE);
}

static void refresh_network(void)
{
    DIR *dir = opendir("/sys/class/net");
    if (!dir) {
        gtk_widget_set_visible(ui.network_button, FALSE);
        return;
    }

    char active[64] = {0};
    gboolean wireless = FALSE;
    struct dirent *entry;

    while ((entry = readdir(dir)) != NULL) {
        const char *name = entry->d_name;
        if (name[0] == '.')
            continue;
        if (!strcmp(name, "lo") || !strncmp(name, "docker", 6) ||
            !strncmp(name, "veth", 4) || !strncmp(name, "virbr", 5) ||
            !strncmp(name, "br-", 3) || !strncmp(name, "tun", 3) ||
            !strncmp(name, "tap", 3) || !strncmp(name, "wg", 2))
            continue;

        char path[256];
        char state[32] = {0};
        g_snprintf(path, sizeof path, "/sys/class/net/%s/operstate", name);
        FILE *fp = fopen(path, "r");
        if (!fp)
            continue;
        if (fgets(state, sizeof state, fp) && strstr(state, "up")) {
            g_strlcpy(active, name, sizeof active);
            wireless = !strncmp(name, "wl", 2) || !strncmp(name, "wlan", 4);
            fclose(fp);
            break;
        }
        fclose(fp);
    }
    closedir(dir);

    if (active[0]) {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.network_icon),
            wireless ? "network-wireless-symbolic" : "network-wired-symbolic",
            GTK_ICON_SIZE_MENU);
        char tip[96];
        g_snprintf(tip, sizeof tip, "%s: %s", wireless ? "Wi-Fi" : "Rede", active);
        gtk_widget_set_tooltip_text(ui.network_button, tip);
    } else {
        gtk_image_set_from_icon_name(GTK_IMAGE(ui.network_icon),
                                     "network-offline-symbolic", GTK_ICON_SIZE_MENU);
        gtk_widget_set_tooltip_text(ui.network_button, "Sem conexão (clique para configurar)");
    }
    gtk_widget_set_visible(ui.network_button, TRUE);
}

static gboolean refresh_status(gpointer data)
{
    (void)data;
    refresh_battery();
    refresh_volume();
    refresh_network();
    return G_SOURCE_CONTINUE;
}

static void load_css(void)
{
    GtkCssProvider *provider = gtk_css_provider_new();
    GError *error = NULL;
    const char *env_css = g_getenv("FLYUI_CSS");

    if (env_css && *env_css)
        g_strlcpy(ui.css_path, env_css, sizeof ui.css_path);
    else
        g_strlcpy(ui.css_path, "/usr/share/flyui/flyui-shell.css", sizeof ui.css_path);

    gtk_css_provider_load_from_path(provider, ui.css_path, &error);
    if (error) {
        g_warning("CSS '%s' não carregado: %s", ui.css_path, error->message);
        g_error_free(error);
    }
    gtk_style_context_add_provider_for_screen(
        gdk_screen_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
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
        gtk_box_pack_start(GTK_BOX(left), button, FALSE, FALSE, 0);
    }

    ui.clock = gtk_label_new("--:--");
    gtk_widget_set_size_request(ui.clock, 190, -1);
    gtk_label_set_xalign(GTK_LABEL(ui.clock), 0.5);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.clock), "clock");
    gtk_box_pack_start(GTK_BOX(center), ui.clock, TRUE, TRUE, 0);

    ui.network_button = icon_button("network-offline-symbolic",
        "Rede", G_CALLBACK(on_network_clicked));
    ui.network_icon = gtk_button_get_image(GTK_BUTTON(ui.network_button));
    gtk_box_pack_end(GTK_BOX(right), ui.network_button, FALSE, FALSE, 0);

    ui.volume_button = icon_button("audio-volume-high-symbolic",
        "Volume", G_CALLBACK(on_volume_clicked));
    ui.volume_icon = gtk_button_get_image(GTK_BUTTON(ui.volume_button));
    gtk_box_pack_end(GTK_BOX(right), ui.volume_button, FALSE, FALSE, 0);

    ui.battery_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.battery_box), "status");
    ui.battery_icon = gtk_image_new_from_icon_name("battery-good-symbolic",
                                                   GTK_ICON_SIZE_MENU);
    gtk_image_set_pixel_size(GTK_IMAGE(ui.battery_icon), 15);
    ui.battery_label = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(ui.battery_label),
                                "status-label");
    gtk_box_pack_start(GTK_BOX(ui.battery_box), ui.battery_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ui.battery_box), ui.battery_label, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(right), ui.battery_box, FALSE, FALSE, 0);

    gtk_box_pack_end(GTK_BOX(right), icon_button(
        "system-shutdown-symbolic", "Energia", G_CALLBACK(on_power_clicked)),
        FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(bar), left, FALSE, FALSE, 0);
    gtk_box_set_center_widget(GTK_BOX(bar), center);
    gtk_box_pack_end(GTK_BOX(bar), right, FALSE, FALSE, 0);
    return bar;
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    gtk_init(&argc, &argv);
    g_set_prgname("flyui-shell");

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

    update_clock(NULL);
    update_workspaces();
    refresh_battery();
    refresh_volume();
    refresh_network();

    g_timeout_add_seconds(1, update_clock, NULL);
    g_timeout_add_seconds(1, refresh_workspaces, NULL);
    g_timeout_add_seconds(5, refresh_status, NULL);

    gtk_main();
    return 0;
}
