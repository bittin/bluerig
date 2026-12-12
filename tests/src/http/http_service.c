/*
   The http plugin: its service, as a script calls it, against a server of the test.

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
#include "lib/editor-plugin.h"
#include "lib/plugin-service.h"

#include "src/plugins/http/http-curl.h"

#include "test-server.h"

const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */
/* What the program gives the plugin */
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
}

GQuark
mc_service_error_quark (void)
{
    return g_quark_from_static_string ("mc-service-error-quark");
}

static mc_service_call_fn service_fn = NULL;
static void *service_data = NULL;
static GThread *main_thread = NULL;
static GPtrArray *signals = NULL;  // GVariant, the arguments of "finished"

static gboolean
host_register (mc_editor_host_t *host, const char *name, mc_service_call_fn call, void *data,
               GError **error)
{
    (void) host;
    (void) error;
    g_assert_cmpstr (name, ==, "http");
    service_fn = call;
    service_data = data;
    return TRUE;
}

static void
host_unregister (mc_editor_host_t *host, const char *name)
{
    (void) host;
    (void) name;
    service_fn = NULL;
}

static void
host_emit (mc_editor_host_t *host, const char *name, const char *signal, GVariant *args)
{
    (void) host;
    g_assert_cmpstr (name, ==, "http");
    g_assert_cmpstr (signal, ==, "finished");
    // never from the thread of libcurl
    g_assert_true (g_thread_self () == main_thread);
    g_ptr_array_add (signals, g_variant_ref_sink (args));
}

/* --------------------------------------------------------------------------------------------- */

static test_server_t *server = NULL;

/* A call of the service; NULL with *error */
static GVariant *
call (const char *method, GVariant *args, GError **error)
{
    GVariant *answer;

    if (args != NULL)
        g_variant_ref_sink (args);
    answer = service_fn (service_data, method, args, error);
    if (args != NULL)
        g_variant_unref (args);
    return answer;
}

static GVariant *
call_ok (const char *method, GVariant *args)
{
    GError *error = NULL;
    GVariant *answer = call (method, args, &error);

    g_assert_no_error (error);
    g_assert_nonnull (answer);
    return g_variant_ref_sink (answer);
}

static char *
string_of (GVariant *dict, const char *key)
{
    char *value = NULL;

    g_assert_true (g_variant_lookup (dict, key, "s", &value));
    return value;
}

static char *
open_session (void)
{
    GVariant *r = call_ok ("open_session", NULL);
    char *token = string_of (r, "session");

    g_variant_unref (r);
    g_assert_cmpuint (strlen (token), ==, 32);
    return token;
}

static char *
start (const char *session, const char *path)
{
    char *url = g_strdup_printf ("http://127.0.0.1:%d%s", server->port, path);
    GVariant *r = call_ok ("start",
                           g_variant_new_parsed ("{'session': <%s>, 'method': <'GET'>, "
                                                 "'url': <%s>}",
                                                 session, url));
    char *id = string_of (r, "id");

    g_variant_unref (r);
    g_free (url);
    return id;
}

/* Run the loop until @count signals have come; FALSE when they have not in @ms */
static gboolean
wait_signals (guint count, int ms)
{
    const gint64 until = g_get_monotonic_time () + (gint64) ms * 1000;

    while (signals->len < count && g_get_monotonic_time () < until)
    {
        struct pollfd p = { .fd = channel_fd, .events = POLLIN };

        if (channel_fd >= 0 && poll (&p, 1, 50) > 0)
            channel_fn (channel_fd, channel_info);
        else if (channel_fd < 0)
            g_usleep (50000);
    }
    return signals->len >= count;
}

static GVariant *
id_args (const char *session, const char *id)
{
    return g_variant_new_parsed ("{'session': <%s>, 'id': <%s>}", session, id);
}

/* --------------------------------------------------------------------------------------------- */

