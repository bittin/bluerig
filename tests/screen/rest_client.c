/*
   The REST client on the screen: the script rest, its windows and a service "http" of the test

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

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

#define TEST_SUITE_NAME "/screen/rest_client"

#include "tests/mctest.h"

#include "tests/screen/editor.h"
#include "tests/screen/lua.h"

#include "lib/plugin-service.h"

#include "src/plugins/rest/rest-window.h"

/* the windows of the REST client, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */
/* The service "http": each request answered with 200 and its URL */
/* --------------------------------------------------------------------------------------------- */

static GPtrArray *sent = NULL;  // the URLs
static char *body = NULL;
static int finished = 0;  // the requests told to be finished

static GVariant *
http_call (void *data, const char *method, GVariant *args, GError **error)
{
    GVariantDict d;

    (void) data;
    g_variant_dict_init (&d, NULL);
    if (strcmp (method, "open_session") == 0)
        g_variant_dict_insert (&d, "session", "s", "test");
    else if (strcmp (method, "file_hash") == 0)
    {
        GVariant *bytes = g_variant_lookup_value (args, "data", NULL);
        char *sum = g_compute_checksum_for_data (G_CHECKSUM_SHA256, g_variant_get_data (bytes),
                                                 g_variant_get_size (bytes));

        g_variant_dict_insert (&d, "sha256", "s", sum);
        g_free (sum);
        g_variant_unref (bytes);
    }
    else if (strcmp (method, "start") == 0)
    {
        const char *url = NULL;

        ck_assert (g_variant_lookup (args, "url", "&s", &url));
        g_ptr_array_add (sent, g_strdup (url));
        g_variant_dict_insert (&d, "id", "x", (gint64) sent->len);
    }
    else if (strcmp (method, "result") == 0)
    {
        g_free (body);
        body = g_strdup ("{}");
        g_variant_dict_insert (&d, "state", "s", "complete");
        g_variant_dict_insert (&d, "status", "x", (gint64) 200);
        g_variant_dict_insert (&d, "total_ms", "x", (gint64) 1);
        g_variant_dict_insert (&d, "body_size", "x", (gint64) 2);
    }
    else if (strcmp (method, "read_body") == 0)
    {
        g_variant_dict_insert (&d, "data", "s", body);
        g_variant_dict_insert (&d, "eof", "b", TRUE);
    }
    else if (strcmp (method, "release") != 0 && strcmp (method, "close_session") != 0)
    {
        // no hooks, no secrets beside the file
        g_variant_dict_clear (&d);
        g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_METHOD, "missing");
        return NULL;
    }
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* The requests sent get their responses, and those the responses send */
static void
respond (void)
{
    while (finished < (int) sent->len)
    {
        finished++;
        mc_service_emit ("http", "finished",
                         g_variant_new_parsed ("{'id': <%x>}", (gint64) finished));
        idle ();
    }
}

/* --------------------------------------------------------------------------------------------- */

static const char requests[] = "### First\n"
                               "GET http://h/one\n"
                               "\n"
                               "### Second\n"
                               "GET http://h/two\n";

static const char scripted[] = "### First\n"
                               "# @pre {%\n"
                               "# req.url = req.url .. '?pre=1'\n"
                               "# %}\n"
                               "# @post {%\n"
                               "# ctx.set('token', 'abc')\n"
                               "# ctx.check(res.status == 200, 'post ran')\n"
                               "# %}\n"
                               "GET http://h/one\n"
                               "\n"
                               "### Second\n"
                               "# @pre {%\n"
                               "# req.url = req.url .. '&pre=2'\n"
                               "# %}\n"
                               "GET http://h/two?t={{token}}\n";

