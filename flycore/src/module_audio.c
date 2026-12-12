/*
 * module_audio.c — FlyAudio: volume e mudo via protocolo PulseAudio.
 *
 * O PipeWire do FlyOS expõe o servidor PulseAudio. Usar libpulse com o
 * mainloop GLib evita subprocessos (pactl/wpctl) e mantém as atualizações
 * orientadas a evento: o servidor avisa quando o sink padrão muda.
 */
#include "flycore.h"
#include "util.h"

#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>
#include <string.h>

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    char *fingerprint;
    guint retry_timer;
    guint refresh_timer;

    pa_glib_mainloop *mainloop;
    pa_mainloop_api *api;
    pa_context *context;
    gboolean ready;
    gboolean has_sink;

    int volume;
    gboolean muted;
    int channels;
    char sink[128];
    char description[256];
} Audio;

static void audio_publish(Audio *a);
static void sink_info_cb(pa_context *context, const pa_sink_info *info,
                         int eol, void *userdata);
static gboolean audio_refresh_timer(gpointer data);

static void audio_request_sink(Audio *a)
{
    if (!a->context || !a->ready)
        return;
    pa_context_get_sink_info_by_name(a->context, "@DEFAULT_SINK@",
                                     sink_info_cb, a);
}

static void sink_info_cb(pa_context *context, const pa_sink_info *info,
                         int eol, void *userdata)
{
    (void)context;
    Audio *a = userdata;
    if (eol < 0) {
        g_debug("FlyAudio: falha ao consultar sink padrão: %s",
                pa_strerror(pa_context_errno(a->context)));
        return;
    }
    if (eol > 0) {
        if (!a->has_sink)
            audio_publish(a);
        return;
    }
    if (!info)
        return;

    g_strlcpy(a->sink, info->name ? info->name : "", sizeof a->sink);
    g_strlcpy(a->description, info->description ? info->description : "",
              sizeof a->description);
    a->muted = info->mute ? TRUE : FALSE;
    a->channels = (int)info->volume.channels;
    pa_volume_t average = pa_cvolume_avg(&info->volume);
    a->volume = (int)(((guint64)average * 100 + PA_VOLUME_NORM / 2) /
                      PA_VOLUME_NORM);
    a->has_sink = TRUE;
    audio_publish(a);
}

static void subscribe_event(pa_context *context, pa_subscription_event_type_t type,
                            uint32_t index, void *userdata)
{
    (void)context;
    (void)index;
    Audio *a = userdata;
    pa_subscription_event_type_t facility =
        (pa_subscription_event_type_t)(type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK);
    if (facility == PA_SUBSCRIPTION_EVENT_SINK ||
        facility == PA_SUBSCRIPTION_EVENT_SERVER ||
        facility == PA_SUBSCRIPTION_EVENT_CARD) {
        if (a->refresh_timer == 0) {
            /* Coalesce rajadas de eventos do servidor. */
            a->refresh_timer = g_timeout_add(150, audio_refresh_timer, a);
        }
    }
}

static gboolean audio_reconnect(gpointer data);

static void audio_schedule_retry(Audio *a)
{
    if (a->retry_timer == 0)
        a->retry_timer = g_timeout_add_seconds(5, audio_reconnect, a);
}

static void context_state_cb(pa_context *context, void *userdata)
{
    Audio *a = userdata;
    pa_context_state_t state = pa_context_get_state(context);
    switch (state) {
    case PA_CONTEXT_READY:
        a->ready = TRUE;
        pa_context_set_subscribe_callback(context, subscribe_event, a);
        pa_context_subscribe(context,
                             PA_SUBSCRIPTION_MASK_SINK |
                                 PA_SUBSCRIPTION_MASK_SERVER |
                                 PA_SUBSCRIPTION_MASK_CARD,
                             NULL, NULL);
        pa_context_get_sink_info_by_name(context, "@DEFAULT_SINK@",
                                         sink_info_cb, a);
        audio_publish(a);
        break;
    case PA_CONTEXT_FAILED:
        g_debug("FlyAudio: conexão com o servidor de áudio falhou: %s",
                pa_strerror(pa_context_errno(context)));
        a->ready = FALSE;
        audio_publish(a);
        audio_schedule_retry(a);
        break;
    case PA_CONTEXT_TERMINATED:
        a->ready = FALSE;
        a->has_sink = FALSE;
        audio_publish(a);
        audio_schedule_retry(a);
        break;
    default:
        break;
    }
}

static void audio_teardown_context(Audio *a)
{
    if (!a->context)
        return;
    pa_context_set_state_callback(a->context, NULL, NULL);
    pa_context_set_subscribe_callback(a->context, NULL, NULL);
    pa_context_disconnect(a->context);
    pa_context_unref(a->context);
    a->context = NULL;
    a->ready = FALSE;
    a->has_sink = FALSE;
}

