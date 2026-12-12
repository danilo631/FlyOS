/*
 * util.c — utilitários de leitura. Tudo aqui evita fork/exec.
 */
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

gboolean fly_read_file(const char *path, char *buf, size_t size)
{
    if (!path || !buf || size < 2)
        return FALSE;

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return FALSE;

    ssize_t total = 0;
    while ((size_t)total < size - 1) {
        ssize_t n = read(fd, buf + total, size - 1 - (size_t)total);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return FALSE;
        }
        if (n == 0)
            break;
        total += n;
    }
    close(fd);
    buf[total] = '\0';

    /* Remove o newline final para chamadas que comparam strings. */
    while (total > 0 && (buf[total - 1] == '\n' || buf[total - 1] == '\r'))
        buf[--total] = '\0';
    return TRUE;
}

int fly_read_int(const char *path, int fallback)
{
    char buf[64];
    if (!fly_read_file(path, buf, sizeof buf))
        return fallback;
    char *end = NULL;
    errno = 0;
    long value = strtol(buf, &end, 10);
    if (errno != 0 || end == buf)
        return fallback;
    return (int)value;
}

gint64 fly_read_int64(const char *path, gint64 fallback)
{
    char buf[64];
    if (!fly_read_file(path, buf, sizeof buf))
        return fallback;
    char *end = NULL;
    errno = 0;
    long long value = strtoll(buf, &end, 10);
    if (errno != 0 || end == buf)
        return fallback;
    return (gint64)value;
}

char *fly_read_string(const char *path)
{
    char buf[512];
    if (!fly_read_file(path, buf, sizeof buf))
        return NULL;
    return g_strdup(buf);
}

guint64 fly_now_ms(void)
{
    return g_get_monotonic_time() / 1000;
}