static void
test_service (void)
{
    char *a = open_session (), *b = open_session ();
    char *id, *state, *text;
    GVariant *r, *data;
    GError *error = NULL;
    gboolean eof = FALSE;
    gsize len;

    r = call_ok ("capabilities", NULL);
    g_assert_true (g_variant_lookup_value (r, "protocol_version", NULL) != NULL);
    g_variant_unref (r);

    g_ptr_array_set_size (signals, 0);
    id = start (a, "/ok");
    g_assert_true (wait_signals (1, 10000));
    // the signal: the id and how it ended, nothing more
    r = (GVariant *) g_ptr_array_index (signals, 0);
    g_assert_cmpuint (g_variant_n_children (r), ==, 2);
    text = string_of (r, "id");
    g_assert_cmpstr (text, ==, id);
    g_free (text);
    state = string_of (r, "state");
    g_assert_cmpstr (state, ==, "complete");
    g_free (state);

    // another session does not see it
    g_assert_null (call ("result", id_args (b, id), &error));
    g_assert_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS);
    g_assert_cmpstr (error->message, ==, "unknown_request");
    g_clear_error (&error);
    g_assert_null (call ("read_body", id_args ("nobody", id), &error));
    g_assert_cmpstr (error->message, ==, "unknown_session");
    g_clear_error (&error);

    r = call_ok ("result", id_args (a, id));
    state = string_of (r, "state");
    g_assert_cmpstr (state, ==, "complete");
    g_free (state);
    g_variant_unref (r);

    r = call_ok ("read_body",
                 g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, "
                                       "'offset': <int64 1>, 'length': <int64 3>}",
                                       a, id));
    data = g_variant_lookup_value (r, "data", G_VARIANT_TYPE_BYTESTRING);
    g_assert_cmpint (memcmp (g_variant_get_fixed_array (data, &len, 1), "ell", 3), ==, 0);
    g_assert_cmpuint (len, ==, 3);
    g_assert_true (g_variant_lookup (r, "eof", "b", &eof));
    g_assert_false (eof);
    g_variant_unref (data);
    g_variant_unref (r);

    // a cancel after the end; a release twice
    r = call_ok ("cancel", id_args (a, id));
    state = string_of (r, "reason");
    g_assert_cmpstr (state, ==, "already_finished");
    g_free (state);
    g_variant_unref (r);
    g_variant_unref (call_ok ("release", id_args (a, id)));
    g_variant_unref (call_ok ("release", id_args (a, id)));
    g_assert_null (call ("result", id_args (a, id), &error));
    g_clear_error (&error);
    g_free (id);

    // an option it does not know
    g_assert_null (call ("start",
                         g_variant_new_parsed ("{'session': <%s>, 'method': <'GET'>, 'url': "
                                               "<'http://127.0.0.1/'>, 'insecure': <true>}",
                                               a),
                         &error));
    g_assert_nonnull (strstr (error->message, "invalid_request"));
    g_clear_error (&error);

    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", a)));
    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", b)));
    g_free (a);
    g_free (b);
}

static void
test_busy (void)
{
    char *s = open_session ();
    char *ids[32];
    GError *error = NULL;
    GVariant *r;
    int i;

    g_ptr_array_set_size (signals, 0);
    for (i = 0; i < 32; i++)
        ids[i] = start (s, "/slow");
    // no more: release some first
    g_assert_null (call ("start",
                         g_variant_new_parsed ("{'session': <%s>, 'method': <'GET'>, 'url': "
                                               "<'http://127.0.0.1/'>}",
                                               s),
                         &error));
    g_assert_nonnull (strstr (error->message, "busy"));
    g_clear_error (&error);

    // a result that runs is not released; a cancel goes
    r = call_ok ("release", id_args (s, ids[0]));
    g_assert_true (g_variant_lookup_value (r, "reason", NULL) != NULL);
    g_variant_unref (r);
    g_variant_unref (call_ok ("cancel", id_args (s, ids[0])));
    g_assert_true (wait_signals (1, 5000));

    // the session closed: the rest is cancelled, and nobody is told
    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", s)));
    g_assert_false (wait_signals (2, 1500));
    for (i = 0; i < 32; i++)
        g_free (ids[i]);
    g_free (s);

    // the room is there again
    s = open_session ();
    g_free (start (s, "/ok"));
    g_assert_true (wait_signals (2, 10000));
    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", s)));
    g_free (s);
}

static char *top = NULL;