static void audio_connect(Audio *a)
{
    a->context = pa_context_new(a->api, "flycore");
    if (!a->context) {
        audio_schedule_retry(a);
        return;
    }
    pa_context_set_state_callback(a->context, context_state_cb, a);
    if (pa_context_connect(a->context, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        g_debug("FlyAudio: não foi possível conectar: %s",
                pa_strerror(pa_context_errno(a->context)));
        audio_teardown_context(a);
        audio_schedule_retry(a);
    }
}

static void audio_publish(Audio *a)
{
    struct json_object *snap = json_object_new_object();
    json_object_object_add(snap, "available",
                           json_object_new_boolean(a->ready && a->has_sink));
    json_object_object_add(snap, "muted",
                           json_object_new_boolean(a->muted));
    json_object_object_add(snap, "volume", json_object_new_int(a->volume));
    json_object_object_add(snap, "sink",
                           json_object_new_string(a->sink));
    json_object_object_add(snap, "description",
                           json_object_new_string(a->description));
    json_object_object_add(snap, "channels",
                           json_object_new_int(a->channels > 0 ? a->channels : 2));

    char *fingerprint = g_strdup(json_object_to_json_string_ext(
        snap, JSON_C_TO_STRING_PLAIN));
    if (g_strcmp0(fingerprint, a->fingerprint) != 0) {
        g_free(a->fingerprint);
        a->fingerprint = fingerprint;
        if (a->snap)
            json_object_put(a->snap);
        a->snap = snap;
        fly_bus_emit(a->bus, "audio", json_object_get(snap));
    } else {
        g_free(fingerprint);
        json_object_put(snap);
    }
}

static gboolean audio_reconnect(gpointer data)
{
    Audio *a = data;
    a->retry_timer = 0;
    audio_teardown_context(a);
    audio_connect(a);
    return G_SOURCE_REMOVE;
}

static gboolean audio_refresh_timer(gpointer data)
{
    Audio *a = data;
    a->refresh_timer = 0;
    audio_request_sink(a);
    return G_SOURCE_REMOVE;
}

static int parse_percent(struct json_object *arg)
{
    gint64 value = 0;
    if (!arg)
        return -1;
    if (json_object_is_type(arg, json_type_int) ||
        json_object_is_type(arg, json_type_double)) {
        value = json_object_get_int64(arg);
    } else if (json_object_is_type(arg, json_type_object)) {
        if (!fly_json_get_int64(arg, "volume", &value))
            return -1;
    } else {
        return -1;
    }
    if (value < 0 || value > 150)
        return -1;
    return (int)value;
}

static gboolean audio_command(FlyModule *self, const char *action,
                              struct json_object *arg,
                              struct json_object **result, GError **error)
{
    Audio *a = (Audio *)self;
    if (!a->ready || !a->has_sink) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_CONNECTED,
                    "servidor de áudio indisponível");
        return FALSE;
    }

    if (g_strcmp0(action, "toggle-mute") == 0 || g_strcmp0(action, "mute") == 0) {
        pa_context_set_sink_mute_by_name(a->context, "@DEFAULT_SINK@",
                                         a->muted ? 0 : 1, NULL, NULL);
    } else if (g_strcmp0(action, "set-volume") == 0 ||
               g_strcmp0(action, "volume") == 0) {
        int percent = parse_percent(arg);
        if (percent < 0) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                        "volume deve ser um inteiro entre 0 e 150");
            return FALSE;
        }
        pa_cvolume volume;
        pa_cvolume_set(&volume, (unsigned)(a->channels > 0 ? a->channels : 2),
                       (pa_volume_t)((guint64)PA_VOLUME_NORM * (guint64)percent / 100));
        pa_context_set_sink_volume_by_name(a->context, "@DEFAULT_SINK@",
                                           &volume, NULL, NULL);
    } else if (g_strcmp0(action, "volume-up") == 0 ||
               g_strcmp0(action, "volume-down") == 0) {
        int step = 5;
        int percent = a->volume + (action[7] == 'u' ? step : -step);
        percent = CLAMP(percent, 0, 150);
        pa_cvolume volume;
        pa_cvolume_set(&volume, (unsigned)(a->channels > 0 ? a->channels : 2),
                       (pa_volume_t)((guint64)PA_VOLUME_NORM * (guint64)percent / 100));
        pa_context_set_sink_volume_by_name(a->context, "@DEFAULT_SINK@",
                                           &volume, NULL, NULL);
    } else {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "audio não aceita o comando '%s'", action ? action : "");
        return FALSE;
    }

    if (result) {
        struct json_object *ok = json_object_new_object();
        json_object_object_add(ok, "pending", json_object_new_boolean(TRUE));
        *result = ok;
    }
    return TRUE;
}

static gboolean audio_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Audio *a = (Audio *)self;
    a->bus = bus;
    a->snap = json_object_new_object();
    json_object_object_add(a->snap, "available", json_object_new_boolean(FALSE));
    a->fingerprint = g_strdup("");

    a->mainloop = pa_glib_mainloop_new(NULL);
    if (!a->mainloop) {
        g_warning("FlyAudio: não foi possível criar o mainloop");
        return TRUE;
    }
    a->api = pa_glib_mainloop_get_api(a->mainloop);
    audio_connect(a);
    return TRUE;
}

static void audio_stop(FlyModule *self)
{
    Audio *a = (Audio *)self;
    if (a->retry_timer) {
        g_source_remove(a->retry_timer);
        a->retry_timer = 0;
    }
    if (a->refresh_timer) {
        g_source_remove(a->refresh_timer);
        a->refresh_timer = 0;
    }
    audio_teardown_context(a);
    if (a->mainloop) {
        pa_glib_mainloop_free(a->mainloop);
        a->mainloop = NULL;
        a->api = NULL;
    }
    if (a->snap) {
        json_object_put(a->snap);
        a->snap = NULL;
    }
    g_free(a->fingerprint);
    a->fingerprint = NULL;
}

static struct json_object *audio_snapshot(FlyModule *self)
{
    Audio *a = (Audio *)self;
    return a->snap ? json_object_get(a->snap) : json_object_new_object();
}

FlyModule *fly_audio_module_new(void)
{
    Audio *a = g_new0(Audio, 1);
    a->volume = 0;
    a->channels = 2;
    a->base.name = "audio";
    a->base.start = audio_start;
    a->base.stop = audio_stop;
    a->base.snapshot = audio_snapshot;
    a->base.command = audio_command;
    return &a->base;
}
