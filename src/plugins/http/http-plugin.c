/*
   The http plugin of the editor: the service "http", requests of HTTP that do not hold the editor.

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

/** \file
 *  \brief Source: the http plugin of the editor
 *
 *  A module the editor loads from its directory of plugins.  It offers the service "http": a
 *  script sends a request and is told when it has ended; the transfer runs in a thread of the
 *  plugin, with libcurl, which the plugin loads the first time it is asked for.
 *
 *  Methods, with their arguments and answers, a{sv}:
 *
 *    capabilities   -> protocol_version, available, error (when not), curl_version,
 *                      tls_backend, async_dns, http2, http3, options (the keys of start)
 *    open_session   -> session (a token)
 *    close_session  session: what runs is cancelled, the results go
 *    start          session, method, url, headers (a list of { name, value }), body (a string,
 *                   bytes or text), timeout_ms, connect_timeout_ms, max_response_bytes,
 *                   http_version ("1.0", "1.1", "2"), redirect ({ follow = true, max = 10 }),
 *                   cookies (true: those of the session, each sent to its site only), auth
 *                   ({ type = "digest" or "basic", user, password }: libcurl answers the
 *                   challenge) -> id
 *    clear_cookies  session: the cookies of the session go
 *    read_private   path -> data: a file of secrets, read only when it is a plain file of the
 *                   user's, no link, 0600; "missing", "unsafe" (with what to do), "io"
 *    file_info      path, root -> real (the path, links followed), inside (it is under root,
 *                   the same way), size: for a script that sends a file, a plain one
 *    file_hash      path, or data (the bytes) -> sha256 (hex): what a script trusts is a
 *                   content, not a name; "missing" when the file is not there
 *    cancel         session, id -> accepted; reason (already_finished, unknown_request) when not
 *    result         session, id -> state (pending, complete, error, cancelled), status,
 *                   http_version, headers, trailers, body_size, total_ms, url, redirects,
 *                   trace (a list of { method, url, status }: the hops before the last),
 *                   error_kind, error.  The URLs as a trace shows them: no query, "?..." for
 *                   one.
 *    read_body      session, id, offset, length (at most 64 KiB) -> data (bytes), eof
 *    save_body      session, id, target (an absolute path), overwrite -> bytes; the bytes of the
 *                   body as they came, decoded; "exists" when the file is there and overwrite is
 *                   not set: a link is not followed, the file is replaced whole or not at all
 *    release        session, id: the result goes; not a cancel.  A result never asked for goes
 *                   by itself after 5 minutes
 *
 *  Signal "finished", id, state: a request has ended; its result waits for the session that
 *  started it.  The signal says nothing else: every script hears it.
 *
 *  A status of 4xx or 5xx is a response like any other: state complete.  The errors, error_kind:
 *  invalid_request, busy, dns, connect, tls, timeout, io, limit, redirect_policy, internal.
 *
 *  The redirects 301, 302, 303, 307 and 308 are followed on the origin of the request only, and
 *  from http to https on its host: a redirect elsewhere, or from https to http, ends the request
 *  with redirect_policy, the response of the redirect kept.  POST becomes GET after 301 and 302,
 *  anything but HEAD after 303, and the body and its headers go then.  The time of the request
 *  is that of all its hops.
 */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "lib/global.h"
#include "lib/editor-plugin.h"
#include "lib/plugin-service.h"

#include "http-curl.h"
#include "http-file.h"
#include "http-request.h"
#include "http-worker.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

#define HTTP_SERVICE          "http"
#define HTTP_PROTOCOL_VERSION 1

#define HTTP_SESSIONS_MAX     16
#define HTTP_RESULTS_MAX      32                   // requests running and results not released
#define HTTP_BODIES_MAX       (128 * 1024 * 1024)  // the bodies of the results kept, together
#define HTTP_RESULT_TTL_US    (5 * 60 * G_USEC_PER_SEC)  // a result nobody asked for goes after it
#define HTTP_READ_MAX         (64 * 1024)
#define HTTP_TOKEN_BYTES      16

/*** file scope type declarations ****************************************************************/

typedef struct http_session_t http_session_t;

/* A request and, once it has ended, its result */
typedef struct
{
    guint64 num;
    char *id;
    http_session_t *session;    // NULL when the session has closed: nobody reads it
    http_response_t *response;  // NULL while it runs
    gint64 ended;               // monotonic time of the end
    gboolean cancelled;         // a cancel has gone to the worker
    gboolean asked;             // the result has been asked for: it does not expire
} http_item_t;

