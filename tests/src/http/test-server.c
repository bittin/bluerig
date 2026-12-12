/*
   A server of HTTP for the tests of the http plugin.

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   Written by:
   Ilia Maslakov <il.smind@gmail.com>, 2026

   This file is part of bluerig.

   bluerig is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   bluerig is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <config.h>

#undef G_DISABLE_ASSERT

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <gio/gio.h>

#include "test-server.h"

/*** file scope variables ************************************************************************/

static int stop_fds[2] = { -1, -1 };  // readable once the server has to end
static GBytes *gzip_body = NULL;

typedef struct
{
    test_server_t *server;
    int fd;
} connection_t;

/* --------------------------------------------------------------------------------------------- */

static void
send_all (int fd, const void *data, size_t len)
{
    const char *p = (const char *) data;

    while (len != 0)
    {
        const ssize_t n = send (fd, p, len, MSG_NOSIGNAL);

        if (n <= 0)
            return;
        p += n;
        len -= (size_t) n;
    }
}

static void
respond_with (int fd, int status, const char *extra, const void *body, size_t len)
{
    char *head = g_strdup_printf ("HTTP/1.1 %d X\r\nContent-Length: %zu\r\n"
                                  "X-Test: \033[31mred\r\n%sConnection: close\r\n\r\n",
                                  status, len, extra != NULL ? extra : "");

    send_all (fd, head, strlen (head));
    send_all (fd, body, len);
    g_free (head);
}

static void
respond (int fd, int status, const char *body)
{
    respond_with (fd, status, NULL, body, strlen (body));
}

static gboolean
wait_or_stop (int ms)
{
    struct pollfd p = { .fd = stop_fds[0], .events = POLLIN };

    return poll (&p, 1, ms) == 0;
}

static GBytes *
gzip_of_zeros (gsize n)
{
    GZlibCompressor *z = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_GZIP, 9);
    GOutputStream *mem = g_memory_output_stream_new_resizable ();
    GOutputStream *out = g_converter_output_stream_new (mem, G_CONVERTER (z));
    char *zeros = g_malloc0 (n);
    GBytes *bytes;

    g_assert_true (g_output_stream_write_all (out, zeros, n, NULL, NULL, NULL));
    g_assert_true (g_output_stream_close (out, NULL, NULL));
    bytes = g_memory_output_stream_steal_as_bytes (G_MEMORY_OUTPUT_STREAM (mem));
    g_object_unref (out);
    g_object_unref (mem);
    g_object_unref (z);
    g_free (zeros);
    return bytes;
}

/* --------------------------------------------------------------------------------------------- */

static void
serve (int fd, const char *method, const char *target, const GString *request)
{
    int n;

    (void) method;
    if (strcmp (target, "/ok") == 0)
        respond (fd, 200, "hello");
    else if (strcmp (target, "/missing") == 0)
        respond (fd, 404, "no");
    else if (strcmp (target, "/echo") == 0)
        respond_with (fd, 200, NULL, request->str, request->len);
    else if (strcmp (target, "/big") == 0)
    {
        char *big = g_strnfill (2000, 'x');

        respond (fd, 200, big);
        g_free (big);
    }
    else if (strcmp (target, "/large") == 0)
    {
        const size_t len = 1024 * 1024;
        guint8 *large = g_malloc (len);
        size_t i;

        for (i = 0; i < len; i++)
            large[i] = (guint8) (i % 251);
        respond_with (fd, 200, NULL, large, len);
        g_free (large);
    }
    else if (strcmp (target, "/slow") == 0)
    {
        (void) wait_or_stop (20000);
        respond (fd, 200, "late");
    }
    else if (strcmp (target, "/gzip") == 0)
    {
        gsize len;
        const void *data = g_bytes_get_data (gzip_body, &len);

        respond_with (fd, 200, "Content-Encoding: gzip\r\n", data, len);
    }
    else if (strcmp (target, "/nul") == 0)
    {
        static const char head[] = "HTTP/1.1 200 X\r\nContent-Length: 2\r\nX-Nul: a\0b\033[1m\r\n"
                                   "Connection: close\r\n\r\nok";

        send_all (fd, head, sizeof (head) - 1);
    }
    else if (strcmp (target, "/trailers") == 0)
    {
        static const char head[] = "HTTP/1.1 200 X\r\nTransfer-Encoding: chunked\r\n"
                                   "Trailer: X-Trailer\r\nConnection: close\r\n\r\n"
                                   "5\r\nhello\r\n0\r\nX-Trailer: t\r\n\r\n";

        send_all (fd, head, sizeof (head) - 1);
    }
    else if (g_str_has_prefix (target, "/redirect/"))
    {
        const char *to = strstr (target, "?to=");
        char *extra = g_strdup_printf ("Location: %s\r\n", to != NULL ? to + 4 : "/ok");

        respond_with (fd, atoi (target + 10), extra, "moved", 5);
        g_free (extra);
    }
    else if (sscanf (target, "/hop/%d", &n) == 1 || sscanf (target, "/slowhop/%d", &n) == 1)
    {
        const gboolean slow = g_str_has_prefix (target, "/slowhop/");

        if (slow && !wait_or_stop (300))
            return;
        if (n <= 0)
            respond (fd, 200, "end");
        else
        {
            char *extra = g_strdup_printf ("Location: /%s/%d\r\n", slow ? "slowhop" : "hop", n - 1);

            respond_with (fd, 302, extra, "", 0);
            g_free (extra);
        }
    }
    else if (strcmp (target, "/setcookie") == 0)
        respond_with (fd, 200, "Set-Cookie: sid=abc; Path=/\r\n", "set", 3);
    else if (strcmp (target, "/loop") == 0)
        respond_with (fd, 302, "Location: /loop\r\n", "", 0);
    else
        respond (fd, 400, "");
}

