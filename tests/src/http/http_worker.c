/*
   The http plugin: the checks of a request, the rules of the redirects, the body of a response
   and the thread of libcurl, against servers of the test on 127.0.0.1.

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

/* -Dassert=false sets G_DISABLE_ASSERT in config.h: g_test_init () would then end the test and
   g_assert () check nothing */
#undef G_DISABLE_ASSERT

#include <poll.h>
#include <string.h>
#include <unistd.h>

#include <glib.h>
#include <glib/gstdio.h>

#include "lib/global.h"
#include "lib/tty/key.h"
#include "lib/plugin-service.h"

#include "src/plugins/http/http-body.h"
#include "src/plugins/http/http-curl.h"
#include "src/plugins/http/http-redirect.h"
#include "src/plugins/http/http-request.h"
#include "src/plugins/http/http-worker.h"

#include "test-server.h"

#define QUOTA (64 * 1024 * 1024)

/* --------------------------------------------------------------------------------------------- */
/* What the program gives the plugin: the loop of the editor is the test's */
/* --------------------------------------------------------------------------------------------- */

static int channel_fd = -1;
static select_fn channel_fn = NULL;
static void *channel_info = NULL;

void
add_select_channel (int fd, select_fn callback, void *info)
{
    channel_fd = fd;
    channel_fn = callback;
    channel_info = info;
}

void
delete_select_channel (int fd)
{
    g_assert_cmpint (fd, ==, channel_fd);
    channel_fd = -1;
    channel_fn = NULL;
}

GQuark
mc_service_error_quark (void)
{
    return g_quark_from_static_string ("mc-service-error-quark");
}

/* --------------------------------------------------------------------------------------------- */
/* The editor's side */
/* --------------------------------------------------------------------------------------------- */

static const http_curl_t *curl = NULL;
static test_server_t *server = NULL;
static test_server_t *other = NULL;  // another origin: another port
static char *spill_dir = NULL;
static GPtrArray *ended = NULL;  // http_done_t
static int wakeups = 0;

static void
on_done (GPtrArray *done, void *data)
{
    guint i;

    (void) data;
    wakeups++;
    for (i = 0; i < done->len; i++)
        g_ptr_array_add (ended, g_ptr_array_index (done, i));
    g_ptr_array_set_free_func (done, NULL);
    g_ptr_array_free (done, TRUE);
}

static http_worker_t *
worker_new (void)
{
    http_worker_t *worker = http_worker_new (curl, spill_dir, QUOTA, on_done, NULL, NULL);

    g_assert_nonnull (worker);
    return worker;
}

/* Run the loop of the editor until @count requests have ended; FALSE when they have not in
   @ms */
static gboolean
wait_ended (guint count, int ms)
{
    const gint64 until = g_get_monotonic_time () + (gint64) ms * 1000;

    while (ended->len < count && g_get_monotonic_time () < until)
    {
        struct pollfd p = { .fd = channel_fd, .events = POLLIN };

        if (poll (&p, 1, 50) > 0)
            channel_fn (channel_fd, channel_info);
    }
    return ended->len >= count;
}

static http_request_t *
request_of (GVariant *args)
{
    GError *error = NULL;
    http_request_t *request;

    g_variant_ref_sink (args);
    request = http_request_new (args, NULL, &error);
    g_variant_unref (args);
    g_assert_no_error (error);
    return request;
}

static char *
url_of (const test_server_t *s, const char *path)
{
    return g_strdup_printf ("http://127.0.0.1:%d%s", s->port, path);
}

/* A request of @method to @path of the server; @extra more of its arguments, "" for none */
static http_request_t *
request_to (const char *method, const char *path, const char *extra)
{
    char *url = url_of (server, path);
    char *text = g_strdup_printf ("{'method': <'%s'>, 'url': <'%s'>%s}", method, url, extra);
    http_request_t *request = request_of (g_variant_new_parsed (text));

    g_free (text);
    g_free (url);
    return request;
}

static http_request_t *
get (const char *path)
{
    return request_to ("GET", path, "");
}

static http_done_t *
ended_of (guint64 id)
{
    guint i;

    for (i = 0; i < ended->len; i++)
    {
        http_done_t *d = (http_done_t *) g_ptr_array_index (ended, i);

        if (d->id == id)
            return d;
    }
    g_assert_not_reached ();
    return NULL;
}

