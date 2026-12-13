/*
   The REST client of the editor: the plugin.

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
 *  \brief Source: the plugin of the REST client
 *
 *  A module the editor loads from its directory of plugins.  It makes the windows of the REST
 *  client: the request where the windows of the files are (rest-window.c) and the collections
 *  in the column at the right (a tree).  The response is the script's, in windows of the
 *  viewer in the row at the bottom.
 *  The menu Window opens them, brings them to the front, or closes them; bluerig -R opens them
 *  when it starts.  What a request is, how it is sent and where it is kept is the script rest's:
 *  the plugin shows what the script gives it and tells the script what the user does.
 *
 *  The service "rest-ui", a{sv}:
 *
 *    open          make the windows, or show them; the script hears "open" with the directory
 *    set_tree      rows, a list of { id, parent, label, method }; title
 *    set_request   the request, as rest_window_set_request () takes it; params, headers and form
 *                  lists of { on, name, value }; unsaved: its file has it otherwise
 *    leave         -> answer: another request is about to be shown.  "clean", nothing to save; else
 *                  the user is asked: "save", to be done by the script, "discard", "cancel"
 *    modified      -> modified: whether the request has changes not in its file
 *    get_request   -> the request of the window, its pairs a(bss)
 *    set_body      window, name, text: the window of the viewer of the body of the response,
 *                  and the body; F4 there opens the text in a file of that name in the editor
 *    busy          busy: a request sent, its response not come yet (TRUE), or come (FALSE); Send
 *                  is blocked meanwhile and a wheel turns on the frame of the request
 *    focused       -> focused: whether a window of the client has the focus
 *    copy          text: into the clipboard
 *    clipboard     -> text of the clipboard, empty when it is none or not UTF-8
 *    show_file     path, line: a line of a file in its window
 *
 *  Signal "event", what and the rest by what: open (dir), close, send (request), save
 *  (request), env, tree (id), new (id), delete (id), file (id), curl (text: a command of curl
 *  pasted in the URL).
 *
 *  F4 in a field of several lines of the request puts its text in a file of a directory of its
 *  own and opens that file in the editor: the field is read only while the file is open, and
 *  takes the text again each time the file is saved.
 */

#include <config.h>

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include <glib/gstdio.h>  // g_mkdir ()

#include "lib/global.h"
#include "lib/event.h"
#include "lib/skin.h"
#include "lib/strutil.h"
#include "lib/tty/tty.h"
#include "lib/tty/key.h"  // add_select_channel ()
#include "lib/widget.h"
#include "lib/editor-plugin.h"
#include "lib/plugin-service.h"
#include "lib/mctree/mctree-model.h"
#include "lib/mctree/mctree-view.h"

#include "src/editor/editwidget.h"
#include "src/editor/edittree.h"

#include "rest-window.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

#define REST_SERVICE "rest-ui"

/* The width of the column of the collections, percent of the screen */
#define REST_TREE_SIZE 25

/*** file scope type declarations ****************************************************************/

/* A row of the collections: a file, a folder or a request (it has a method) */
typedef struct
{
    char *id;
    char *method;
} rest_node_t;

/* A field in the editor: its file, the field */
typedef struct
{
    char *path;
    int area;  // index of the field in the window of the request; -1: a text to be read
    gboolean attached;
} rest_edit_t;

typedef struct
{
    mc_editor_host_t *host;
    rest_window_t *request;  // NULL when it is not open
    edit_tree_t *tree;
    mctree_model_t *model;  // of the collections, the plugin's
    char *tree_title;
    GVariant *pending;  // a request given before the window is there
    char *tmp_dir;      // of the files of the fields in the editor, made the first time
    GPtrArray *edits;   // rest_edit_t
    // the body of the response, F4 in its window of the viewer; compared, never used
    const void *body_window;
    char *body_name;
    char *body_text;
    guint body_seq;  // of the response of body_text: its file in the editor is its own
    guint edit_seq;
    // the wheel of a request that goes: a thread writes a tick to a pipe the loop of the editor
    // reads
    GThread *ticker;
    gint ticker_stop;
    int tick_pipe[2];
    char *shown_id;  // of the request in the window of the request: the cursor of the tree on it
} rest_t;

/*** forward declarations (file scope functions) *************************************************/

const mc_editor_plugin_t *mc_editor_plugin_register (void);
static void rest_tree_follow (rest_t *r);

/*** file scope variables ************************************************************************/

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* What changed from a signal of another plugin, not from a key: on the screen now, not at the
   next key */
static void
rest_redraw (rest_t *r)
{
    if (r->host->redraw != NULL)
        r->host->redraw (r->host);
    tty_refresh ();
}

/* --------------------------------------------------------------------------------------------- */