struct http_session_t
{
    char *token;
    GHashTable *items;  // id -> http_item_t, not owned
    http_jar_t *jar;    // the cookies, made when a request first asks for them
};

typedef struct
{
    mc_editor_host_t *host;
    http_worker_t *worker;
    GHashTable *sessions;  // token -> http_session_t
    GHashTable *items;     // num -> http_item_t, owned
    guint64 next;
} http_plugin_t;

/*** forward declarations (file scope functions) *************************************************/

const mc_editor_plugin_t *mc_editor_plugin_register (void);

/*** file scope variables ************************************************************************/

/* The keys of start the service owns */
static const char *const http_start_own_keys[] = { "session", NULL };

static const char *const http_option_keys[] = {
    "method",
    "url",
    "headers",
    "body",
    "timeout_ms",
    "connect_timeout_ms",
    "max_response_bytes",
    "http_version",
    "redirect",
    "cookies",
    "auth",
};

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

static void
http_item_free (gpointer data)
{
    http_item_t *item = (http_item_t *) data;

    if (item->session != NULL)
        g_hash_table_remove (item->session->items, item->id);
    http_response_free (item->response);
    g_free (item->id);
    g_free (item);
}

/* --------------------------------------------------------------------------------------------- */

static void
http_session_free (gpointer data)
{
    http_session_t *session = (http_session_t *) data;

    g_hash_table_destroy (session->items);
    // the requests that run keep the jar until they end
    http_jar_unref (session->jar);
    g_free (session->token);
    g_free (session);
}

/* --------------------------------------------------------------------------------------------- */