/* The one request of a worker of its own, to its end */
static const http_response_t *
run (http_request_t *request)
{
    http_worker_t *worker = worker_new ();

    g_ptr_array_set_size (ended, 0);
    http_worker_start (worker, 1, request);
    g_assert_true (wait_ended (1, 10000));
    http_worker_free (worker);
    return ended_of (1)->response;
}

static const char *
header_in (const GPtrArray *list, const char *name)
{
    guint i;

    for (i = 0; i < list->len; i++)
    {
        const http_header_t *h = (const http_header_t *) g_ptr_array_index (list, i);

        if (g_ascii_strcasecmp (h->name, name) == 0)
            return h->value;
    }
    return NULL;
}

static const char *
header_of (const http_response_t *r, const char *name)
{
    return header_in (r->headers, name);
}

/* The whole body, as a string */
static char *
body_of (const http_response_t *r)
{
    char *text = g_malloc (r->body->size + 1);

    g_assert_cmpint (http_body_read (r->body, 0, text, r->body->size, NULL), ==, r->body->size);
    text[r->body->size] = '\0';
    return text;
}

/* --------------------------------------------------------------------------------------------- */
/* The checks of a request */
/* --------------------------------------------------------------------------------------------- */

static void
expect_invalid (const char *text, const char *what)
{
    GError *error = NULL;
    GVariant *args = g_variant_ref_sink (g_variant_new_parsed (text));
    http_request_t *request = http_request_new (args, NULL, &error);

    g_assert_null (request);
    g_assert_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS);
    g_assert_nonnull (strstr (error->message, what));
    g_error_free (error);
    g_variant_unref (args);
}

static void
test_request_checks (void)
{
    http_request_t *request;
    const char *session_key[] = { "session", NULL };
    GError *error = NULL;
    GVariant *args;
    gsize len;
    const char *data;

    expect_invalid ("{'url': <'http://h/'>}", "method");
    expect_invalid ("{'method': <'G T'>, 'url': <'http://h/'>}", "method");
    expect_invalid ("{'method': <'GET'>, 'url': <'ftp://h/'>}", "url");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://user:pw@h/'>}", "url");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/a b'>}", "url");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/\\r\\nX: y'>}", "url");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'proxy': <true>}",
                    "no option proxy");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, "
                    "'headers': <[<{'name': <'X'>, 'value': <'a\\r\\nB: c'>}>]>}",
                    "control");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, "
                    "'headers': <[<{'name': <'Content-Length'>, 'value': <'3'>}>]>}",
                    "transport");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, "
                    "'headers': <[<{'name': <'Bad Name'>, 'value': <'x'>}>]>}",
                    "no name");
    expect_invalid ("{'method': <'HEAD'>, 'url': <'http://h/'>, 'body': <'x'>}", "HEAD");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'timeout_ms': <int64 0>}",
                    "timeout_ms");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'http_version': <'3'>}",
                    "http_version");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'redirect': <{'max': <int64 99>}>}",
                    "max");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'redirect': <{'all': <true>}>}",
                    "no option all");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'auth': <{'type': <'ntlm'>, "
                    "'user': <'u'>, 'password': <'p'>}>}",
                    "digest or basic");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'auth': <{'type': <'digest'>, "
                    "'user': <'u:x'>, 'password': <'p'>}>}",
                    "colon");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'auth': <{'type': <'digest'>}>}",
                    "auth");
    expect_invalid ("{'method': <'GET'>, 'url': <'http://h/'>, 'cookies': <'yes'>}", "cookies");

    // the key of the caller, headers as Lua gives them, a body of bytes with a zero
    args = g_variant_ref_sink (g_variant_new_parsed (
        "{'session': <'t'>, 'method': <'PUT'>, 'url': <'HTTPS://h:8443/p?q#f'>, "
        "'headers': <[<{'name': <'X-A'>, 'value': <''>}>]>, 'body': <[byte 0x61, 0x00, 0x62]>, "
        "'http_version': <'HTTP/1.1'>}"));
    request = http_request_new (args, session_key, &error);
    g_assert_no_error (error);
    g_assert_cmpuint (request->headers->len, ==, 1);
    data = g_bytes_get_data (request->body, &len);
    g_assert_cmpuint (len, ==, 3);
    g_assert_cmpint (memcmp (data, "a\0b", 3), ==, 0);
    g_assert_cmpint (request->http_version, ==, HTTP_CURL_HTTP_VERSION_1_1);
    http_request_free (request);
    g_variant_unref (args);

    // an empty table of Lua: no headers
    request = request_of (
        g_variant_new_parsed ("{'method': <'GET'>, 'url': <'http://h/'>, 'headers': <@a{sv} {}>}"));
    g_assert_cmpuint (request->headers->len, ==, 0);
    g_assert_cmpint (request->timeout_ms, ==, HTTP_TIMEOUT_MS);
    http_request_free (request);
}