static void
test_save (void)
{
    char *s = open_session ();
    char *id, *path, *other, *link, *data;
    GError *error = NULL;
    GVariant *r;
    gsize len, i;

    g_ptr_array_set_size (signals, 0);
    id = start (s, "/large");
    g_assert_true (wait_signals (1, 10000));
    path = g_build_filename (top, "body.bin", (char *) NULL);

    // the bytes as they came, from the file of the body
    r = call_ok (
        "save_body",
        g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <%s>}", s, id, path));
    g_variant_unref (r);
    g_assert_true (g_file_get_contents (path, &data, &len, NULL));
    g_assert_cmpuint (len, ==, 1024 * 1024);
    for (i = 0; i < len; i += 4099)
        g_assert_cmpuint ((guint8) data[i], ==, i % 251);
    g_free (data);

    // there already: not without overwrite
    g_assert_null (
        call ("save_body",
              g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <%s>}", s, id, path),
              &error));
    g_assert_true (g_str_has_prefix (error->message, "exists"));
    g_clear_error (&error);
    // the mode of the file replaced stays
    g_assert_cmpint (g_chmod (path, 0600), ==, 0);
    g_variant_unref (call_ok ("save_body",
                              g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <%s>, "
                                                    "'overwrite': <true>}",
                                                    s, id, path)));
    {
        GStatBuf st;

        g_assert_cmpint (g_stat (path, &st), ==, 0);
        g_assert_cmpint (st.st_mode & 0777, ==, 0600);
    }

    // a link is replaced, the file it points at stays as it was
    other = g_build_filename (top, "other.txt", (char *) NULL);
    link = g_build_filename (top, "link.bin", (char *) NULL);
    g_assert_true (g_file_set_contents (other, "keep", -1, NULL));
    g_assert_cmpint (symlink (other, link), ==, 0);
    g_assert_null (
        call ("save_body",
              g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <%s>}", s, id, link),
              &error));
    g_clear_error (&error);
    g_variant_unref (call_ok ("save_body",
                              g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <%s>, "
                                                    "'overwrite': <true>}",
                                                    s, id, link)));
    g_assert_false (g_file_test (link, G_FILE_TEST_IS_SYMLINK));
    g_assert_true (g_file_get_contents (other, &data, NULL, NULL));
    g_assert_cmpstr (data, ==, "keep");
    g_free (data);

    // a path of its own, not one relative to whatever
    g_assert_null (
        call ("save_body",
              g_variant_new_parsed ("{'session': <%s>, 'id': <%s>, 'target': <'x.bin'>}", s, id),
              &error));
    g_clear_error (&error);

    (void) g_remove (path);
    (void) g_remove (other);
    (void) g_remove (link);
    g_free (path);
    g_free (other);
    g_free (link);
    g_free (id);
    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", s)));
    g_free (s);
}

/* The request /echo of a session, as the server had it */
static char *
echo_of (const char *session, const char *extra)
{
    char *url = g_strdup_printf ("http://127.0.0.1:%d/echo", server->port);
    char *text = g_strdup_printf ("{'session': <'%s'>, 'method': <'GET'>, 'url': <'%s'>%s}",
                                  session, url, extra);
    GVariant *r = call_ok ("start", g_variant_new_parsed (text));
    char *id = string_of (r, "id"), *echo;
    GVariant *data;
    const char *bytes;
    gsize len;

    g_variant_unref (r);
    g_ptr_array_set_size (signals, 0);
    g_assert_true (wait_signals (1, 10000));
    r = call_ok ("read_body", id_args (session, id));
    data = g_variant_lookup_value (r, "data", G_VARIANT_TYPE_BYTESTRING);
    bytes = g_variant_get_fixed_array (data, &len, 1);
    echo = g_strndup (bytes, len);
    g_variant_unref (data);
    g_variant_unref (r);
    g_variant_unref (call_ok ("release", id_args (session, id)));
    g_free (id);
    g_free (text);
    g_free (url);
    return echo;
}

