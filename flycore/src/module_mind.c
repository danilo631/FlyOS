/*
 * module_mind.c — FlyMind: previsão local de carga e sugestão de perfil.
 *
 * O módulo lê /proc/stat e /proc/pressure/cpu a cada segundo, treina uma
 * rede neural pequena (ver mind.c) e publica uma sugestão de perfil de
 * energia. A aplicação automática é opcional e desligada por padrão.
 */
#include "flycore.h"
#include "mind.h"
#include "util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MIND_PUBLISH_MS 5000
#define MIND_APPLY_COOLDOWN_MS 15000
#define MIND_MIN_SAMPLES 20

typedef struct {
    FlyModule base;
    FlyBus *bus;
    struct json_object *snap;
    char *fingerprint;
    guint timer;
    guint64 prev_total;
    guint64 prev_idle;
    gboolean have_cpu;
    gboolean have_last;
    double last_features[FLY_MIND_INPUTS];
    double prev_cpu;
    double prediction;
    double confidence;
    char suggested[16];
    char applied[16];
    guint64 last_apply_ms;
    guint64 last_publish_ms;
    FlyMind *model;
    gboolean auto_apply;
} Mind;

static void mind_publish(Mind *m, gboolean force);

static gboolean read_cpu_fraction(Mind *m, double *fraction)
{
    char buf[512];
    if (!fly_read_file("/proc/stat", buf, sizeof buf))
        return FALSE;

    unsigned long long values[8] = {0};
    int parsed = sscanf(buf, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                        &values[0], &values[1], &values[2], &values[3],
                        &values[4], &values[5], &values[6], &values[7]);
    if (parsed < 4)
        return FALSE;

    guint64 total = 0;
    for (int i = 0; i < parsed && i < 8; i++)
        total += values[i];
    guint64 idle = values[3] + (parsed > 4 ? values[4] : 0);

    gboolean valid = m->have_cpu && total > m->prev_total;
    if (valid) {
        guint64 dtotal = total - m->prev_total;
        guint64 didle = idle >= m->prev_idle ? idle - m->prev_idle : 0;
        didle = MIN(didle, dtotal);
        *fraction = dtotal ? (double)(dtotal - didle) / (double)dtotal : 0.0;
    }
    m->prev_total = total;
    m->prev_idle = idle;
    m->have_cpu = TRUE;
    return valid;
}

static double read_cpu_pressure(void)
{
    char buf[256];
    if (!fly_read_file("/proc/pressure/cpu", buf, sizeof buf))
        return 0.0;

    char *some = strstr(buf, "some");
    if (!some)
        return 0.0;
    char *avg = strstr(some, "avg10=");
    if (!avg)
        return 0.0;
    double value = strtod(avg + 6, NULL);
    if (!isfinite(value) || value < 0.0)
        return 0.0;
    if (value > 100.0)
        value = 100.0;
    return value / 100.0;
}

static double clamp01(double value)
{
    if (value < 0.0)
        return 0.0;
    if (value > 1.0)
        return 1.0;
    return value;
}

static const char *profile_for(double prediction, double confidence)
{
    if (confidence < 0.55 || prediction <= 0.0)
        return "balanced";
    if (prediction >= 0.65)
        return "performance";
    if (prediction <= 0.25)
        return "power-saver";
    return "balanced";
}

static void apply_profile(Mind *m, const char *profile)
{
    if (!profile || !*profile)
        return;
    FlyModule *power = fly_bus_find(m->bus, "power");
    if (!power || !power->command)
        return;

    struct json_object *arg = json_object_new_string(profile);
    struct json_object *result = NULL;
    GError *error = NULL;
    if (power->command(power, "set-profile", arg, &result, &error)) {
        g_strlcpy(m->applied, profile, sizeof m->applied);
        m->last_apply_ms = fly_now_ms();
        g_message("FlyMind: perfil '%s' aplicado (previsão %.0f%%, confiança %.2f)",
                  profile, m->prediction * 100.0, m->confidence);
    } else {
        g_debug("FlyMind: não foi possível aplicar perfil: %s",
                error ? error->message : "erro desconhecido");
    }
    g_clear_error(&error);
    if (result)
        json_object_put(result);
    json_object_put(arg);
}

static void maybe_auto_apply(Mind *m)
{
    if (!m->auto_apply || fly_mind_samples(m->model) < MIND_MIN_SAMPLES)
        return;
    if (m->confidence < 0.6)
        return;
    if (g_strcmp0(m->suggested, m->applied) == 0)
        return;
    if (m->last_apply_ms != 0 &&
        fly_now_ms() - m->last_apply_ms < MIND_APPLY_COOLDOWN_MS)
        return;
    apply_profile(m, m->suggested);
}

static struct json_object *mind_build(Mind *m)
{
    struct json_object *root = json_object_new_object();
    json_object_object_add(root, "available", json_object_new_boolean(TRUE));
    json_object_object_add(root, "model", json_object_new_string("mlp-3-4-1"));
    json_object_object_add(root, "samples",
                           json_object_new_int64((gint64)fly_mind_samples(m->model)));
    json_object_object_add(root, "prediction",
                           json_object_new_double(m->prediction));
    json_object_object_add(root, "confidence",
                           json_object_new_double(m->confidence));
    json_object_object_add(root, "suggested_profile",
                           json_object_new_string(m->suggested));
    json_object_object_add(root, "applied_profile",
                           json_object_new_string(m->applied));
    json_object_object_add(root, "auto_apply",
                           json_object_new_boolean(m->auto_apply));
    return root;
}