static void
test_text_clean (void)
{
    char *s;

    const char *text = "a\033[31mb\tc\xff\xc2\x9b";

    s = http_text_clean (text, strlen (text));
    g_assert_cmpstr (s, ==, "a\\x1B[31mb\tc\\xFF\\x9B");
    g_free (s);
}

/* --------------------------------------------------------------------------------------------- */
/* The rules of the redirects */
/* --------------------------------------------------------------------------------------------- */

static void
test_redirect_rules (void)
{
    gboolean keep;

    g_assert_null (http_redirect_refused (curl, "http://h/a", "http://h/b?x"));
    g_assert_null (http_redirect_refused (curl, "http://h/a", "http://H:80/b"));
    // http to https on the host: an upgrade, not another origin
    g_assert_null (http_redirect_refused (curl, "http://h/a", "https://h/a"));
    g_assert_null (http_redirect_refused (curl, "http://h:8080/a", "https://h:8080/a"));
    g_assert_cmpstr (http_redirect_refused (curl, "http://h:8080/a", "https://h/a"), ==,
                     "cross_origin");
    g_assert_cmpstr (http_redirect_refused (curl, "https://h/a", "http://h/a"), ==, "downgrade");
    g_assert_cmpstr (http_redirect_refused (curl, "http://h/a", "http://g/a"), ==, "cross_origin");
    g_assert_cmpstr (http_redirect_refused (curl, "http://h/a", "http://h:81/a"), ==,
                     "cross_origin");
    g_assert_cmpstr (http_redirect_refused (curl, "https://h/a", "https://u:p@h/a"), ==,
                     "userinfo");
    g_assert_cmpstr (http_redirect_refused (curl, "http://h/a", "ftp://h/a"), ==, "scheme");
    g_assert_cmpstr (http_redirect_refused (curl, "http://h/a", "file:///etc/passwd"), ==,
                     "scheme");

    g_assert_cmpstr (http_redirect_method ("POST", 301, &keep), ==, "GET");
    g_assert_false (keep);
    g_assert_cmpstr (http_redirect_method ("PUT", 302, &keep), ==, "PUT");
    g_assert_true (keep);
    g_assert_cmpstr (http_redirect_method ("HEAD", 303, &keep), ==, "HEAD");
    g_assert_cmpstr (http_redirect_method ("DELETE", 303, &keep), ==, "GET");
    g_assert_false (keep);
    g_assert_cmpstr (http_redirect_method ("POST", 307, &keep), ==, "POST");
    g_assert_true (keep);
    g_assert_cmpstr (http_redirect_method ("POST", 308, &keep), ==, "POST");
    g_assert_false (http_redirect_status (304));
    g_assert_false (http_redirect_status (300));

    {
        char *shown = http_redirect_trace_url (curl, "https://h/p?token=secret#f");

        g_assert_cmpstr (shown, ==, "https://h/p?...");
        g_free (shown);
    }
}

/* --------------------------------------------------------------------------------------------- */
/* The body */
/* --------------------------------------------------------------------------------------------- */