static void
test_cookies_auth (void)
{
    char *a = open_session (), *b = open_session ();
    char *url = g_strdup_printf ("http://127.0.0.1:%d/setcookie", server->port);
    GVariant *r;
    char *echo, *id;

    // the cookie the server sets goes back in the same session, when the request asks for them
    r = call_ok ("start",
                 g_variant_new_parsed ("{'session': <%s>, 'method': <'GET'>, 'url': <%s>, "
                                       "'cookies': <true>}",
                                       a, url));
    id = string_of (r, "id");
    g_variant_unref (r);
    g_ptr_array_set_size (signals, 0);
    g_assert_true (wait_signals (1, 10000));
    g_variant_unref (call_ok ("release", id_args (a, id)));
    g_free (id);

    echo = echo_of (a, ", 'cookies': <true>");
    g_assert_nonnull (strstr (echo, "\r\nCookie: sid=abc\r\n"));
    g_free (echo);
    echo = echo_of (a, "");
    g_assert_null (strstr (echo, "Cookie"));
    g_free (echo);
    // not in another session
    echo = echo_of (b, ", 'cookies': <true>");
    g_assert_null (strstr (echo, "Cookie"));
    g_free (echo);
    // nor once they are cleared
    g_variant_unref (call_ok ("clear_cookies", g_variant_new_parsed ("{'session': <%s>}", a)));
    echo = echo_of (a, ", 'cookies': <true>");
    g_assert_null (strstr (echo, "Cookie"));
    g_free (echo);

    // auth basic: libcurl sends it
    echo = echo_of (a, ", 'auth': <{'type': <'basic'>, 'user': <'user'>, 'password': <'pass'>}>");
    g_assert_nonnull (strstr (echo, "\r\nAuthorization: Basic dXNlcjpwYXNz\r\n"));
    g_free (echo);

    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", a)));
    g_variant_unref (call_ok ("close_session", g_variant_new_parsed ("{'session': <%s>}", b)));
    g_free (url);
    g_free (a);
    g_free (b);
}

static void
test_files (void)
{
    char *secrets = g_build_filename (top, "secrets.env", (char *) NULL);
    char *link = g_build_filename (top, "link.env", (char *) NULL);
    char *sub = g_build_filename (top, "req", (char *) NULL);
    char *inner = g_build_filename (sub, "a.bin", (char *) NULL);
    char *escape = g_build_filename (sub, "out.bin", (char *) NULL);
    GError *error = NULL;
    gboolean inside = TRUE;
    GVariant *r;

    // a file of secrets only when it is the user's alone
    g_assert_true (g_file_set_contents (secrets, "K=v\n", -1, NULL));
    g_assert_cmpint (g_chmod (secrets, 0600), ==, 0);
    r = call_ok ("read_private", g_variant_new_parsed ("{'path': <%s>}", secrets));
    g_assert_nonnull (r);
    g_variant_unref (r);
    g_assert_cmpint (g_chmod (secrets, 0640), ==, 0);
    g_assert_null (call ("read_private", g_variant_new_parsed ("{'path': <%s>}", secrets), &error));
    g_assert_true (g_str_has_prefix (error->message, "unsafe"));
    g_clear_error (&error);
    g_assert_cmpint (g_chmod (secrets, 0600), ==, 0);
    g_assert_cmpint (symlink (secrets, link), ==, 0);
    g_assert_null (call ("read_private", g_variant_new_parsed ("{'path': <%s>}", link), &error));
    g_assert_true (g_str_has_prefix (error->message, "unsafe"));
    g_clear_error (&error);
    g_assert_null (
        call ("read_private", g_variant_new_parsed ("{'path': <'/nonexistent/x'>}"), &error));
    g_assert_true (g_str_has_prefix (error->message, "missing"));
    g_clear_error (&error);

    // a file of secrets written: the user's alone, over a file of the user, never over a link
    g_assert_cmpint (unlink (secrets), ==, 0);
    r = call_ok ("write_private",
                 g_variant_new_parsed ("{'path': <%s>, 'data': <'K=enc:AA==\\n'>}", secrets));
    g_variant_unref (r);
    {
        struct stat st;
        char *text = NULL;

        g_assert_cmpint (lstat (secrets, &st), ==, 0);
        g_assert_cmpint (st.st_mode & 0777, ==, 0600);
        g_assert_true (g_file_get_contents (secrets, &text, NULL, NULL));
        g_assert_cmpstr (text, ==, "K=enc:AA==\n");
        g_free (text);
    }
    g_assert_null (call ("write_private",
                         g_variant_new_parsed ("{'path': <%s>, 'data': <'x'>}", link), &error));
    g_assert_true (g_str_has_prefix (error->message, "unsafe"));
    g_clear_error (&error);
    r = call_ok ("read_private", g_variant_new_parsed ("{'path': <%s>}", secrets));
    g_variant_unref (r);

    // where a file a request sends is: a link out of the directory is out
    g_assert_cmpint (g_mkdir (sub, 0700), ==, 0);
    g_assert_true (g_file_set_contents (inner, "x", -1, NULL));
    g_assert_cmpint (symlink (secrets, escape), ==, 0);
    r = call_ok ("file_info", g_variant_new_parsed ("{'path': <%s>, 'root': <%s>}", inner, sub));
    g_assert_true (g_variant_lookup (r, "inside", "b", &inside));
    g_assert_true (inside);
    g_variant_unref (r);
    r = call_ok ("file_info", g_variant_new_parsed ("{'path': <%s>, 'root': <%s>}", escape, sub));
    g_assert_true (g_variant_lookup (r, "inside", "b", &inside));
    g_assert_false (inside);
    g_variant_unref (r);

    // the hash of a content: another content, another hash
    r = call_ok ("file_hash", g_variant_new_parsed ("{'path': <%s>}", inner));
    {
        char *hex = string_of (r, "sha256");

        // SHA-256 of "x"
        g_assert_cmpstr (hex, ==,
                         "2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881");
        g_free (hex);
    }
    g_variant_unref (r);
    // of the bytes given, the same
    r = call_ok ("file_hash", g_variant_new_parsed ("{'data': <'x'>}"));
    {
        char *hex = string_of (r, "sha256");

        g_assert_cmpstr (hex, ==,
                         "2d711642b726b04401627ca9fbac32f5c8530fb1903cc4db02258717921a4881");
        g_free (hex);
    }
    g_variant_unref (r);
    g_assert_null (
        call ("file_hash", g_variant_new_parsed ("{'path': <'/nonexistent/h'>}"), &error));
    g_assert_true (g_str_has_prefix (error->message, "missing"));
    g_clear_error (&error);

    (void) g_remove (escape);
    (void) g_remove (inner);
    (void) g_rmdir (sub);
    (void) g_remove (link);
    (void) g_remove (secrets);
    g_free (escape);
    g_free (inner);
    g_free (sub);
    g_free (link);
    g_free (secrets);
}