static void
setup (void)
{
    GError *error = NULL;

    editor_setup ("api");
    lua_shipped ();
    sent = g_ptr_array_new_with_free_func (g_free);
    finished = 0;
    ck_assert (mc_service_register ("http", http_call, NULL, &error));
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    lua_load ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
    mc_runtime_plugins_shutdown ();
    mc_service_unregister ("http");
    g_ptr_array_free (sent, TRUE);
    g_free (body);
    body = NULL;
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -R on a file of two requests, the first in the window; its tree has the focus */
static rest_window_t *
client (void)
{
    GList *l;

    put ("a.http", requests);
    edit_set_startup_option ("rest", top);
    editor_start ();
    events_publish_runtime_startup ();
    idle ();
    ck_shown ("[First]");
    ck_shown ("http://h/one");
    for (l = GROUP (dlg)->widgets; l != NULL; l = g_list_next (l))
        if (edit_window_is_window (CONST_WIDGET (l->data))
            && EDIT_WINDOW (l->data)->klass->min_cols == 72)
            return (rest_window_t *) l->data;
    ck_abort_msg ("no window of a request");
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void
ck_file (const char *expected)
{
    char *path = g_build_filename (top, "a.http", (char *) NULL);
    char *text = NULL;

    ck_assert (g_file_get_contents (path, &text, NULL, NULL));
    ck_assert_str_eq (text, expected);
    g_free (text);
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */

/* The first request changed; Enter on the second in the collections */
static void
change_and_go (rest_window_t *rw)
{
    WEditWindow *tree = NULL;
    GList *l;

    widget_select (WIDGET (rw));
    widget_select (WIDGET (rw->url));
    key (KEY_END);
    type ("X");
    ck_shown ("[* First]");
    for (l = GROUP (dlg)->widgets; l != NULL; l = g_list_next (l))
        if (edit_window_is_window (CONST_WIDGET (l->data)) && l->data != (void *) rw
            && !edit_widget_is_editor (CONST_WIDGET (l->data)))
            tree = EDIT_WINDOW (l->data);
    ck_assert_ptr_nonnull (tree);
    widget_select (WIDGET (tree));
    key (KEY_DOWN);
    key ('\n');
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* a request as it was is left with no question; typed and taken back, it is as it was */
START_TEST (test_clean)
{
    rest_window_t *rw = client ();

    widget_select (WIDGET (rw->url));
    key (KEY_END);
    type ("X");
    ck_shown ("[* First]");
    key (KEY_BACKSPACE);
    ck_shown ("[First]");
    ck_assert (!rest_window_modified (rw));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_save)
{
    rest_window_t *rw = client ();

    answer ("The request \"First\" was changed.", T_ENTER);
    change_and_go (rw);
    ck_assert (answered ());
    ck_shown ("[Second]");
    ck_file ("### First\nGET http://h/oneX\n\n### Second\nGET http://h/two\n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_discard)
{
    rest_window_t *rw = client ();

    answer ("The request \"First\" was changed.", "\t" T_ENTER);
    change_and_go (rw);
    ck_assert (answered ());
    ck_shown ("[Second]");
    ck_file (requests);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_stay)
{
    rest_window_t *rw = client ();

    answer ("The request \"First\" was changed.", T_F10);
    change_and_go (rw);
    ck_assert (answered ());
    ck_shown ("[* First]");
    ck_assert_str_eq (input_get_ctext (rw->url), "http://h/oneX");
    ck_file (requests);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the window closed and the editor quit ask too */
START_TEST (test_close)
{
    rest_window_t *rw = client ();

    widget_select (WIDGET (rw->url));
    key (KEY_END);
    type ("X");
    answer ("The request \"First\" was changed.", T_F10);
    ck_assert (!edit_plugins_ok_to_quit (dlg));
    ck_assert (answered ());
    answer ("The request \"First\" was changed.", T_F10);
    ck_assert (!EDIT_WINDOW (rw)->klass->close (EDIT_WINDOW (rw)));
    ck_assert (answered ());
    answer ("The request \"First\" was changed.", T_ENTER);
    ck_assert (EDIT_WINDOW (rw)->klass->close (EDIT_WINDOW (rw)));
    ck_assert (answered ());
    ck_file ("### First\nGET http://h/oneX\n\n### Second\nGET http://h/two\n");
    ck_assert (edit_plugins_ok_to_quit (dlg));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The requests of a file opened in the editor run: the menu HTTP */
static void
run_requests (void)
{
    const char *error = NULL;
    edit_arg_t *arg;
    char *path;

    put ("a.http", scripted);
    editor_start ();
    events_publish_runtime_startup ();
    path = g_build_filename (top, "a.http", (char *) NULL);
    arg = edit_arg_new (path, 0);
    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
    ck_assert_msg (mc_runtime_plugins_invoke_action ("lua", "editor", "rest:run-requests", &error),
                   "%s", error != NULL ? error : "");
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* the scripts of the requests run in a run, asked about once */
START_TEST (test_run_scripts)
{
    answer ("The scripts of 2 requests", "t");
    run_requests ();
    ck_assert (answered ());
    ck_assert_int_eq (sent->len, 1);
    // the viewer, a module, is not in the test
    answer ("No window for the response", T_ENTER);
    answer ("No window for the response", T_ENTER);
    respond ();
    ck_assert (answered ());
    ck_assert_int_eq (sent->len, 2);
    ck_assert_str_eq (g_ptr_array_index (sent, 0), "http://h/one?pre=1");
    ck_assert_str_eq (g_ptr_array_index (sent, 1), "http://h/two?t=abc&pre=2");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the scripts not trusted: nothing is sent */
START_TEST (test_run_not_trusted)
{
    answer ("The scripts of 2 requests", T_ENTER);
    answer ("not trusted: nothing was sent", T_ENTER);
    run_requests ();
    ck_assert (answered ());
    ck_assert_int_eq (sent->len, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_set_timeout (tc_core, 60);
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_clean);
    tcase_add_test (tc_core, test_save);
    tcase_add_test (tc_core, test_discard);
    tcase_add_test (tc_core, test_stay);
    tcase_add_test (tc_core, test_close);
    tcase_add_test (tc_core, test_run_scripts);
    tcase_add_test (tc_core, test_run_not_trusted);

    return mctest_run_all (tc_core);
}