static void
test_body (void)
{
    http_body_kept_t *kept = http_body_kept_new (3 * HTTP_BODY_MEMORY_MAX);
    http_body_t *a = http_body_new (kept), *b = http_body_new (kept);
    char *chunk = g_strnfill (HTTP_BODY_MEMORY_MAX, 'a');
    char buf[4];
    GError *error = NULL;
    GDir *dir;

    // in memory, then in a file without a name
    g_assert_true (http_body_append (a, "xyz", 3, spill_dir, &error));
    g_assert_cmpint (a->fd, <, 0);
    g_assert_true (http_body_append (a, chunk, HTTP_BODY_MEMORY_MAX, spill_dir, &error));
    g_assert_no_error (error);
    g_assert_cmpint (a->fd, >=, 0);
    g_assert_cmpint (http_body_read (a, 0, buf, 4, NULL), ==, 4);
    g_assert_cmpint (memcmp (buf, "xyza", 4), ==, 0);
    dir = g_dir_open (spill_dir, 0, NULL);
    g_assert_null (g_dir_read_name (dir));
    g_dir_close (dir);
    {
        GStatBuf st;

        g_assert_cmpint (g_stat (spill_dir, &st), ==, 0);
        g_assert_cmpint (st.st_mode & 0777, ==, 0700);
    }

    // the quota is of all the bodies
    g_assert_true (http_body_append (b, chunk, HTTP_BODY_MEMORY_MAX, spill_dir, &error));
    g_assert_false (http_body_append (b, chunk, HTTP_BODY_MEMORY_MAX, spill_dir, &error));
    g_assert_error (error, HTTP_BODY_ERROR, HTTP_BODY_ERROR_LIMIT);
    g_clear_error (&error);
    http_body_free (a);
    g_assert_true (http_body_append (b, chunk, HTTP_BODY_MEMORY_MAX, spill_dir, &error));

    // no directory for the file: the body stays as it was
    a = http_body_new (NULL);
    g_assert_true (http_body_append (a, chunk, HTTP_BODY_MEMORY_MAX, NULL, &error));
    g_assert_false (http_body_append (a, "x", 1, NULL, &error));
    g_assert_error (error, HTTP_BODY_ERROR, HTTP_BODY_ERROR_IO);
    g_clear_error (&error);
    g_assert_cmpuint (a->size, ==, HTTP_BODY_MEMORY_MAX);

    http_body_free (a);
    http_body_free (b);
    g_assert_cmpint (g_atomic_int_get (&kept->bytes), ==, 0);
    http_body_kept_unref (kept);
    g_free (chunk);
}

/* --------------------------------------------------------------------------------------------- */
/* The thread */
/* --------------------------------------------------------------------------------------------- */