/* A random token of the system's generator; NULL when it gives none */
static char *
http_token_new (void)
{
    guint8 bytes[HTTP_TOKEN_BYTES];
    gsize got = 0;
    int fd;
    GString *token;
    size_t i;

    fd = open ("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    while (got < sizeof (bytes))
    {
        const ssize_t n = read (fd, bytes + got, sizeof (bytes) - got);

        if (n > 0)
            got += (gsize) n;
        else if (n < 0 && errno == EINTR)
            continue;
        else
            break;
    }
    close (fd);
    if (got < sizeof (bytes))
        return NULL;

    token = g_string_sized_new (2 * sizeof (bytes));
    for (i = 0; i < sizeof (bytes); i++)
        g_string_append_printf (token, "%02x", bytes[i]);
    return g_string_free (token, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

static const char *
http_state_name (http_state_t state)
{
    switch (state)
    {
    case HTTP_STATE_COMPLETE:
        return "complete";
    case HTTP_STATE_ERROR:
        return "error";
    case HTTP_STATE_CANCELLED:
        return "cancelled";
    default:
        return "pending";
    }
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_answer_empty (void)
{
    return g_variant_new_array (G_VARIANT_TYPE ("{sv}"), NULL, 0);
}

/* --------------------------------------------------------------------------------------------- */

/* The results nobody has asked for go after a while */
static void
http_expire (http_plugin_t *p)
{
    const gint64 now = g_get_monotonic_time ();
    GHashTableIter iter;
    gpointer value;

    g_hash_table_iter_init (&iter, p->items);
    while (g_hash_table_iter_next (&iter, NULL, &value))
    {
        const http_item_t *item = (const http_item_t *) value;

        if (item->response != NULL && !item->asked && now - item->ended > HTTP_RESULT_TTL_US)
            g_hash_table_iter_remove (&iter);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* The worker tells of the requests that have ended */
static void
http_requests_done (GPtrArray *done, void *data)
{
    http_plugin_t *p = (http_plugin_t *) data;
    GPtrArray *signals = g_ptr_array_new_with_free_func ((GDestroyNotify) g_variant_unref);
    guint i;

    // the state first, all of it: a script that hears the signal calls the service at once
    for (i = 0; i < done->len; i++)
    {
        http_done_t *d = (http_done_t *) g_ptr_array_index (done, i);
        http_item_t *item = (http_item_t *) g_hash_table_lookup (p->items, &d->id);
        GVariantDict dict;

        if (item == NULL)
            continue;
        if (item->session == NULL)
        {
            g_hash_table_remove (p->items, &d->id);
            continue;
        }
        item->response = d->response;
        d->response = NULL;
        item->ended = g_get_monotonic_time ();

        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (&dict, "id", "s", item->id);
        g_variant_dict_insert (&dict, "state", "s", http_state_name (item->response->state));
        g_ptr_array_add (signals, g_variant_ref_sink (g_variant_dict_end (&dict)));
    }
    g_ptr_array_free (done, TRUE);

    for (i = 0; i < signals->len; i++)
        p->host->service_emit (p->host, HTTP_SERVICE, "finished",
                               (GVariant *) g_ptr_array_index (signals, i));
    g_ptr_array_free (signals, TRUE);
}

/* --------------------------------------------------------------------------------------------- */

/* The worker, made the first time a request starts; FALSE with @error when there is no libcurl */
static gboolean
http_worker_ready (http_plugin_t *p, GError **error)
{
    const http_curl_t *curl;
    char *message = NULL;

    if (p->worker != NULL)
        return TRUE;
    curl = http_curl_load (&message);
    if (curl != NULL)
    {
        GError *e = NULL;

        // the large bodies in the cache of the user, in files without a name
        char *dir = g_build_filename (g_get_user_cache_dir (), "bluerig", "http", (char *) NULL);

        p->worker = http_worker_new (curl, dir, HTTP_BODIES_MAX, http_requests_done, p, &e);
        g_free (dir);
        if (p->worker != NULL)
            return TRUE;
        message = g_strdup (e->message);
        g_error_free (e);
    }
    g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "unavailable: %s", message);
    g_free (message);
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

static http_session_t *
http_session_of (http_plugin_t *p, GVariant *args, GError **error)
{
    const char *token = NULL;
    http_session_t *session = NULL;

    if (args != NULL && g_variant_lookup (args, "session", "&s", &token))
        session = (http_session_t *) g_hash_table_lookup (p->sessions, token);
    if (session == NULL)
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS, "unknown_session");
    return session;
}

/* --------------------------------------------------------------------------------------------- */

static http_item_t *
http_item_of (http_plugin_t *p, GVariant *args, http_session_t **session, GError **error)
{
    const char *id = NULL;
    http_item_t *item = NULL;

    *session = http_session_of (p, args, error);
    if (*session == NULL)
        return NULL;
    if (g_variant_lookup (args, "id", "&s", &id))
        item = (http_item_t *) g_hash_table_lookup ((*session)->items, id);
    if (item == NULL)
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS, "unknown_request");
    else if (item->response != NULL)
        item->asked = TRUE;
    return item;
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_capabilities (http_plugin_t *p)
{
    GVariantDict dict;
    const http_curl_version_t *info;
    char *message = NULL;

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "protocol_version", "x", (gint64) HTTP_PROTOCOL_VERSION);
    g_variant_dict_insert_value (
        &dict, "options",
        g_variant_new_strv (http_option_keys, (gssize) G_N_ELEMENTS (http_option_keys)));

    (void) p;
    if (http_curl_load (&message) == NULL)
    {
        g_variant_dict_insert (&dict, "available", "b", FALSE);
        g_variant_dict_insert (&dict, "error", "s", message != NULL ? message : "");
        g_free (message);
        return g_variant_dict_end (&dict);
    }
    info = http_curl_version ();
    g_variant_dict_insert (&dict, "available", "b", TRUE);
    g_variant_dict_insert (&dict, "curl_version", "s", info->version);
    g_variant_dict_insert (&dict, "tls_backend", "s",
                           info->ssl_version != NULL ? info->ssl_version : "");
    g_variant_dict_insert (&dict, "async_dns", "b",
                           (info->features & HTTP_CURL_VERSION_ASYNCHDNS) != 0);
    g_variant_dict_insert (&dict, "http2", "b", (info->features & HTTP_CURL_VERSION_HTTP2) != 0);
    g_variant_dict_insert (&dict, "http3", "b", (info->features & HTTP_CURL_VERSION_HTTP3) != 0);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_open_session (http_plugin_t *p, GError **error)
{
    http_session_t *session;
    char *token;
    GVariantDict dict;

    if (g_hash_table_size (p->sessions) >= HTTP_SESSIONS_MAX)
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED,
                             "busy: too many sessions");
        return NULL;
    }
    token = http_token_new ();
    if (token == NULL)
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED,
                             "internal: no random token");
        return NULL;
    }
    session = g_new0 (http_session_t, 1);
    session->token = token;
    session->items = g_hash_table_new (g_str_hash, g_str_equal);
    g_hash_table_insert (p->sessions, session->token, session);

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "session", "s", token);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_close_session (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session = http_session_of (p, args, error);
    GHashTableIter iter;
    gpointer value;

    if (session == NULL)
        return NULL;

    g_hash_table_iter_init (&iter, session->items);
    while (g_hash_table_iter_next (&iter, NULL, &value))
    {
        http_item_t *item = (http_item_t *) value;

        g_hash_table_iter_steal (&iter);
        item->session = NULL;
        // one that runs goes when the worker gives it back
        if (item->response == NULL)
        {
            if (!item->cancelled)
                http_worker_cancel (p->worker, item->num);
            item->cancelled = TRUE;
        }
        else
            g_hash_table_remove (p->items, &item->num);
    }
    g_hash_table_remove (p->sessions, session->token);
    return http_answer_empty ();
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_start (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session = http_session_of (p, args, error);
    http_request_t *request;
    http_item_t *item;
    GVariantDict dict;

    if (session == NULL)
        return NULL;
    request = http_request_new (args, http_start_own_keys, error);
    if (request == NULL)
        return NULL;
    http_expire (p);
    if (g_hash_table_size (p->items) >= HTTP_RESULTS_MAX)
    {
        http_request_free (request);
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED,
                             "busy: too many requests and results; release some");
        return NULL;
    }
    if (!http_worker_ready (p, error))
    {
        http_request_free (request);
        return NULL;
    }
    if (request->cookies)
    {
        if (session->jar == NULL)
            session->jar = http_jar_new (http_curl_load (NULL));
        request->jar = http_jar_ref (session->jar);
    }

    item = g_new0 (http_item_t, 1);
    item->num = ++p->next;
    item->id = g_strdup_printf ("r%" G_GUINT64_FORMAT, item->num);
    item->session = session;
    g_hash_table_insert (p->items, &item->num, item);
    g_hash_table_insert (session->items, item->id, item);
    http_worker_start (p->worker, item->num, request);

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "id", "s", item->id);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_cancel (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session;
    http_item_t *item;
    GVariantDict dict;
    GError *unknown = NULL;

    item = http_item_of (p, args, &session, &unknown);
    if (session == NULL)
    {
        g_propagate_error (error, unknown);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    if (item == NULL)
    {
        g_error_free (unknown);
        g_variant_dict_insert (&dict, "accepted", "b", FALSE);
        g_variant_dict_insert (&dict, "reason", "s", "unknown_request");
    }
    else if (item->response != NULL)
    {
        g_variant_dict_insert (&dict, "accepted", "b", FALSE);
        g_variant_dict_insert (&dict, "reason", "s", "already_finished");
    }
    else
    {
        // the worker decides: the transfer may end before it sees the cancel
        if (!item->cancelled)
            http_worker_cancel (p->worker, item->num);
        item->cancelled = TRUE;
        g_variant_dict_insert (&dict, "accepted", "b", TRUE);
    }
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

/* Headers as aa{sv}: name and value */
static GVariant *
http_headers_variant (const GPtrArray *list)
{
    GVariantBuilder b;
    guint i;

    g_variant_builder_init (&b, G_VARIANT_TYPE ("aa{sv}"));
    for (i = 0; i < list->len; i++)
    {
        const http_header_t *h = (const http_header_t *) g_ptr_array_index (list, i);

        g_variant_builder_open (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "name", g_variant_new_string (h->name));
        g_variant_builder_add (&b, "{sv}", "value", g_variant_new_string (h->value));
        g_variant_builder_close (&b);
    }
    return g_variant_builder_end (&b);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_result (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session;
    http_item_t *item = http_item_of (p, args, &session, error);
    const http_response_t *r;
    GVariantDict dict;
    GVariantBuilder headers;
    guint i;

    if (item == NULL)
        return NULL;
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "id", "s", item->id);
    r = item->response;
    if (r == NULL)
    {
        g_variant_dict_insert (&dict, "state", "s", "pending");
        return g_variant_dict_end (&dict);
    }

    g_variant_dict_insert (&dict, "state", "s", http_state_name (r->state));
    g_variant_dict_insert (&dict, "status", "x", (gint64) r->status);
    g_variant_dict_insert (&dict, "http_version", "x", (gint64) r->http_version);
    g_variant_dict_insert (&dict, "body_size", "x", (gint64) r->body->size);
    if (r->url != NULL)
        g_variant_dict_insert (&dict, "url", "s", r->url);
    g_variant_dict_insert (&dict, "redirects", "x", (gint64) r->trace->len);
    g_variant_dict_insert (&dict, "total_ms", "d", r->total_ms);
    if (r->error_kind != NULL)
        g_variant_dict_insert (&dict, "error_kind", "s", r->error_kind);
    if (r->error != NULL)
        g_variant_dict_insert (&dict, "error", "s", r->error);

    g_variant_builder_init (&headers, G_VARIANT_TYPE ("aa{sv}"));
    for (i = 0; i < r->headers->len; i++)
    {
        const http_header_t *h = (const http_header_t *) g_ptr_array_index (r->headers, i);

        g_variant_builder_open (&headers, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&headers, "{sv}", "name", g_variant_new_string (h->name));
        g_variant_builder_add (&headers, "{sv}", "value", g_variant_new_string (h->value));
        g_variant_builder_close (&headers);
    }
    g_variant_dict_insert_value (&dict, "headers", g_variant_builder_end (&headers));
    g_variant_dict_insert_value (&dict, "trailers", http_headers_variant (r->trailers));
    g_variant_builder_init (&headers, G_VARIANT_TYPE ("aa{sv}"));
    for (i = 0; i < r->trace->len; i++)
    {
        const http_hop_t *hop = (const http_hop_t *) g_ptr_array_index (r->trace, i);

        g_variant_builder_open (&headers, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&headers, "{sv}", "method", g_variant_new_string (hop->method));
        g_variant_builder_add (&headers, "{sv}", "url", g_variant_new_string (hop->url));
        g_variant_builder_add (&headers, "{sv}", "status", g_variant_new_int64 (hop->status));
        g_variant_builder_close (&headers);
    }
    g_variant_dict_insert_value (&dict, "trace", g_variant_builder_end (&headers));
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_read_body (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session;
    http_item_t *item = http_item_of (p, args, &session, error);
    gint64 offset = 0, length = HTTP_READ_MAX;
    GVariantDict dict;
    const http_body_t *body;
    guint8 *buf;
    gssize got;
    gsize from, len;

    if (item == NULL)
        return NULL;
    if (item->response == NULL)
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "pending");
        return NULL;
    }
    (void) g_variant_lookup (args, "offset", "x", &offset);
    (void) g_variant_lookup (args, "length", "x", &length);
    if (offset < 0 || length < 0)
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: offset and length are not negative");
        return NULL;
    }

    body = item->response->body;
    from = MIN ((gsize) offset, body->size);
    len = MIN (MIN ((gsize) length, (gsize) HTTP_READ_MAX), body->size - from);
    buf = g_malloc (MAX (len, 1));
    got = http_body_read (body, from, buf, len, error);
    if (got < 0)
    {
        g_free (buf);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert_value (
        &dict, "data", g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, buf, (gsize) got, 1));
    g_variant_dict_insert (&dict, "eof", "b", from + (gsize) got >= body->size);
    g_free (buf);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_save_body (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session;
    http_item_t *item = http_item_of (p, args, &session, error);
    const char *target = NULL;
    gboolean overwrite = FALSE;
    GError *e = NULL;
    GVariantDict dict;

    if (item == NULL)
        return NULL;
    if (item->response == NULL)
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "pending");
        return NULL;
    }
    if (!g_variant_lookup (args, "target", "&s", &target))
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: target, the path of the file");
        return NULL;
    }
    (void) g_variant_lookup (args, "overwrite", "b", &overwrite);
    if (!http_body_save (item->response->body, target, overwrite, &e))
    {
        // "exists" for the script to ask before it overwrites
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "%s: %s",
                     e->code == HTTP_BODY_ERROR_EXISTS ? "exists" : "io", e->message);
        g_error_free (e);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "bytes", "x", (gint64) item->response->body->size);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_clear_cookies (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session = http_session_of (p, args, error);

    if (session == NULL)
        return NULL;
    // a new jar the next time; the old goes with the last request that has it
    http_jar_unref (session->jar);
    session->jar = NULL;
    return http_answer_empty ();
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_read_private (GVariant *args, GError **error)
{
    const char *path = NULL;
    GBytes *bytes;
    GError *e = NULL;
    GVariantDict dict;

    if (args == NULL || !g_variant_lookup (args, "path", "&s", &path))
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: path, the file of secrets");
        return NULL;
    }
    bytes = http_file_read_private (path, &e);
    if (bytes == NULL)
    {
        // "missing" is no error for the script: the file is optional
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "%s: %s",
                     e->code == G_FILE_ERROR_NOENT      ? "missing"
                         : e->code == G_FILE_ERROR_PERM ? "unsafe"
                                                        : "io",
                     e->message);
        g_error_free (e);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert_value (&dict, "data",
                                 g_variant_new_from_bytes (G_VARIANT_TYPE_BYTESTRING, bytes, TRUE));
    g_bytes_unref (bytes);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_write_private (GVariant *args, GError **error)
{
    const char *path = NULL;
    GVariant *data;
    GError *e = NULL;
    gboolean ok;

    data = args != NULL ? g_variant_lookup_value (args, "data", G_VARIANT_TYPE_BYTESTRING) : NULL;
    if (data == NULL)
        data = args != NULL ? g_variant_lookup_value (args, "data", G_VARIANT_TYPE_STRING) : NULL;
    if (data == NULL || !g_variant_lookup (args, "path", "&s", &path))
    {
        if (data != NULL)
            g_variant_unref (data);
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: path, the file of secrets, and data");
        return NULL;
    }
    if (g_variant_is_of_type (data, G_VARIANT_TYPE_STRING))
    {
        gsize len = 0;
        const char *text = g_variant_get_string (data, &len);

        ok = http_file_write_private (path, text, len, &e);
    }
    else
    {
        gsize len = 0;
        const void *bytes = g_variant_get_fixed_array (data, &len, 1);

        ok = http_file_write_private (path, bytes, len, &e);
    }
    g_variant_unref (data);
    if (!ok)
    {
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "%s: %s",
                     e->code == G_FILE_ERROR_PERM ? "unsafe" : "io", e->message);
        g_error_free (e);
        return NULL;
    }
    return http_answer_empty ();
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_file_info (GVariant *args, GError **error)
{
    const char *path = NULL, *root = NULL;
    gboolean inside = FALSE;
    gint64 size = 0;
    GError *e = NULL;
    GVariantDict dict;
    char *real;

    if (args == NULL || !g_variant_lookup (args, "path", "&s", &path))
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: path, and root");
        return NULL;
    }
    (void) g_variant_lookup (args, "root", "&s", &root);
    real = http_file_real (path, root, &inside, &size, &e);
    if (real == NULL)
    {
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "io: %s", e->message);
        g_error_free (e);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "real", "s", real);
    g_variant_dict_insert (&dict, "inside", "b", inside);
    g_variant_dict_insert (&dict, "size", "x", size);
    g_free (real);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