/* --------------------------------------------------------------------------------------------- */

static gpointer
connection_thread (gpointer data)
{
    connection_t *c = (connection_t *) data;
    GString *request = g_string_new (NULL);
    char buf[4096];
    const char *end;
    char method[32] = "", target[2048] = "";

    while ((end = strstr (request->str, "\r\n\r\n")) == NULL)
    {
        const ssize_t n = recv (c->fd, buf, sizeof (buf), 0);

        if (n <= 0)
            goto done;
        g_string_append_len (request, buf, n);
    }
    {
        const char *cl = g_strstr_len (request->str, end - request->str, "Content-Length: ");
        const gsize want = (gsize) (end - request->str) + 4 + (cl != NULL ? atoi (cl + 16) : 0);

        while (request->len < want)
        {
            const ssize_t n = recv (c->fd, buf, sizeof (buf), 0);

            if (n <= 0)
                goto done;
            g_string_append_len (request, buf, n);
        }
    }
    g_atomic_int_inc (&c->server->hits);
    if (sscanf (request->str, "%31s %2047s", method, target) == 2)
        serve (c->fd, method, target, request);

done:
    g_string_free (request, TRUE);
    close (c->fd);
    g_free (c);
    return NULL;
}

static gpointer
accept_thread (gpointer data)
{
    test_server_t *server = (test_server_t *) data;

    for (;;)
    {
        const int fd = accept (server->fd, NULL, NULL);
        connection_t *c;

        if (fd < 0)
            return NULL;
        c = g_new (connection_t, 1);
        c->server = server;
        c->fd = fd;
        g_thread_unref (g_thread_new ("conn", connection_thread, c));
    }
}

/* --------------------------------------------------------------------------------------------- */

static int
bound_socket (int *port)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof (addr);
    const int fd = socket (AF_INET, SOCK_STREAM, 0);

    g_assert_cmpint (fd, >=, 0);
    memset (&addr, 0, sizeof (addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK);
    g_assert_cmpint (bind (fd, (struct sockaddr *) &addr, sizeof (addr)), ==, 0);
    g_assert_cmpint (getsockname (fd, (struct sockaddr *) &addr, &len), ==, 0);
    *port = ntohs (addr.sin_port);
    return fd;
}

test_server_t *
test_server_start (void)
{
    test_server_t *server = g_new0 (test_server_t, 1);

    if (stop_fds[0] < 0)
    {
        g_assert_cmpint (pipe (stop_fds), ==, 0);
        gzip_body = gzip_of_zeros (200000);
    }
    server->fd = bound_socket (&server->port);
    g_assert_cmpint (listen (server->fd, 64), ==, 0);
    g_thread_unref (g_thread_new ("server", accept_thread, server));
    return server;
}

void
test_server_stop_all (void)
{
    if (stop_fds[1] >= 0)
        g_assert_cmpint (write (stop_fds[1], "x", 1), ==, 1);
}

int
test_closed_port (void)
{
    int port;
    const int fd = bound_socket (&port);

    close (fd);
    return port;
}