static void mind_publish(Mind *m, gboolean force)
{
    guint64 now = fly_now_ms();
    if (!force && m->last_publish_ms != 0 &&
        now - m->last_publish_ms < MIND_PUBLISH_MS)
        return;

    struct json_object *snap = mind_build(m);
    char *fingerprint = g_strdup(json_object_to_json_string_ext(
        snap, JSON_C_TO_STRING_PLAIN));
    if (force || g_strcmp0(fingerprint, m->fingerprint) != 0) {
        g_free(m->fingerprint);
        m->fingerprint = fingerprint;
        if (m->snap)
            json_object_put(m->snap);
        m->snap = snap;
        fly_bus_emit(m->bus, "mind", json_object_get(snap));
        m->last_publish_ms = now;
    } else {
        g_free(fingerprint);
        json_object_put(snap);
    }
}

static gboolean mind_tick(gpointer data)
{
    Mind *m = data;
    double cpu = 0.0;
    if (!read_cpu_fraction(m, &cpu)) {
        mind_publish(m, FALSE);
        return G_SOURCE_CONTINUE;
    }
    cpu = clamp01(cpu);
    double pressure = read_cpu_pressure();
    double trend = clamp01(0.5 + (cpu - m->prev_cpu));
    double features[FLY_MIND_INPUTS] = { cpu, trend, pressure };

    if (m->have_last) {
        fly_mind_train(m->model, m->last_features, cpu);
        double predicted = fly_mind_predict(m->model, features);
        m->prediction = clamp01(predicted);
        double error = fly_mind_error(m->model);
        m->confidence = fly_mind_samples(m->model) >= MIND_MIN_SAMPLES
            ? clamp01(1.0 - error * 2.5)
            : 0.0;
        g_strlcpy(m->suggested,
                  profile_for(m->prediction, m->confidence),
                  sizeof m->suggested);
        maybe_auto_apply(m);
    }

    memcpy(m->last_features, features, sizeof features);
    m->have_last = TRUE;
    m->prev_cpu = cpu;
    mind_publish(m, FALSE);
    return G_SOURCE_CONTINUE;
}

static gboolean mind_command(FlyModule *self, const char *action,
                             struct json_object *arg,
                             struct json_object **result, GError **error)
{
    Mind *m = (Mind *)self;
    (void)arg;

    if (g_strcmp0(action, "enable") == 0 || g_strcmp0(action, "auto-on") == 0) {
        m->auto_apply = TRUE;
        mind_publish(m, TRUE);
    } else if (g_strcmp0(action, "disable") == 0 ||
               g_strcmp0(action, "auto-off") == 0) {
        m->auto_apply = FALSE;
        mind_publish(m, TRUE);
    } else if (g_strcmp0(action, "apply") == 0) {
        if (fly_mind_samples(m->model) < MIND_MIN_SAMPLES) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_READY,
                        "modelo ainda aquecendo (%" G_GUINT64_FORMAT " amostras)",
                        fly_mind_samples(m->model));
            return FALSE;
        }
        apply_profile(m, m->suggested);
        mind_publish(m, TRUE);
    } else if (g_strcmp0(action, "reset") == 0) {
        fly_mind_reset(m->model, 0x464C594Du);
        m->have_cpu = FALSE;
        m->have_last = FALSE;
        m->prev_cpu = 0.0;
        m->prediction = 0.0;
        m->confidence = 0.0;
        m->last_apply_ms = 0;
        m->last_publish_ms = 0;
        g_strlcpy(m->suggested, "balanced", sizeof m->suggested);
        g_strlcpy(m->applied, "", sizeof m->applied);
        mind_publish(m, TRUE);
    } else if (g_strcmp0(action, "status") != 0) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                    "mind não aceita o comando '%s'", action ? action : "");
        return FALSE;
    }

    if (result)
        *result = mind_build(m);
    return TRUE;
}

static gboolean mind_start(FlyModule *self, FlyBus *bus, GError **error)
{
    (void)error;
    Mind *m = (Mind *)self;
    m->bus = bus;
    m->model = fly_mind_new(0x464C594Du);
    g_strlcpy(m->suggested, "balanced", sizeof m->suggested);
    m->snap = mind_build(m);
    m->fingerprint = g_strdup("");
    m->timer = g_timeout_add_seconds(1, mind_tick, m);
    return TRUE;
}

static void mind_stop(FlyModule *self)
{
    Mind *m = (Mind *)self;
    if (m->timer) {
        g_source_remove(m->timer);
        m->timer = 0;
    }
    if (m->model) {
        fly_mind_free(m->model);
        m->model = NULL;
    }
    if (m->snap) {
        json_object_put(m->snap);
        m->snap = NULL;
    }
    g_free(m->fingerprint);
    m->fingerprint = NULL;
}

static struct json_object *mind_snapshot(FlyModule *self)
{
    Mind *m = (Mind *)self;
    return m->snap ? json_object_get(m->snap) : json_object_new_object();
}

FlyModule *fly_mind_module_new(void)
{
    Mind *m = g_new0(Mind, 1);
    m->base.name = "mind";
    m->base.start = mind_start;
    m->base.stop = mind_stop;
    m->base.snapshot = mind_snapshot;
    m->base.command = mind_command;
    return &m->base;
}