/* The SHA-256 of a file: what a script trusts is that content, not a name */
static GVariant *
http_call_file_hash (GVariant *args, GError **error)
{
    const char *path = NULL;
    GError *e = NULL;
    GVariantDict dict;
    GVariant *data;
    char *hex;

    // bytes the script has read: the hash is of what it runs, not of the file a moment later
    data = args != NULL ? g_variant_lookup_value (args, "data", NULL) : NULL;
    if (data != NULL)
    {
        gsize len = 0;
        const char *bytes = NULL;

        if (g_variant_is_of_type (data, G_VARIANT_TYPE_STRING))
            bytes = g_variant_get_string (data, &len);
        else if (g_variant_is_of_type (data, G_VARIANT_TYPE_BYTESTRING))
            bytes = g_variant_get_fixed_array (data, &len, 1);
        hex = bytes != NULL
            ? g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) bytes, len)
            : NULL;
        g_variant_unref (data);
        if (hex == NULL)
        {
            g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                                 "invalid_request: data, a string");
            return NULL;
        }
        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (&dict, "sha256", "s", hex);
        g_free (hex);
        return g_variant_dict_end (&dict);
    }
    if (args == NULL || !g_variant_lookup (args, "path", "&s", &path))
    {
        g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_ARGS,
                             "invalid_request: path, the file");
        return NULL;
    }
    hex = http_file_sha256 (path, &e);
    if (hex == NULL)
    {
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED, "%s: %s",
                     e->code == G_FILE_ERROR_NOENT ? "missing" : "io", e->message);
        g_error_free (e);
        return NULL;
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "sha256", "s", hex);
    g_free (hex);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call_release (http_plugin_t *p, GVariant *args, GError **error)
{
    http_session_t *session;
    http_item_t *item;
    GError *unknown = NULL;
    GVariantDict dict;

    item = http_item_of (p, args, &session, &unknown);
    if (session == NULL)
    {
        g_propagate_error (error, unknown);
        return NULL;
    }
    g_clear_error (&unknown);
    g_variant_dict_init (&dict, NULL);
    // a second release finds nothing, and that is fine
    if (item != NULL && item->response == NULL)
    {
        g_variant_dict_insert (&dict, "released", "b", FALSE);
        g_variant_dict_insert (&dict, "reason", "s", "pending");
    }
    else
    {
        if (item != NULL)
            g_hash_table_remove (p->items, &item->num);
        g_variant_dict_insert (&dict, "released", "b", TRUE);
    }
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
http_call (void *data, const char *method, GVariant *args, GError **error)
{
    http_plugin_t *p = (http_plugin_t *) data;

    if (strcmp (method, "capabilities") == 0)
        return http_call_capabilities (p);
    if (strcmp (method, "open_session") == 0)
        return http_call_open_session (p, error);
    if (strcmp (method, "close_session") == 0)
        return http_call_close_session (p, args, error);
    if (strcmp (method, "start") == 0)
        return http_call_start (p, args, error);
    if (strcmp (method, "cancel") == 0)
        return http_call_cancel (p, args, error);
    if (strcmp (method, "result") == 0)
        return http_call_result (p, args, error);
    if (strcmp (method, "read_body") == 0)
        return http_call_read_body (p, args, error);
    if (strcmp (method, "clear_cookies") == 0)
        return http_call_clear_cookies (p, args, error);
    if (strcmp (method, "read_private") == 0)
        return http_call_read_private (args, error);
    if (strcmp (method, "write_private") == 0)
        return http_call_write_private (args, error);
    if (strcmp (method, "file_info") == 0)
        return http_call_file_info (args, error);
    if (strcmp (method, "file_hash") == 0)
        return http_call_file_hash (args, error);
    if (strcmp (method, "save_body") == 0)
        return http_call_save_body (p, args, error);
    if (strcmp (method, "release") == 0)
        return http_call_release (p, args, error);

    g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_METHOD, "http has no method %s", method);
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void *
http_plugin_open (mc_editor_host_t *host, void *editor_dialog)
{
    http_plugin_t *p;
    GError *error = NULL;

    (void) editor_dialog;

    if (host->service_register == NULL || host->service_emit == NULL)
        return NULL;

    p = g_new0 (http_plugin_t, 1);
    p->host = host;
    p->sessions = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, http_session_free);
    p->items = g_hash_table_new_full (g_int64_hash, g_int64_equal, NULL, http_item_free);

    if (!host->service_register (host, HTTP_SERVICE, http_call, p, &error))
    {
        fprintf (stderr, "http: %s\n", error->message);
        g_error_free (error);
        g_hash_table_destroy (p->items);
        g_hash_table_destroy (p->sessions);
        g_free (p);
        return NULL;
    }
    return p;
}

/* --------------------------------------------------------------------------------------------- */

static void
http_plugin_close (void *plugin_data)
{
    http_plugin_t *p = (http_plugin_t *) plugin_data;

    p->host->service_unregister (p->host, HTTP_SERVICE);
    g_hash_table_destroy (p->items);
    g_hash_table_destroy (p->sessions);
    // what the thread gives back is dropped, not told
    http_worker_free (p->worker);
    g_free (p);
}

/* --------------------------------------------------------------------------------------------- */

static const mc_editor_plugin_t http_plugin = {
    .api_version = MC_EDITOR_PLUGIN_API_VERSION,
    .name = "http",
    .display_name = N_ ("HTTP"),
    .flags = MC_EPF_NONE,
    .open = http_plugin_open,
    .close = http_plugin_close,
    .summary = N_ ("Sends requests of HTTP for scripts, without holding the editor"),
};

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* The entry of the module, which the editor calls when it loads it */
const mc_editor_plugin_t *
mc_editor_plugin_register (void)
{
    return &http_plugin;
}

/* --------------------------------------------------------------------------------------------- */