/* --------------------------------------------------------------------------------------------- */

int
main (int argc, char **argv)
{
    const mc_editor_plugin_t *plugin;
    mc_editor_host_t host;
    char *error = NULL;
    void *data;
    int result;

    g_test_init (&argc, &argv, NULL);
    // the cache of the large bodies is the test's
    top = g_dir_make_tmp ("http-service-XXXXXX", NULL);
    g_setenv ("XDG_CACHE_HOME", top, TRUE);
    main_thread = g_thread_self ();
    signals = g_ptr_array_new_with_free_func ((GDestroyNotify) g_variant_unref);

    memset (&host, 0, sizeof (host));
    host.service_register = host_register;
    host.service_unregister = host_unregister;
    host.service_emit = host_emit;
    plugin = mc_editor_plugin_register ();
    data = plugin->open (&host, NULL);
    g_assert_nonnull (data);
    g_assert_nonnull (service_fn);

    if (http_curl_load (&error) == NULL)
    {
        g_test_message ("no libcurl: %s", error);
        g_free (error);
    }
    else
    {
        server = test_server_start ();
        g_test_add_func ("/http-service/calls", test_service);
        g_test_add_func ("/http-service/busy", test_busy);
        g_test_add_func ("/http-service/save", test_save);
        g_test_add_func ("/http-service/cookies-auth", test_cookies_auth);
        g_test_add_func ("/http-service/files", test_files);
    }
    result = g_test_run ();

    plugin->close (data);
    g_assert_null (service_fn);
    test_server_stop_all ();
    g_ptr_array_free (signals, TRUE);
    {
        char *cache = g_build_filename (top, "bluerig", "http", (char *) NULL);
        char *parent = g_build_filename (top, "bluerig", (char *) NULL);

        (void) g_rmdir (cache);
        (void) g_rmdir (parent);
        g_free (cache);
        g_free (parent);
    }
    (void) g_rmdir (top);
    g_free (top);
    return result;
}