/* A tick: the wheel a step on */
static int
rest_tick_ready (int fd, void *data)
{
    rest_t *r = (rest_t *) data;
    char buf[64];

    while (read (fd, buf, sizeof (buf)) > 0)
        ;
    if (r->request != NULL && r->request->busy)
    {
        rest_window_tick (r->request);
        tty_refresh ();
    }
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

/* An eighth of a second, written to the pipe; a full pipe has a tick waiting already */
static gpointer
rest_ticker (gpointer data)
{
    rest_t *r = (rest_t *) data;

    while (g_atomic_int_get (&r->ticker_stop) == 0)
    {
        ssize_t written;

        g_usleep (G_USEC_PER_SEC / 8);
        written = write (r->tick_pipe[1], "t", 1);
        (void) written;
    }
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_ticker_start (rest_t *r)
{
    int i;

    if (r->ticker != NULL || pipe (r->tick_pipe) != 0)
        return;
    for (i = 0; i < 2; i++)
    {
        (void) fcntl (r->tick_pipe[i], F_SETFL, fcntl (r->tick_pipe[i], F_GETFL) | O_NONBLOCK);
        (void) fcntl (r->tick_pipe[i], F_SETFD, FD_CLOEXEC);
    }
    add_select_channel (r->tick_pipe[0], rest_tick_ready, r);
    g_atomic_int_set (&r->ticker_stop, 0);
    r->ticker = g_thread_new ("rest-ticker", rest_ticker, r);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_ticker_stop (rest_t *r)
{
    int i;

    if (r->ticker == NULL)
        return;
    g_atomic_int_set (&r->ticker_stop, 1);
    g_thread_join (r->ticker);
    r->ticker = NULL;
    delete_select_channel (r->tick_pipe[0]);
    for (i = 0; i < 2; i++)
    {
        close (r->tick_pipe[i]);
        r->tick_pipe[i] = -1;
    }
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_answer_empty (void)
{
    return g_variant_new_array (G_VARIANT_TYPE ("{sv}"), NULL, 0);
}

/* --------------------------------------------------------------------------------------------- */

/* Tell the script: "event", what, an id, a request */
static void
rest_emit (rest_t *r, const char *what, const char *id, GVariant *request)
{
    GVariantDict dict;

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "what", "s", what);
    if (id != NULL)
        g_variant_dict_insert (&dict, "id", "s", id);
    if (request != NULL)
        g_variant_dict_insert_value (&dict, "request", request);
    r->host->service_emit (r->host, REST_SERVICE, "event", g_variant_dict_end (&dict));
}

/* --------------------------------------------------------------------------------------------- */

static char *
rest_dup_string (GVariant *dict, const char *key)
{
    const char *s = NULL;

    return g_variant_lookup (dict, key, "&s", &s) ? g_strdup (s) : NULL;
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_unbox (GVariant *v)
{
    return g_variant_is_of_type (v, G_VARIANT_TYPE_VARIANT) ? g_variant_get_variant (v)
                                                            : g_variant_ref (v);
}

/* --------------------------------------------------------------------------------------------- */

/* A pair as Lua gives it: { on, name, value }, or a list { on, name, value } */
static void
rest_add_pair (GVariantBuilder *b, GVariant *item)
{
    gboolean on = TRUE;
    const char *name = NULL, *value = NULL;

    if (g_variant_is_of_type (item, G_VARIANT_TYPE_VARDICT))
    {
        (void) g_variant_lookup (item, "on", "b", &on);
        (void) g_variant_lookup (item, "name", "&s", &name);
        (void) g_variant_lookup (item, "value", "&s", &value);
    }
    else if (g_variant_is_of_type (item, G_VARIANT_TYPE ("(bss)")))
        g_variant_get (item, "(b&s&s)", &on, &name, &value);
    else if (g_variant_is_container (item) && g_variant_n_children (item) >= 3)
    {
        GVariant *v[3];
        int i;

        for (i = 0; i < 3; i++)
        {
            GVariant *c = g_variant_get_child_value (item, (gsize) i);

            v[i] = rest_unbox (c);
            g_variant_unref (c);
        }
        if (g_variant_is_of_type (v[0], G_VARIANT_TYPE_BOOLEAN))
            on = g_variant_get_boolean (v[0]);
        if (g_variant_is_of_type (v[1], G_VARIANT_TYPE_STRING))
            name = g_variant_get_string (v[1], NULL);
        if (g_variant_is_of_type (v[2], G_VARIANT_TYPE_STRING))
            value = g_variant_get_string (v[2], NULL);
        g_variant_builder_add (b, "(bss)", on, name != NULL ? name : "",
                               value != NULL ? value : "");
        for (i = 0; i < 3; i++)
            g_variant_unref (v[i]);
        return;
    }
    if (name != NULL)
        g_variant_builder_add (b, "(bss)", on, name, value != NULL ? value : "");
}

/* --------------------------------------------------------------------------------------------- */

/* A list of pairs as the window takes it, a(bss), from what the script gives */
static GVariant *
rest_pairs_variant (GVariant *list)
{
    GVariantBuilder b;
    GVariantIter iter;
    GVariant *item;

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a(bss)"));
    // an empty table of Lua comes as a{sv}
    if (list != NULL && g_variant_is_container (list)
        && !g_variant_is_of_type (list, G_VARIANT_TYPE_VARDICT))
    {
        g_variant_iter_init (&iter, list);
        while ((item = g_variant_iter_next_value (&iter)) != NULL)
        {
            GVariant *d = rest_unbox (item);

            rest_add_pair (&b, d);
            g_variant_unref (d);
            g_variant_unref (item);
        }
    }
    return g_variant_builder_end (&b);
}

/* --------------------------------------------------------------------------------------------- */

/* The request as the script gives it, its pairs as the window takes them */
static GVariant *
rest_request_variant (GVariant *args)
{
    GVariantDict dict;
    GVariantIter iter;
    const char *key;
    GVariant *value;

    g_variant_dict_init (&dict, NULL);
    g_variant_iter_init (&iter, args);
    while (g_variant_iter_next (&iter, "{&sv}", &key, &value))
    {
        if (strcmp (key, "params") == 0 || strcmp (key, "headers") == 0
            || strcmp (key, "form") == 0)
            g_variant_dict_insert_value (&dict, key, rest_pairs_variant (value));
        else
            g_variant_dict_insert_value (&dict, key, value);
        g_variant_unref (value);
    }
    return g_variant_ref_sink (g_variant_dict_end (&dict));
}

/* --------------------------------------------------------------------------------------------- */

static int
rest_method_color (const char *method)
{
    const char *fg = "white";

    if (method == NULL)
        return EDITOR_NORMAL_COLOR;
    if (strcmp (method, "GET") == 0)
        fg = "brightgreen";
    else if (strcmp (method, "POST") == 0)
        fg = "yellow";
    else if (strcmp (method, "PUT") == 0)
        fg = "brightcyan";
    else if (strcmp (method, "PATCH") == 0)
        fg = "brightmagenta";
    else if (strcmp (method, "DELETE") == 0)
        fg = "brightred";
    return mc_skin_color_on ("editor", "_default_", fg);
}

/* --------------------------------------------------------------------------------------------- */
/* The fields in the editor */
/* --------------------------------------------------------------------------------------------- */

static void
rest_edit_free (gpointer data)
{
    rest_edit_t *e = (rest_edit_t *) data;

    (void) unlink (e->path);
    {
        char *dir = g_path_get_dirname (e->path);

        (void) rmdir (dir);
        g_free (dir);
    }
    g_free (e->path);
    g_free (e);
}

/* --------------------------------------------------------------------------------------------- */

static rest_edit_t *
rest_edit_find (const rest_t *r, const char *path, guint *index)
{
    char *canon;
    rest_edit_t *found = NULL;
    guint i;

    if (path == NULL)
        return NULL;
    canon = g_canonicalize_filename (path, NULL);
    for (i = 0; found == NULL && i < r->edits->len; i++)
    {
        rest_edit_t *e = (rest_edit_t *) g_ptr_array_index (r->edits, i);

        if (strcmp (e->path, canon) == 0)
        {
            found = e;
            if (index != NULL)
                *index = i;
        }
    }
    g_free (canon);
    return found;
}

/* --------------------------------------------------------------------------------------------- */

/* A text in a file of the directory of the plugin, opened in the editor */
static void
rest_edit_open (rest_t *r, int area, const char *name, const char *text)
{
    rest_edit_t *e;
    char *path;
    GError *error = NULL;

    if (r->tmp_dir == NULL)
        r->tmp_dir = g_dir_make_tmp ("bluerig-rest-XXXXXX", &error);
    if (r->tmp_dir == NULL)
    {
        r->host->message (r->host, D_ERROR, _ ("REST client"), error->message);
        g_error_free (error);
        return;
    }
    if (area >= 0)
    {
        char *dir;
        guint i;

        for (i = 0; i < r->edits->len; i++)
        {
            e = g_ptr_array_index (r->edits, i);
            if (e->attached && e->area == area)
            {
                (void) r->host->open_file (r->host, e->path);
                return;
            }
        }
        dir = g_strdup_printf ("%s/field-%u", r->tmp_dir, ++r->edit_seq);
        (void) g_mkdir (dir, 0700);
        path = g_build_filename (dir, name, (char *) NULL);
        g_free (dir);
    }
    else
    {
        /* a response in a directory of its own: the window of the one before, open in the
           editor, keeps it, the editor would not read its file again */
        char *dir = g_strdup_printf ("%s/%u", r->tmp_dir, r->body_seq);

        (void) g_mkdir (dir, 0700);
        path = g_build_filename (dir, name, (char *) NULL);
        g_free (dir);
    }
    e = rest_edit_find (r, path, NULL);
    // open already: its window to the front, the text there kept
    if (e == NULL || area < 0)
    {
        if (!g_file_set_contents (path, text != NULL ? text : "", -1, &error))
        {
            r->host->message (r->host, D_ERROR, _ ("REST client"), error->message);
            g_error_free (error);
            if (area >= 0)
            {
                char *dir = g_path_get_dirname (path);

                (void) rmdir (dir);
                g_free (dir);
            }
            g_free (path);
            return;
        }
        if (e == NULL)
        {
            e = g_new0 (rest_edit_t, 1);
            e->path = g_strdup (path);
            e->area = area;
            e->attached = area >= 0;
            g_ptr_array_add (r->edits, e);
        }
    }
    if (area >= 0 && r->request != NULL)
        rest_window_lock_area (r->request, area, TRUE);
    if (!r->host->open_file (r->host, path) && area >= 0)
    {
        if (r->request != NULL)
            rest_window_lock_area (r->request, area, FALSE);
        g_ptr_array_remove (r->edits, e);
    }
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */

/* The file of a field saved in the editor: the field takes its text */
static void
rest_edit_saved (rest_t *r, const char *path)
{
    rest_edit_t *e = rest_edit_find (r, path, NULL);
    WTextArea *area;
    char *text = NULL;

    if (e == NULL || !e->attached || r->request == NULL)
        return;
    area = rest_window_area (r->request, e->area);
    if (area == NULL || !g_file_get_contents (e->path, &text, NULL, NULL))
        return;
    textarea_set_text (area, text);
    g_free (text);
    widget_draw (WIDGET (area));
    rest_window_update_modified (r->request);
}

/* --------------------------------------------------------------------------------------------- */
/* The windows */
/* --------------------------------------------------------------------------------------------- */

static void
rest_request_event (rest_window_t *rw, rest_event_t event, WTextArea *area, void *data)
{
    rest_t *r = (rest_t *) data;

    switch (event)
    {
    case REST_EVENT_SEND:
        rest_emit (r, "send", rw->id, rest_window_get_request (rw));
        break;
    case REST_EVENT_SAVE:
        rest_emit (r, "save", rw->id, rest_window_get_request (rw));
        break;
    case REST_EVENT_ENV:
        rest_emit (r, "env", NULL, NULL);
        break;
    case REST_EVENT_CURL:
    {
        GVariantDict dict;

        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (&dict, "what", "s", "curl");
        g_variant_dict_insert (&dict, "text", "s", rw->pasted);
        r->host->service_emit (r->host, REST_SERVICE, "event", g_variant_dict_end (&dict));
        break;
    }
    case REST_EVENT_EDIT:
    {
        const int i = rest_window_area_index (rw, area);

        if (i >= 0)
        {
            char *text = textarea_get_text (area);

            rest_edit_open (r, i, rest_window_area_file (rw, i), text);
            g_free (text);
        }
        break;
    }
    default:
        break;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* What to do with the changes of the request in the window: "clean" when it has none, else "save",
   "discard" or "cancel", as the user says */
static const char *
rest_ask_unsaved (rest_window_t *rw)
{
    char *text;
    int answer;

    if (rw == NULL || !rest_window_modified (rw))
        return "clean";
    text = g_strdup_printf (_ ("The request \"%s\" was changed.\nSave it?"),
                            rw->title != NULL ? rw->title : _ ("REST request"));
    answer =
        query_dialog (_ ("REST client"), text, D_NORMAL, 3, _ ("&Yes"), _ ("&No"), _ ("&Cancel"));
    g_free (text);
    return answer == 0 ? "save" : answer == 1 ? "discard" : "cancel";
}

/* --------------------------------------------------------------------------------------------- */

/* Whether the window of the request may go: its changes saved, or not wanted */
static gboolean
rest_request_leave (rest_window_t *rw, void *data)
{
    const char *answer = rest_ask_unsaved (rw);

    if (strcmp (answer, "save") != 0)
        return strcmp (answer, "cancel") != 0;
    // the script saves it, and shows it saved
    rest_emit ((rest_t *) data, "save", rw->id, rest_window_get_request (rw));
    return !rest_window_modified (rw);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_request_destroyed (rest_window_t *rw, void *data)
{
    rest_t *r = (rest_t *) data;

    if (r->request == rw)
    {
        guint i;

        for (i = 0; i < r->edits->len; i++)
        {
            rest_edit_t *e = g_ptr_array_index (r->edits, i);

            e->attached = FALSE;
        }
        r->request = NULL;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_node_free (gpointer data)
{
    rest_node_t *n = (rest_node_t *) data;

    g_free (n->id);
    g_free (n->method);
    g_free (n);
}

/* --------------------------------------------------------------------------------------------- */

/* A request: its method, then its name */
static void
rest_tree_row (edit_tree_t *tree, const mctree_node_t *node, GString *name, GString *info)
{
    const rest_node_t *n = (const rest_node_t *) node->data;

    (void) tree;
    (void) info;
    if (n != NULL && n->method != NULL)
        g_string_append_printf (name, "%-6s %s", n->method, node->key);
    else
        g_string_append (name, node->key);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_tree_colors (edit_tree_t *tree, const mctree_node_t *node, int *name, int *info)
{
    const rest_node_t *n = (const rest_node_t *) node->data;

    (void) tree;
    (void) info;
    if (n != NULL && n->method != NULL)
        *name = rest_method_color (n->method);
}

/* --------------------------------------------------------------------------------------------- */

/* Enter on a request: the script shows it in the window of the request */
static gboolean
rest_tree_activate (edit_tree_t *tree, mctree_node_t *node)
{
    rest_t *r = (rest_t *) tree->data;
    const rest_node_t *n = (const rest_node_t *) node->data;

    if (n == NULL || n->method == NULL)
        return FALSE;  // a file or a folder opens and closes
    rest_emit (r, "tree", n->id, NULL);
    if (r->request != NULL)
        r->host->window_show (r->host, r->request);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
rest_tree_key (edit_tree_t *tree, mctree_node_t *node, int key)
{
    rest_t *r = (rest_t *) tree->data;
    const rest_node_t *n = node != NULL ? (const rest_node_t *) node->data : NULL;

    switch (key)
    {
    case KEY_F (1):
        rest_help ();
        return TRUE;
    case KEY_F (3):
    case KEY_IC:
        rest_emit (r, "new", n != NULL ? n->id : "", NULL);
        return TRUE;
    case KEY_F (4):
        if (n != NULL)
            rest_emit (r, "file", n->id, NULL);
        return TRUE;
    case KEY_F (6):
        rest_emit (r, "env", NULL, NULL);
        return TRUE;
    case KEY_F (8):
    case KEY_DC:
        if (n != NULL && n->method != NULL)
            rest_emit (r, "delete", n->id, NULL);
        return TRUE;
    default:
        return FALSE;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_tree_buttonbar (edit_tree_t *tree, WButtonBar *bb)
{
    (void) tree;
    buttonbar_set_label (bb, 3, _ ("New"), NULL, NULL);
    buttonbar_set_label (bb, 4, _ ("Edit"), NULL, NULL);
    buttonbar_set_label (bb, 6, _ ("Env"), NULL, NULL);
    buttonbar_set_label (bb, 8, _ ("Delete"), NULL, NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* The request in the window of the request is marked by a dot, wherever the cursor of the tree
   is: not by ">", which is the mark of a node that opens */
static const char *
rest_tree_leaf_mark (edit_tree_t *tree, const mctree_node_t *node)
{
    const rest_t *r = (const rest_t *) tree->data;
    const rest_node_t *n = (const rest_node_t *) node->data;

    if (n == NULL || r->shown_id == NULL || strcmp (n->id, r->shown_id) != 0)
        return NULL;
    // the bullet, U+2022, in a terminal of UTF-8
    return str_isutf8 (str_detect_termencoding ()) ? "\xe2\x80\xa2 " : "* ";
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_tree_closed (edit_tree_t *tree)
{
    rest_t *r = (rest_t *) tree->data;

    r->tree = NULL;
}

/* --------------------------------------------------------------------------------------------- */

static const edit_tree_ops_t rest_tree_ops = {
    .row = rest_tree_row,
    .leaf_mark = rest_tree_leaf_mark,
    .colors = rest_tree_colors,
    .activate = rest_tree_activate,
    .key = rest_tree_key,
    .buttonbar = rest_tree_buttonbar,
    .closed = rest_tree_closed,
};

/* --------------------------------------------------------------------------------------------- */

/* The directory of the requests: that of bluerig -R, else the current one */
static char *
rest_dir (const rest_t *r)
{
    const char *dir =
        r->host->startup_option != NULL ? r->host->startup_option (r->host, "rest") : NULL;

    return dir != NULL ? g_strdup (dir) : g_get_current_dir ();
}

/* --------------------------------------------------------------------------------------------- */

/* The windows, made the first time: the request where the files are, the collections at the
   right; the script told */
static void
rest_open (rest_t *r)
{
    mc_editor_host_t *host = r->host;
    gboolean made = FALSE;
    WRect area;

    host->window_area (host, &area);
    if (r->request == NULL)
    {
        r->request = rest_window_new (&area);
        r->request->event = rest_request_event;
        r->request->leave = rest_request_leave;
        r->request->destroyed = rest_request_destroyed;
        r->request->data = r;
        host->window_add (host, r->request);
        if (r->pending != NULL)
        {
            rest_window_set_request (r->request, r->pending);
            g_variant_unref (r->pending);
            r->pending = NULL;
        }
        made = TRUE;
    }
    if (r->tree == NULL && host->window_dock_right != NULL)
    {
        r->tree = edit_tree_new (r->tree_title != NULL ? r->tree_title : _ ("Collections"),
                                 &rest_tree_ops, r);
        // the request in the window of the request is seen in the tree, the tree with the
        // focus or not
        r->tree->show_unfocused_cursor = TRUE;
        if (r->model != NULL)
            mctree_view_set_model (r->tree->view, r->model);
        rest_tree_follow (r);
        host->window_add (host, r->tree);
        host->window_dock_right (host, r->tree,
                                 CLAMP (area.cols * REST_TREE_SIZE / 100, 24, area.cols / 2));
    }
    host->window_show (host, r->request);
    // the URL first, once the window is on the screen and its group can give the focus
    if (made)
        widget_select (WIDGET (r->request->url));
    if (made)
    {
        char *dir = rest_dir (r);
        GVariantDict dict;

        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (&dict, "what", "s", "open");
        g_variant_dict_insert (&dict, "dir", "s", dir);
        host->service_emit (host, REST_SERVICE, "event", g_variant_dict_end (&dict));
        g_free (dir);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_close (rest_t *r)
{
    mc_editor_host_t *host = r->host;

    if (r->request != NULL)
    {
        if (!rest_request_leave (r->request, r))
            return;
        r->request->leave = NULL;  // asked already
    }
    // the windows of the response are the script's
    rest_emit (r, "close", NULL, NULL);
    if (r->tree != NULL)
        (void) host->window_close (host, r->tree);
    if (r->request != NULL)
        (void) host->window_close (host, r->request);
}

/* --------------------------------------------------------------------------------------------- */

static mc_ep_window_state_t
rest_request_state (void *data)
{
    rest_t *r = (rest_t *) data;

    if (r->request == NULL)
        return MC_EP_WINDOW_CLOSED;
    return r->host->window_current (r->host) == (void *) r->request ? MC_EP_WINDOW_FOCUSED
                                                                    : MC_EP_WINDOW_OPEN;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_request_show (void *data)
{
    rest_open ((rest_t *) data);
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_request_close (void *data)
{
    rest_close ((rest_t *) data);
}

/* --------------------------------------------------------------------------------------------- */

static void *
rest_request_window (void *data)
{
    return ((rest_t *) data)->request;
}

/* --------------------------------------------------------------------------------------------- */

static const mc_ep_window_kind_t rest_request_kind = {
    .name = "rest.request",
    .label = N_ ("R&EST request"),
    .state = rest_request_state,
    .show = rest_request_show,
    .close = rest_request_close,
    .window = rest_request_window,
};

/* --------------------------------------------------------------------------------------------- */
/* The service */
/* --------------------------------------------------------------------------------------------- */

/* The cursor of the collections on the request shown, the tree with the focus or not, and the
   mark of the request shown moved there; a new request has none */
static void
rest_tree_follow (rest_t *r)
{
    guint i;

    if (r->tree == NULL || r->model == NULL)
        return;
    for (i = 0; r->shown_id != NULL && i < r->model->nodes->len; i++)
    {
        mctree_node_t *n = g_ptr_array_index (r->model->nodes, i);

        if (n->data != NULL && strcmp (((const rest_node_t *) n->data)->id, r->shown_id) == 0)
        {
            mctree_view_goto_node (r->tree->view, n);
            break;
        }
    }
    if (widget_get_state (WIDGET (r->tree), WST_VISIBLE))
        widget_draw (WIDGET (r->tree));
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_set_request (rest_t *r, GVariant *args)
{
    GVariant *request = rest_request_variant (args);
    char *id = rest_dup_string (request, "id");

    // The displayed fields are replaced. Existing editor windows keep their own text.
    {
        guint i;

        for (i = 0; i < r->edits->len; i++)
        {
            rest_edit_t *e = g_ptr_array_index (r->edits, i);

            if (e->attached)
            {
                if (r->request != NULL)
                    rest_window_lock_area (r->request, e->area, FALSE);
                e->attached = FALSE;
            }
        }
    }
    g_free (r->shown_id);
    r->shown_id = id;
    rest_tree_follow (r);

    if (r->request != NULL)
    {
        rest_window_set_request (r->request, request);
        g_variant_unref (request);
    }
    else
    {
        if (r->pending != NULL)
            g_variant_unref (r->pending);
        r->pending = request;
    }
    return rest_answer_empty ();
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_get_request (rest_t *r)
{
    GVariantDict dict;

    if (r->request != NULL)
        return rest_window_get_request (r->request);
    g_variant_dict_init (&dict, NULL);
    return g_variant_dict_end (&dict);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_set_tree (rest_t *r, GVariant *args)
{
    GVariant *rows = g_variant_lookup_value (args, "rows", NULL);
    GHashTable *by_id = g_hash_table_new (g_str_hash, g_str_equal);
    GHashTable *open = NULL;
    GVariantIter iter;
    GVariant *item;
    char *title = rest_dup_string (args, "title");

    // what was open stays open
    if (r->model != NULL)
    {
        guint i;

        open = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
        for (i = 0; i < r->model->nodes->len; i++)
        {
            const mctree_node_t *n = g_ptr_array_index (r->model->nodes, i);

            if (n->expanded && n->data != NULL)
                g_hash_table_add (open, g_strdup (((const rest_node_t *) n->data)->id));
        }
    }
    if (r->tree != NULL)
        mctree_view_set_model (r->tree->view, NULL);
    if (r->model != NULL)
        mctree_model_free (r->model);
    r->model = mctree_model_new (G_MAXSIZE);
    (void) mctree_model_add_node (r->model, NULL, MCTREE_NODE_ROOT, "", NULL);

    if (rows != NULL && g_variant_is_container (rows)
        && !g_variant_is_of_type (rows, G_VARIANT_TYPE_VARDICT))
    {
        g_variant_iter_init (&iter, rows);
        while ((item = g_variant_iter_next_value (&iter)) != NULL)
        {
            GVariant *d = rest_unbox (item);
            char *id = NULL, *parent = NULL, *label = NULL, *method = NULL;

            if (g_variant_is_of_type (d, G_VARIANT_TYPE_VARDICT))
            {
                id = rest_dup_string (d, "id");
                parent = rest_dup_string (d, "parent");
                label = rest_dup_string (d, "label");
                method = rest_dup_string (d, "method");
            }
            if (id != NULL && label != NULL)
            {
                mctree_node_t *p =
                    parent != NULL && *parent != '\0' ? g_hash_table_lookup (by_id, parent) : NULL;
                mctree_node_t *node = mctree_model_add_node (
                    r->model, p != NULL ? p : r->model->root,
                    method != NULL && *method != '\0' ? MCTREE_NODE_SCALAR : MCTREE_NODE_OBJECT,
                    label, NULL);
                rest_node_t *n = g_new0 (rest_node_t, 1);

                n->id = g_strdup (id);
                n->method = method != NULL && *method != '\0' ? g_strdup (method) : NULL;
                mctree_node_set_data (node, n, rest_node_free);
                node->expanded = open == NULL || g_hash_table_contains (open, id);
                g_hash_table_insert (by_id, n->id, node);
            }
            g_free (id);
            g_free (parent);
            g_free (label);
            g_free (method);
            g_variant_unref (d);
            g_variant_unref (item);
        }
    }
    if (rows != NULL)
        g_variant_unref (rows);
    g_hash_table_destroy (by_id);
    if (open != NULL)
        g_hash_table_destroy (open);
    r->model->root->expanded = TRUE;

    if (title != NULL)
    {
        g_free (r->tree_title);
        r->tree_title = title;
    }
    if (r->tree != NULL)
    {
        mctree_view_set_model (r->tree->view, r->model);
        if (r->tree_title != NULL)
            edit_tree_set_title (r->tree, r->tree_title);
        edit_tree_rebuild (r->tree);
        rest_tree_follow (r);
    }
    return rest_answer_empty ();
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
rest_call (void *data, const char *method, GVariant *args, GError **error)
{
    rest_t *r = (rest_t *) data;

    if (strcmp (method, "open") == 0)
    {
        rest_open (r);
        return rest_answer_empty ();
    }
    if (args != NULL && strcmp (method, "busy") == 0)
    {
        gboolean busy = FALSE;

        (void) g_variant_lookup (args, "busy", "b", &busy);
        if (r->request != NULL)
            rest_window_set_busy (r->request, busy);
        if (busy)
            rest_ticker_start (r);
        else
            rest_ticker_stop (r);
        rest_redraw (r);
        return rest_answer_empty ();
    }
    if (strcmp (method, "focused") == 0)
    {
        void *window = r->host->window_current (r->host);
        GVariantDict dict;

        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (
            &dict, "focused", "b",
            window != NULL && (window == (void *) r->request || window == (void *) r->tree));
        return g_variant_dict_end (&dict);
    }
    if (args != NULL && strcmp (method, "copy") == 0)
    {
        char *text = rest_dup_string (args, "text");
        ev_clipboard_private_text_to_file_t event_data = { text, FALSE };

        if (text != NULL)
            mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_private_text_to_file", &event_data);
        g_free (text);
        if (!event_data.ret)
        {
            g_set_error_literal (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_FAILED,
                                 "Could not write the private clipboard file");
            return NULL;
        }
        mc_event_raise (MCEVENT_GROUP_CORE, "clipboard_file_to_ext_clip", NULL);
        return rest_answer_empty ();
    }
    if (strcmp (method, "clipboard") == 0)
    {
        char *text = rest_clipboard_text ();
        GVariantDict dict;

        g_variant_dict_init (&dict, NULL);
        g_variant_dict_insert (&dict, "text", "s",
                               text != NULL && g_utf8_validate (text, -1, NULL) ? text : "");
        g_free (text);
        return g_variant_dict_end (&dict);
    }
    if (strcmp (method, "leave") == 0 || strcmp (method, "modified") == 0)
    {
        GVariantDict dict;

        g_variant_dict_init (&dict, NULL);
        if (*method == 'l')
            g_variant_dict_insert (&dict, "answer", "s", rest_ask_unsaved (r->request));
        else
            g_variant_dict_insert (&dict, "modified", "b",
                                   r->request != NULL && rest_window_modified (r->request));
        return g_variant_dict_end (&dict);
    }
    if (strcmp (method, "get_request") == 0)
        return rest_get_request (r);
    if (args != NULL && strcmp (method, "show_file") == 0)
    {
        const char *path = NULL;
        gint64 line = 1;

        if (g_variant_lookup (args, "path", "&s", &path) && r->host->show_location != NULL)
        {
            (void) g_variant_lookup (args, "line", "x", &line);
            (void) r->host->show_location (r->host, path, (long) MAX (line, 1));
        }
        return rest_answer_empty ();
    }
    if (args != NULL && strcmp (method, "set_tree") == 0)
        return rest_set_tree (r, args);
    if (args != NULL && strcmp (method, "set_request") == 0)
        return rest_set_request (r, args);
    if (args != NULL && strcmp (method, "set_body") == 0)
    {
        guint64 window = 0;
        gint64 number = 0;

        // as the viewer gives it, or a number of Lua
        if (!g_variant_lookup (args, "window", "t", &window)
            && g_variant_lookup (args, "window", "x", &number))
            window = (guint64) number;
        r->body_window = (const void *) (gsize) window;
        g_free (r->body_name);
        g_free (r->body_text);
        r->body_name = rest_dup_string (args, "name");
        r->body_text = rest_dup_string (args, "text");
        r->body_seq++;
        // a name of a file, not a path
        if (r->body_name != NULL && strchr (r->body_name, '/') != NULL)
        {
            g_free (r->body_name);
            r->body_name = NULL;
        }
        return rest_answer_empty ();
    }
    g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_METHOD, "rest-ui has no method %s",
                 method);
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */
/* The plugin */
/* --------------------------------------------------------------------------------------------- */

/* bluerig -R: the windows once the editor is up */
static void
rest_startup (void *data)
{
    rest_t *r = (rest_t *) data;
    GList *l;
    GPtrArray *empty = g_ptr_array_new ();
    guint i;

    rest_open (r);
    /* the empty window the editor starts with when it is given no file: it would come to the
       front, over the window of the request, as the focus goes to another window */
    for (l = GROUP (r->host->host_data)->widgets; l != NULL; l = g_list_next (l))
        if (edit_widget_is_editor (CONST_WIDGET (l->data)) && EDIT (l->data)->filename == NULL
            && !EDIT (l->data)->modified)
            g_ptr_array_add (empty, l->data);
    for (i = 0; i < empty->len; i++)
        (void) r->host->window_close (r->host, g_ptr_array_index (empty, i));
    g_ptr_array_free (empty, TRUE);
    if (r->request != NULL)
        r->host->window_show (r->host, r->request);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
rest_plugin_ok_to_quit (void *plugin_data)
{
    rest_t *r = (rest_t *) plugin_data;

    return r->request == NULL || rest_request_leave (r->request, r);
}

/* --------------------------------------------------------------------------------------------- */

static void *
rest_plugin_open (mc_editor_host_t *host, void *editor_dialog)
{
    rest_t *r;
    GError *error = NULL;

    (void) editor_dialog;
    if (host->window_kind == NULL || host->window_add == NULL || host->window_close == NULL
        || host->service_register == NULL || host->service_emit == NULL)
        return NULL;
    r = g_new0 (rest_t, 1);
    r->host = host;
    r->edits = g_ptr_array_new_with_free_func (rest_edit_free);
    r->tick_pipe[0] = r->tick_pipe[1] = -1;
    if (!host->service_register (host, REST_SERVICE, rest_call, r, &error))
    {
        g_error_free (error);
        g_ptr_array_free (r->edits, TRUE);
        g_free (r);
        return NULL;
    }
    host->window_kind (host, &rest_request_kind, r);
    if (host->startup_option != NULL && host->startup_option (host, "rest") != NULL
        && host->call_later != NULL)
        host->call_later (host, rest_startup, r);
    return r;
}

/* --------------------------------------------------------------------------------------------- */

static void
rest_plugin_close (void *plugin_data)
{
    rest_t *r = (rest_t *) plugin_data;

    // the editor has destroyed the windows before
    rest_ticker_stop (r);
    r->host->service_unregister (r->host, REST_SERVICE);
    if (r->model != NULL)
        mctree_model_free (r->model);
    if (r->pending != NULL)
        g_variant_unref (r->pending);
    g_ptr_array_free (r->edits, TRUE);
    if (r->tmp_dir != NULL)
        (void) rmdir (r->tmp_dir);
    g_free (r->tmp_dir);
    g_free (r->tree_title);
    g_free (r->body_name);
    g_free (r->body_text);
    g_free (r->shown_id);
    g_free (r);
}

/* --------------------------------------------------------------------------------------------- */

static mc_ep_result_t
rest_plugin_event (void *plugin_data, void *edit, int event_id, void *payload)
{
    (void) edit;
    if (event_id == MC_EP_EVENT_FILE_SAVED && payload != NULL)
        rest_edit_saved ((rest_t *) plugin_data, (const char *) payload);
    return MC_EPR_OK;
}

/* --------------------------------------------------------------------------------------------- */

/* F4 in the window of the body of the response: the body in the editor, to be read there */
static mc_ep_result_t
rest_plugin_key (void *plugin_data, int key, void *edit)
{
    rest_t *r = (rest_t *) plugin_data;
    const void *window = r->host->window_current (r->host);

    // F1 in a window of the client is its help: the editor takes F1 before the windows do
    if (edit == NULL && key == KEY_F (1) && window != NULL
        && (window == (void *) r->request || window == (void *) r->tree))
    {
        rest_help ();
        return MC_EPR_OK;
    }
    if (edit != NULL || key != KEY_F (4) || r->body_window == NULL || r->body_name == NULL
        || *r->body_name == '\0' || window != r->body_window)
        return MC_EPR_NOT_SUPPORTED;
    rest_edit_open (r, -1, r->body_name, r->body_text);
    return MC_EPR_OK;
}

/* --------------------------------------------------------------------------------------------- */

/* The window of the file of a field closed: the field is the user's again */
static mc_ep_result_t
rest_plugin_file_close (void *plugin_data, void *edit)
{
    rest_t *r = (rest_t *) plugin_data;
    char *path;
    rest_edit_t *e;
    guint i = 0;

    if (r->edits->len == 0 || r->host->get_current_file == NULL)
        return MC_EPR_OK;
    path = r->host->get_current_file (r->host, edit);
    e = rest_edit_find (r, path, &i);
    if (e != NULL)
    {
        if (e->attached && r->request != NULL)
            rest_window_lock_area (r->request, e->area, FALSE);
        g_ptr_array_remove_index (r->edits, i);
    }
    g_free (path);
    return MC_EPR_OK;
}

/* --------------------------------------------------------------------------------------------- */

static const mc_editor_plugin_t rest_plugin = {
    .api_version = MC_EDITOR_PLUGIN_API_VERSION,
    .name = "rest",
    .display_name = N_ ("REST client"),
    .flags = MC_EPF_NONE,
    .open = rest_plugin_open,
    .close = rest_plugin_close,
    .handle_key = rest_plugin_key,
    .handle_event = rest_plugin_event,
    .on_file_close = rest_plugin_file_close,
    .ok_to_quit = rest_plugin_ok_to_quit,
    .help_file = REST_HELP_FILE,
    .help_node = "rest-client",
    .summary = N_ ("The windows of the REST client: the request and the collections"),
};

/* --------------------------------------------------------------------------------------------- */
/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* The entry of the module, which the editor calls when it loads it */
const mc_editor_plugin_t *
mc_editor_plugin_register (void)
{
    return &rest_plugin;
}

/* --------------------------------------------------------------------------------------------- */
