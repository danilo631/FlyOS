/*
 * util.h — leituras pequenas de /proc e /sys, sem subprocessos.
 */
#ifndef FLYCORE_UTIL_H
#define FLYCORE_UTIL_H

#include <glib.h>
#include <stddef.h>

gboolean fly_read_file(const char *path, char *buf, size_t size);
int fly_read_int(const char *path, int fallback);
gint64 fly_read_int64(const char *path, gint64 fallback);
char *fly_read_string(const char *path); /* sem newline; NULL em erro */
guint64 fly_now_ms(void);

#endif /* FLYCORE_UTIL_H */