static void
test_get (void)
{
    http_worker_t *worker = worker_new ();
    http_done_t *d;
    char *text;
    guint i;

    g_ptr_array_set_size (ended, 0);
    http_worker_start (worker, 1, get ("/ok"));
    http_worker_start (worker, 2, get ("/missing"));
    g_assert_true (wait_ended (2, 10000));

    d = ended_of (1);
    g_assert_cmpint (d->response->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpint (d->response->status, ==, 200);
    text = body_of (d->response);
    g_assert_cmpstr (text, ==, "hello");
    g_free (text);
    g_assert_cmpint (d->response->http_version, ==, 11);
    g_assert_cmpuint (d->response->trace->len, ==, 0);
    // what the server sends to the terminal comes as text
    g_assert_cmpstr (header_of (d->response, "X-Test"), ==, "\\x1B[31mred");
    // 404 is a response: complete
    d = ended_of (2);
    g_assert_cmpint (d->response->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpint (d->response->status, ==, 404);
    g_ptr_array_set_size (ended, 0);

    // many at once: one byte of the pipe may tell of several
    wakeups = 0;
    for (i = 10; i < 18; i++)
        http_worker_start (worker, i, get ("/ok"));
    g_assert_true (wait_ended (8, 10000));
    g_assert_cmpint (wakeups, <=, 8);
    g_ptr_array_set_size (ended, 0);

    http_worker_free (worker);
}

static void
test_post (void)
{
    const http_response_t *r;
    char *echo;

    r = run (request_to ("POST", "/echo",
                         ", 'body': <'a=1'>, 'headers': <[<{'name': <'X-T'>, 'value': <'y'>}>, "
                         "<{'name': <'X-T'>, 'value': <'z'>}>]>"));
    g_assert_cmpint (r->status, ==, 200);
    echo = body_of (r);
    g_assert_true (g_str_has_prefix (echo, "POST /echo HTTP/1.1\r\n"));
    g_assert_nonnull (strstr (echo, "\r\nContent-Length: 3\r\n"));
    // a header twice goes twice, in its order
    g_assert_nonnull (strstr (echo, "\r\nX-T: y\r\nX-T: z\r\n"));
    g_assert_true (g_str_has_suffix (echo, "\r\n\r\na=1"));
    // nothing of libcurl's own the request did not ask for
    g_assert_null (strstr (echo, "Content-Type"));
    g_assert_null (strstr (echo, "Expect"));
    g_free (echo);
}

static void
test_errors (void)
{
    const http_response_t *r;
    char *refused = g_strdup_printf ("http://127.0.0.1:%d/", test_closed_port ());
    char *text;

    r = run (request_to ("GET", "/big", ", 'max_response_bytes': <int64 1000>"));
    // not the whole body: no complete
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "limit");
    g_assert_cmpuint (r->body->size, <=, 1000);

    r = run (request_of (g_variant_new_parsed ("{'method': <'GET'>, 'url': <%s>}", refused)));
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "connect");
    g_assert_nonnull (r->error);
    g_free (refused);

    // gzip: the limit is of the bytes decoded, 200000 from a few hundred
    r = run (request_to ("GET", "/gzip", ", 'max_response_bytes': <int64 100000>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "limit");
    r = run (get ("/gzip"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpuint (r->body->size, ==, 200000);

    // a zero and an ESC in a header: as text, or no response at all
    r = run (get ("/nul"));
    if (r->state == HTTP_STATE_COMPLETE)
        g_assert_cmpstr (header_of (r, "X-Nul"), ==, "a\\x00b\\x1B[1m");
    else
        g_assert_cmpstr (r->error_kind, ==, "io");

    // the trailers after the body, not with the head
    r = run (get ("/trailers"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    text = body_of (r);
    g_assert_cmpstr (text, ==, "hello");
    g_free (text);
    g_assert_null (header_of (r, "X-Trailer"));
    g_assert_cmpstr (header_in (r->trailers, "X-Trailer"), ==, "t");
    g_ptr_array_set_size (ended, 0);
}

static void
test_large (void)
{
    const http_response_t *r;
    guint8 buf[1000];
    http_worker_t *worker;
    GError *error = NULL;
    gsize i;

    // a body of 1 MiB goes to a file: read back as it came
    r = run (get ("/large"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpuint (r->body->size, ==, 1024 * 1024);
    g_assert_cmpint (r->body->fd, >=, 0);
    g_assert_cmpint (http_body_read (r->body, 700000, buf, sizeof (buf), &error), ==, sizeof (buf));
    for (i = 0; i < sizeof (buf); i++)
        g_assert_cmpuint (buf[i], ==, (700000 + i) % 251);
    g_ptr_array_set_size (ended, 0);

    // no place for the file: an error of io, not a response cut short
    worker = http_worker_new (curl, "/proc/no-such-dir/http", QUOTA, on_done, NULL, NULL);
    http_worker_start (worker, 1, get ("/large"));
    g_assert_true (wait_ended (1, 10000));
    http_worker_free (worker);
    r = ended_of (1)->response;
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "io");
    g_ptr_array_set_size (ended, 0);

    // the quota: the bodies kept count, until they are released
    worker = http_worker_new (curl, spill_dir, 1536 * 1024, on_done, NULL, NULL);
    http_worker_start (worker, 1, get ("/large"));
    g_assert_true (wait_ended (1, 10000));
    http_worker_start (worker, 2, get ("/large"));
    g_assert_true (wait_ended (2, 10000));
    g_assert_cmpint (ended_of (1)->response->state, ==, HTTP_STATE_COMPLETE);
    r = ended_of (2)->response;
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "limit");
    g_ptr_array_set_size (ended, 0);
    http_worker_start (worker, 3, get ("/large"));
    g_assert_true (wait_ended (1, 10000));
    g_assert_cmpint (ended_of (3)->response->state, ==, HTTP_STATE_COMPLETE);
    // a body that outlives the thread
    http_worker_free (worker);
    g_ptr_array_set_size (ended, 0);
}

static void
test_redirects (void)
{
    const http_response_t *r;
    const http_hop_t *hop;
    char *text, *to;

    // POST after 301: GET, no body, nor its headers; the rest of the headers stay
    r = run (request_to ("POST", "/redirect/301?to=/echo",
                         ", 'body': <'secret=1'>, 'headers': <[<{'name': <'Content-Type'>, "
                         "'value': <'text/plain'>}>, <{'name': <'Authorization'>, 'value': "
                         "<'Bearer t'>}>]>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpint (r->status, ==, 200);
    text = body_of (r);
    g_assert_true (g_str_has_prefix (text, "GET /echo "));
    g_assert_null (strstr (text, "secret"));
    g_assert_null (strstr (text, "Content-Type"));
    g_assert_nonnull (strstr (text, "Authorization: Bearer t"));
    g_free (text);
    g_assert_cmpuint (r->trace->len, ==, 1);
    hop = (const http_hop_t *) g_ptr_array_index (r->trace, 0);
    g_assert_cmpstr (hop->method, ==, "POST");
    g_assert_cmpint (hop->status, ==, 301);
    // the query of the hop is not shown
    g_assert_true (g_str_has_suffix (hop->url, "/redirect/301?..."));

    // 307 and 308: the method and the body again; the Location relative
    r = run (request_to ("POST", "/redirect/307?to=../echo", ", 'body': <'b=2'>"));
    text = body_of (r);
    g_assert_true (g_str_has_prefix (text, "POST /echo "));
    g_assert_true (g_str_has_suffix (text, "\r\n\r\nb=2"));
    g_free (text);
    r = run (request_to ("PUT", "/redirect/308?to=/echo", ", 'body': <'c=3'>"));
    text = body_of (r);
    g_assert_true (g_str_has_prefix (text, "PUT /echo "));
    g_assert_true (g_str_has_suffix (text, "c=3"));
    g_free (text);
    // 302 keeps a PUT; 303 makes it GET, HEAD stays HEAD
    r = run (request_to ("PUT", "/redirect/302?to=/echo", ", 'body': <'d=4'>"));
    text = body_of (r);
    g_assert_true (g_str_has_prefix (text, "PUT /echo "));
    g_free (text);
    r = run (request_to ("DELETE", "/redirect/303?to=/echo", ""));
    text = body_of (r);
    g_assert_true (g_str_has_prefix (text, "GET /echo "));
    g_free (text);
    r = run (request_to ("HEAD", "/redirect/303?to=/ok", ""));
    g_assert_cmpint (r->status, ==, 200);
    g_assert_cmpstr (((const http_hop_t *) g_ptr_array_index (r->trace, 0))->method, ==, "HEAD");

    // not followed: 304, follow = false
    r = run (get ("/redirect/304?to=/ok"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpint (r->status, ==, 304);
    r = run (request_to ("GET", "/redirect/302?to=/ok", ", 'redirect': <{'follow': <false>}>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpint (r->status, ==, 302);
    g_assert_cmpstr (header_of (r, "Location"), ==, "/ok");

    // round, and too many
    r = run (get ("/loop"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "redirect_policy");
    r = run (request_to ("GET", "/hop/3", ", 'redirect': <{'max': <int64 2>}>"));
    g_assert_cmpstr (r->error_kind, ==, "redirect_policy");
    g_assert_cmpuint (r->trace->len, ==, 2);
    r = run (request_to ("GET", "/hop/3", ", 'redirect': <{'max': <int64 3>}>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_COMPLETE);
    g_assert_cmpuint (r->trace->len, ==, 3);

    // the time is of all the hops: 5 of 300 ms do not go in 1 s
    r = run (request_to ("GET", "/slowhop/5", ", 'timeout_ms': <int64 1000>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "timeout");
    g_assert_cmpfloat (r->total_ms, <, 1900);

    // another origin: nothing of the request goes there, the redirect stays to be read
    g_atomic_int_set (&other->hits, 0);
    to = url_of (other, "/echo");
    text = g_strdup_printf ("/redirect/307?to=%s", to);
    r = run (request_to ("POST", text,
                         ", 'body': <'password=1'>, 'headers': <[<{'name': <'Authorization'>, "
                         "'value': <'Bearer t'>}>]>"));
    g_assert_cmpint (r->state, ==, HTTP_STATE_ERROR);
    g_assert_cmpstr (r->error_kind, ==, "redirect_policy");
    g_assert_nonnull (strstr (r->error, "cross_origin"));
    g_assert_cmpint (r->status, ==, 307);
    g_assert_cmpint (g_atomic_int_get (&other->hits), ==, 0);
    g_free (text);
    g_free (to);
    // nor a secret of the query, by a GET
    to = url_of (other, "/echo?key=secret");
    text = g_strdup_printf ("/redirect/302?to=%s", to);
    r = run (get (text));
    g_assert_cmpstr (r->error_kind, ==, "redirect_policy");
    g_assert_null (strstr (r->error, "secret"));
    g_assert_cmpint (g_atomic_int_get (&other->hits), ==, 0);
    g_free (text);
    g_free (to);
    // to another scheme
    r = run (get ("/redirect/302?to=file:///etc/passwd"));
    g_assert_cmpstr (r->error_kind, ==, "redirect_policy");
    g_ptr_array_set_size (ended, 0);
}

static void
test_cancel (void)
{
    http_worker_t *worker = worker_new ();
    gint64 start;
    guint64 i;

    g_ptr_array_set_size (ended, 0);
    http_worker_start (worker, 1, get ("/slow"));
    // the server has it, waiting
    g_assert_false (wait_ended (1, 300));
    start = g_get_monotonic_time ();
    http_worker_cancel (worker, 1);
    g_assert_true (wait_ended (1, 5000));
    g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_USEC_PER_SEC);
    g_assert_cmpint (ended_of (1)->response->state, ==, HTTP_STATE_CANCELLED);
    // a cancel after the end changes nothing, and nothing more comes
    http_worker_cancel (worker, 1);
    g_assert_false (wait_ended (2, 300));
    g_ptr_array_set_size (ended, 0);

    // a cancel at once after the start, against the end of a quick one: one end each, whichever
    for (i = 100; i < 120; i++)
    {
        http_worker_start (worker, i, get ("/ok"));
        http_worker_cancel (worker, i);
    }
    g_assert_true (wait_ended (20, 10000));
    g_assert_false (wait_ended (21, 300));
    for (i = 100; i < 120; i++)
    {
        const http_state_t state = ended_of (i)->response->state;

        g_assert_true (state == HTTP_STATE_CANCELLED || state == HTTP_STATE_COMPLETE);
    }
    g_ptr_array_set_size (ended, 0);

    // the end of the editor while a request runs: no wait for the server
    http_worker_start (worker, 2, get ("/slow"));
    g_assert_false (wait_ended (1, 300));
    start = g_get_monotonic_time ();
    http_worker_free (worker);
    g_assert_cmpint (g_get_monotonic_time () - start, <, 2 * G_USEC_PER_SEC);
    g_assert_cmpint (channel_fd, ==, -1);
    // what ended in the end is dropped, not told
    g_assert_cmpuint (ended->len, ==, 0);
}

/* --------------------------------------------------------------------------------------------- */

static void
remove_dir (const char *path)
{
    GDir *dir = g_dir_open (path, 0, NULL);
    const char *name;

    while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
    {
        char *child = g_build_filename (path, name, (char *) NULL);

        (void) g_remove (child);
        g_free (child);
    }
    if (dir != NULL)
        g_dir_close (dir);
    (void) g_rmdir (path);
}

int
main (int argc, char **argv)
{
    char *error = NULL;
    char *top;
    int result;

    g_test_init (&argc, &argv, NULL);
    top = g_dir_make_tmp ("http-worker-XXXXXX", NULL);
    g_assert_nonnull (top);
    spill_dir = g_build_filename (top, "spill", (char *) NULL);

    g_test_add_func ("/http/request-checks", test_request_checks);
    g_test_add_func ("/http/text-clean", test_text_clean);

    curl = http_curl_load (&error);
    if (curl == NULL)
    {
        g_test_message ("no libcurl, the transfers are not checked: %s", error);
        g_free (error);
    }
    else
    {
        ended = g_ptr_array_new_with_free_func (http_done_free);
        server = test_server_start ();
        other = test_server_start ();
        g_test_add_func ("/http/redirect-rules", test_redirect_rules);
        g_test_add_func ("/http/body", test_body);
        g_test_add_func ("/http/get", test_get);
        g_test_add_func ("/http/post", test_post);
        g_test_add_func ("/http/errors", test_errors);
        g_test_add_func ("/http/large", test_large);
        g_test_add_func ("/http/redirects", test_redirects);
        g_test_add_func ("/http/cancel", test_cancel);
    }

    result = g_test_run ();

    test_server_stop_all ();
    if (ended != NULL)
        g_ptr_array_free (ended, TRUE);
    remove_dir (spill_dir);
    (void) g_rmdir (top);
    g_free (spill_dir);
    g_free (top);
    return result;
}
