/*
   src/plugins/rest - the window of a request on the screen of the editor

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

#define TEST_SUITE_NAME "/screen/rest"

#include <glib/gstdio.h>

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/editor/edittree.h"

#include "src/plugins/rest/rest-window.h"
#include "src/plugins/rest/rest-pairs.h"

#include "lib/event.h"
#include "lib/plugin-service.h"

/* --------------------------------------------------------------------------------------------- */

/* the REST client, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */

/* The editor with the plugin, the window of a request opened from the menu Window */
static void
setup (void)
{
    editor_setup ("rest");
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
    key (KEY_F (9));
    type ("w");
    type ("e");
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* The window on the screen, the one with the focus */
static rest_window_t *
request (void)
{
    Widget *w = WIDGET (GROUP (dlg)->current->data);

    ck_shown ("[REST request]");
    ck_assert_ptr_nonnull (w->get_colors);
    return (rest_window_t *) w;
}

/* --------------------------------------------------------------------------------------------- */

/* @a found on the screen at @row, @col */
static void
ck_at (const char *a, int row, int col)
{
    int r, c;

    ck_assert_msg (screen_find (a, &r, &c), "not shown: %s", a);
    ck_assert_msg (r == row && c == col, "%s at %d,%d, not %d,%d", a, r, c, row, col);
}

/* --------------------------------------------------------------------------------------------- */

/* The row of @label in the collections has the mark of the request of the window, as the
   terminal of the test has it */
static gboolean
tree_marked (const char *label)
{
    char *row = g_strconcat (str_isutf8 (str_detect_termencoding ()) ? "\xe2\x80\xa2 " : "* ",
                             label, (char *) NULL);
    const gboolean found = shown (row);

    g_free (row);
    return found;
}

/* --------------------------------------------------------------------------------------------- */

/* The row of @label in the collections has the cursor of the tree */
static gboolean
tree_cursor_on (const char *label)
{
    int row, col;

    ck_assert_msg (screen_find (label, &row, &col), "not shown: %s", label);
    return screen_color (row, col - 1) == edit_tree_cursor_color ();
}

/* --------------------------------------------------------------------------------------------- */

/* The method, the URL and Send on top, a line under them, the tabs in a column at the left, the
   page of the first tab at their right */
START_TEST (test_open)
{
    const WRect *r = &WIDGET (request ())->rect;

    ck_at ("[ GET ]", r->y + 1, r->x + 2);
    ck_at ("[ Send ]", r->y + 1, r->x + r->cols - 10);
    // the collections at the right
    ck_shown ("[Collections]");
    // the tabs in a column, a tab a line, the page at their right
    ck_at ("[ Params ]", r->y + 3, r->x + 1);
    ck_at ("[ Auth ]", r->y + 4, r->x + 1);
    ck_at ("[ Settings ]", r->y + 8, r->x + 1);
    ck_assert_int_eq (WIDGET (request ()->pages[REST_PAGE_PARAMS])->rect.x,
                      WIDGET (request ()->tabs)->rect.x + WIDGET (request ()->tabs)->rect.cols + 2);
    {
        // the line under the request line is the line of the frame
        char *line = screen_text (r->y + 2, r->x + 1, 3);
        char *frame = screen_text (r->y + r->lines - 1, r->x + 1, 3);

        ck_assert_str_eq (line, frame);
        g_free (line);
        g_free (frame);
    }
    ck_shown ("Key");
    ck_shown ("Ins add");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The keys go to the URL first; a hotkey of a tab shows its page alone */
START_TEST (test_tabs)
{
    type ("https://example.org/");
    ck_shown ("https://example.org/");
    ck_assert_str_eq (input_get_ctext (request ()->url), "https://example.org/");
    key (ALT ('b'));
    ck_shown ("The request has no body");
    ck_assert (!shown ("Ins add"));
    ck_assert_int_eq (tabset_get_current (request ()->tabs), REST_PAGE_BODY);
    key (ALT ('h'));
    ck_shown ("Name");
    ck_assert (!shown ("The request has no body"));
    key (ALT ('p'));
    ck_shown ("Key");
    // the window without the focus draws no widget of a hidden page
    key (KEY_F (9));
    ck_assert (!shown ("Follow redirects"));
    ck_assert (!shown ("Lua before the request"));
    key (ESC_CHAR);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Tab and the arrows go from widget to widget of the window, never to another window */
START_TEST (test_focus)
{
    rest_window_t *rw = request ();

    ck_assert (widget_get_state (WIDGET (rw->url), WST_FOCUSED));
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->send), WST_FOCUSED));
    key (KEY_M_SHIFT | '\t');
    ck_assert (widget_get_state (WIDGET (rw->url), WST_FOCUSED));
    // the input takes no Up: the window does, not the editor, which would go to the file
    key (KEY_UP);
    ck_assert (widget_get_state (WIDGET (rw->method), WST_FOCUSED));
    // round: from the first widget to the last ones, the table of the page, the tabs
    key (KEY_UP);
    ck_assert (widget_get_state (WIDGET (rw->params->table), WST_FOCUSED));
    ck_assert ((rest_window_t *) GROUP (dlg)->current->data == rw);
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->method), WST_FOCUSED));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter on the method gives the list of methods: the one chosen is on the button */
START_TEST (test_method)
{
    key (KEY_UP);
    // the list runs its own loop: the keys typed once it is on the screen
    answer ("OPTIONS", T_DOWN T_DOWN T_ENTER);
    key ('\n');
    ck_assert (answered ());
    ck_shown ("[ PUT ]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The table of the parameters: Ins adds, Enter changes, Space switches, F8 deletes */
START_TEST (test_params)
{
    rest_window_t *rw = request ();
    const rest_pair_t *p;

    key ('\t');
    key ('\t');
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->params->table), WST_FOCUSED));
    answer ("Value:", "page\t2" T_ENTER);
    key (KEY_IC);
    ck_assert (answered ());
    answer ("Value:", "per_page\t50" T_ENTER);
    key (KEY_IC);
    ck_assert (answered ());
    ck_assert_int_eq (rw->params->pairs->len, 2);
    ck_shown ("[x]|page");
    ck_shown ("[x]|per_page");

    // Space on the second: off
    key (' ');
    p = (const rest_pair_t *) g_ptr_array_index (rw->params->pairs, 1);
    ck_assert (!p->on);
    ck_shown ("[ ]|per_page");

    // Enter on the first: its value changed
    key (KEY_UP);
    answer ("Value:",
            "\t\025"
            "3" T_ENTER);
    key ('\n');
    ck_assert (answered ());
    p = (const rest_pair_t *) g_ptr_array_index (rw->params->pairs, 0);
    ck_assert_str_eq (p->value, "3");

    // F8 from the button bar deletes it, Del the other
    key (KEY_F (8));
    ck_assert_int_eq (rw->params->pairs->len, 1);
    key (KEY_DC);
    ck_assert_int_eq (rw->params->pairs->len, 0);
    ck_assert (!shown ("per_page"));

    {
        char *path = mc_config_get_full_path (MC_HISTORY_FILE);
        char *history = NULL;

        if (g_file_get_contents (path, &history, NULL, NULL))
        {
            ck_assert_ptr_null (strstr (history, "rest-pair-key"));
            ck_assert_ptr_null (strstr (history, "rest-pair-value"));
        }
        g_free (history);
        g_free (path);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The type of the authorization gives the values it takes */
START_TEST (test_auth)
{
    rest_window_t *rw = request ();

    key (ALT ('a'));
    ck_shown ("The request goes without an authorization");
    ck_assert (!shown ("Token:"));
    // from the tabs into the page: its first widget, the type
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->auth_type), WST_FOCUSED));
    answer ("API key", T_DOWN T_DOWN T_ENTER);
    key ('\n');
    ck_assert (answered ());
    ck_assert_int_eq (rw->auth, REST_AUTH_BASIC);
    ck_shown ("[ Basic ]");
    ck_shown ("User:");
    ck_shown ("Password:");
    ck_assert (rw->auth_value[1]->is_password);
    // the page left and seen again: the widgets of its type alone
    rest_window_set_auth (rw, REST_AUTH_BEARER);
    key (ALT ('p'));
    key (ALT ('a'));
    ck_shown ("Token:");
    ck_assert (!shown ("Password:"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The mode of the body shows what it holds, the widgets of the other modes hidden */
START_TEST (test_body)
{
    rest_window_t *rw = request ();

    key (ALT ('b'));
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->body_mode), WST_FOCUSED));
    answer ("GraphQL", T_DOWN T_ENTER);
    key ('\n');
    ck_assert (answered ());
    ck_assert_int_eq (rw->mode, REST_BODY_RAW);
    ck_shown ("[ JSON ]");
    ck_assert (widget_get_state (WIDGET (rw->body_raw), WST_VISIBLE));
    ck_assert (!widget_get_state (WIDGET (rw->form), WST_VISIBLE));
    // Tab goes on into the field, which takes the keys typed
    key ('\t');
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->body_raw), WST_FOCUSED));
    type ("{}");
    ck_shown ("{}");
    // letters are typed, not hotkeys of the tabs: a for Authorization, h for Headers
    type ("ah");
    ck_shown ("{}ah");
    ck_assert_int_eq (tabset_get_current (rw->tabs), REST_PAGE_BODY);

    rest_window_set_body_mode (rw, REST_BODY_GRAPHQL);
    widget_draw (WIDGET (dlg));
    ck_shown ("Query:");
    ck_shown ("Variables:");
    ck_assert (!shown ("[ JSON ]"));
    ck_assert (!widget_get_state (WIDGET (rw->body_raw), WST_VISIBLE));

    rest_window_set_body_mode (rw, REST_BODY_FORM);
    widget_draw (WIDGET (dlg));
    ck_assert (widget_get_state (WIDGET (rw->form), WST_VISIBLE));
    ck_assert (!shown ("Query:"));

    // a file: F4 on its path, the dialog that picks it
    rest_window_set_body_mode (rw, REST_BODY_FILE);
    widget_draw (WIDGET (dlg));
    ck_shown ("F4 chooses the file");
    rest_window_show_page (rw, REST_PAGE_BODY);
    widget_select (WIDGET (rw->pages[REST_PAGE_BODY]));
    widget_select (WIDGET (rw->file));
    answer ("Body file", T_F10);
    key (KEY_F (4));
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A field for each script, the one of its tab seen; the settings */
START_TEST (test_scripts_settings)
{
    rest_window_t *rw = request ();

    key (ALT ('c'));
    ck_shown ("[ Pre-request ] [ Post-response ] [ Checks ]");
    ck_shown ("Lua before the request");
    {
        // a hint longer than its page is cut at the page, not drawn over the frame beside it
        const WRect *page = &WIDGET (rw->pages[REST_PAGE_SCRIPTS])->rect;
        const WRect *hint = &WIDGET (rw->settings_hint)->rect;

        ck_assert_int_le (hint->x + hint->cols, page->x + page->cols);
        hint = &WIDGET (rw->params->hint)->rect;
        ck_assert_int_le (hint->x + hint->cols, page->x + page->cols);
    }
    ck_assert (widget_get_state (WIDGET (rw->scripts[REST_SCRIPT_PRE]), WST_VISIBLE));
    ck_assert (!widget_get_state (WIDGET (rw->scripts[REST_SCRIPT_CHECKS]), WST_VISIBLE));
    {
        // a press in the field of the script, the tabs having the focus: what is typed goes there
        const WRect *f = &WIDGET (rw->scripts[REST_SCRIPT_PRE])->rect;
        Widget *page = WIDGET (rw->pages[REST_PAGE_SCRIPTS]);
        Gpm_Event ev = { .buttons = GPM_B_LEFT, .x = f->x + 3, .y = f->y + 2 };
        char *text;
        int row, col;

        widget_select (WIDGET (rw->tabs));
        ev.type = GPM_DOWN | GPM_SINGLE;
        (void) page->mouse_handler (page, &ev);
        ev.type = GPM_UP | GPM_SINGLE;
        (void) page->mouse_handler (page, &ev);
        type ("pz");
        text = textarea_get_text (rw->scripts[REST_SCRIPT_PRE]);
        ck_assert_str_eq (text, "pz");
        g_free (text);
        // the cursor of the screen there, after the text, not on the first widget of the window
        send_message (dlg, NULL, MSG_CURSOR, 0, NULL);
        tty_getyx (&row, &col);
        ck_assert_int_eq (row, f->y);
        ck_assert_int_eq (col, f->x + 2);
        textarea_set_text (rw->scripts[REST_SCRIPT_PRE], "");
        // and on the current tab when the tabs have the focus
        widget_select (WIDGET (rw->tabs));
        send_message (dlg, NULL, MSG_CURSOR, 0, NULL);
        tty_getyx (&row, &col);
        ck_assert_int_eq (row, WIDGET (rw->tabs)->rect.y + REST_PAGE_SCRIPTS);
        ck_assert_int_eq (col, WIDGET (rw->tabs)->rect.x + 2);
    }
    rest_window_show_script (rw, REST_SCRIPT_CHECKS);
    // what a field is for, in it while it is empty, never its text
    ck_shown ("?? status == 200");
    ck_shown (">> token = json $.token");
    {
        char *text = textarea_get_text (rw->scripts[REST_SCRIPT_CHECKS]);

        ck_assert_str_eq (text, "");
        g_free (text);
    }
    textarea_set_text (rw->scripts[REST_SCRIPT_CHECKS], "?? status == 201");
    widget_draw (WIDGET (dlg));
    ck_assert (!shown (">> token = json $.token"));
    textarea_set_text (rw->scripts[REST_SCRIPT_CHECKS], "");
    ck_assert (!widget_get_state (WIDGET (rw->scripts[REST_SCRIPT_PRE]), WST_VISIBLE));

    key (ALT ('t'));
    ck_shown ("[x] Follow redirects");
    ck_shown ("HTTP version: [ auto ]");
    key ('\t');
    ck_assert (widget_get_state (WIDGET (rw->follow), WST_FOCUSED));
    key (' ');
    ck_assert (!rw->follow->state);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

static int edits;
static WTextArea *edited;

static void
on_event (rest_window_t *rw, rest_event_t event, WTextArea *area, void *data)
{
    (void) rw;
    (void) data;
    if (event == REST_EVENT_EDIT)
    {
        edits++;
        edited = area;
    }
}

/* F4 in a field of several lines asks the owner for the editor; the field is read only then */
START_TEST (test_edit_area)
{
    rest_window_t *rw = request ();
    const int i = 0;

    rw->event = on_event;
    edits = 0;
    rest_window_set_body_mode (rw, REST_BODY_RAW);
    rest_window_show_page (rw, REST_PAGE_BODY);
    widget_select (WIDGET (rw->pages[REST_PAGE_BODY]));
    widget_select (WIDGET (rw->body_raw));
    key (KEY_F (4));
    ck_assert_int_eq (edits, 1);
    ck_assert (edited == rw->body_raw);
    ck_assert_int_eq (rest_window_area_index (rw, edited), i);
    ck_assert_str_eq (rest_window_area_file (rw, i), "body.json");

    rest_window_lock_area (rw, i, TRUE);
    type ("x");
    ck_assert (!shown ("x "));
    rest_window_lock_area (rw, i, FALSE);
    type ("y");
    ck_shown ("y");
}
END_TEST

static void
on_curl_paste (rest_window_t *rw, rest_event_t event, WTextArea *area, void *data)
{
    int *pastes = data;

    (void) area;
    if (event == REST_EVENT_CURL)
    {
        ck_assert_str_eq (rw->pasted, "curl https://example.test");
        (*pastes)++;
    }
}

static gboolean
curl_clipboard (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    ev_clipboard_text_from_file_t *event = data;
    const char *text = init_data;

    (void) group;
    (void) name;
    *event->text = g_strdup (text);
    event->len = strlen (text);
    event->ret = TRUE;
    return FALSE;
}

START_TEST (test_paste_curl)
{
    rest_window_t *rw = request ();
    char command[] = "curl https://example.test";
    GString *paste = g_string_new (command);
    void *old_data = rw->data;
    int pastes = 0;

    rw->event = on_curl_paste;
    rw->data = &pastes;
    widget_select (WIDGET (rw->url));
    ck_assert_int_eq (send_message (WIDGET (rw), NULL, MSG_PASTE, 0, paste), MSG_HANDLED);
    ck_assert_int_eq (pastes, 1);

    ck_assert (mc_event_add (MCEVENT_GROUP_CORE, "clipboard_text_from_file", curl_clipboard,
                             command, NULL));
    key (KEY_M_SHIFT | KEY_IC);
    ck_assert_int_eq (pastes, 2);
    mc_event_del (MCEVENT_GROUP_CORE, "clipboard_text_from_file", curl_clipboard, command);

    g_string_assign (paste, "https://example.test");
    ck_assert_int_eq (send_message (WIDGET (rw), NULL, MSG_PASTE, 0, paste), MSG_HANDLED);
    ck_assert_str_eq (rw->url->buffer->str, "https://example.test");
    ck_assert_int_eq (pastes, 2);
    g_string_free (paste, TRUE);
    rw->event = NULL;
    rw->data = old_data;
}
END_TEST

START_TEST (test_private_curl_clipboard)
{
    const char *command = "curl -u user:example-password https://example.test";
    char *path = mc_config_get_full_path (EDIT_HOME_CLIP_FILE);
    char *dir = g_path_get_dirname (path);
    char *actual = NULL;
    GStatBuf info;
    FILE *old;
    GVariantDict args;
    GVariant *answer;

    ck_assert_int_eq (g_mkdir_with_parents (dir, 0700), 0);
    ck_assert (g_file_set_contents (path, "old", -1, NULL));
    ck_assert_int_eq (g_chmod (path, 0644), 0);
    old = fopen (path, "rb");
    ck_assert_ptr_nonnull (old);

    g_variant_dict_init (&args, NULL);
    g_variant_dict_insert (&args, "text", "s", command);
    answer = mc_service_call ("rest-ui", "copy", g_variant_dict_end (&args), NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);

    ck_assert_int_eq (g_stat (path, &info), 0);
    ck_assert_int_eq (info.st_mode & 0777, 0600);
    ck_assert (g_file_get_contents (path, &actual, NULL, NULL));
    ck_assert_str_eq (actual, command);
    ck_assert_int_eq (fgetc (old), 'o');
    ck_assert_int_eq (fclose (old), 0);
    g_free (actual);
    g_free (dir);
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A request set in the window comes back from it as it was */
START_TEST (test_request)
{
    rest_window_t *rw = request ();
    GVariantBuilder pairs;
    GVariantDict dict;
    GVariant *in, *out;
    const char *s;
    gboolean b;

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "title", "s", "list users");
    g_variant_dict_insert (&dict, "method", "s", "post");
    g_variant_dict_insert (&dict, "url", "s", "https://example.org/users");
    g_variant_builder_init (&pairs, G_VARIANT_TYPE ("a(bss)"));
    g_variant_builder_add (&pairs, "(bss)", TRUE, "Accept", "application/json");
    g_variant_builder_add (&pairs, "(bss)", FALSE, "X-Debug", "1");
    g_variant_dict_insert_value (&dict, "headers", g_variant_builder_end (&pairs));
    g_variant_dict_insert (&dict, "auth_type", "s", "bearer");
    g_variant_dict_insert (&dict, "auth_1", "s", "{{token}}");
    g_variant_dict_insert (&dict, "body_mode", "s", "raw");
    g_variant_dict_insert (&dict, "body_type", "s", "application/xml");
    g_variant_dict_insert (&dict, "body", "s", "<a/>\n<b/>");
    g_variant_dict_insert (&dict, "checks", "s", "?? status == 201");
    g_variant_dict_insert (&dict, "follow", "b", FALSE);
    g_variant_dict_insert (&dict, "version", "s", "2");
    in = g_variant_ref_sink (g_variant_dict_end (&dict));

    rest_window_set_request (rw, in);
    ck_shown ("list users");
    ck_shown ("[ POST ]");
    ck_assert_int_eq (rw->headers->pairs->len, 2);

    out = g_variant_ref_sink (rest_window_get_request (rw));
    g_variant_dict_init (&dict, out);
    ck_assert (g_variant_dict_lookup (&dict, "method", "&s", &s));
    ck_assert_str_eq (s, "POST");
    ck_assert (g_variant_dict_lookup (&dict, "url", "&s", &s));
    ck_assert_str_eq (s, "https://example.org/users");
    ck_assert (g_variant_dict_lookup (&dict, "auth_type", "&s", &s));
    ck_assert_str_eq (s, "bearer");
    ck_assert (g_variant_dict_lookup (&dict, "body_type", "&s", &s));
    ck_assert_str_eq (s, "application/xml");
    ck_assert (g_variant_dict_lookup (&dict, "body", "&s", &s));
    ck_assert_str_eq (s, "<a/>\n<b/>");
    ck_assert (g_variant_dict_lookup (&dict, "checks", "&s", &s));
    ck_assert_str_eq (s, "?? status == 201");
    ck_assert (g_variant_dict_lookup (&dict, "follow", "b", &b));
    ck_assert (!b);
    ck_assert (g_variant_dict_lookup (&dict, "version", "&s", &s));
    ck_assert_str_eq (s, "2");
    {
        GVariant *h = g_variant_dict_lookup_value (&dict, "headers", NULL);
        GVariant *h0 = g_variant_lookup_value (in, "headers", NULL);

        ck_assert (g_variant_equal (h, h0));
        g_variant_unref (h);
        g_variant_unref (h0);
    }
    g_variant_dict_clear (&dict);
    g_variant_unref (out);
    g_variant_unref (in);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* What the script hears */
static GPtrArray *heard;

static void
on_signal (const char *name, const char *signal, GVariant *args, void *user_data)
{
    (void) name;
    (void) user_data;
    if (strcmp (signal, "event") == 0)
        g_ptr_array_add (heard, g_variant_ref (args));
}

/* --------------------------------------------------------------------------------------------- */

/* A value of Lua, as mc-lua.c gives it: a list is av, a table a{sv} */
static GVariant *
lua_pair (gboolean on, const char *name, const char *value)
{
    GVariantDict d;

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "on", "b", on);
    g_variant_dict_insert (&d, "name", "s", name);
    g_variant_dict_insert (&d, "value", "s", value);
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* The service: the request as Lua gives it, the tree, the response; Send heard by the script */
START_TEST (test_service)
{
    rest_window_t *rw = request ();
    GVariantBuilder list;
    GVariantDict dict;
    GVariant *answer, *got, *req;
    const char *s, *what;
    guint id;

    heard = g_ptr_array_new_with_free_func ((GDestroyNotify) g_variant_unref);
    id = mc_service_connect ("rest-ui", on_signal, NULL);

    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert (&dict, "title", "s", "Users / list");
    g_variant_dict_insert (&dict, "id", "s", "1:2");
    g_variant_dict_insert (&dict, "method", "s", "GET");
    g_variant_dict_insert (&dict, "url", "s", "https://example.org/users");
    g_variant_builder_init (&list, G_VARIANT_TYPE ("av"));
    g_variant_builder_add (&list, "v", lua_pair (TRUE, "page", "2"));
    g_variant_builder_add (&list, "v", lua_pair (FALSE, "limit", "10"));
    g_variant_dict_insert_value (&dict, "params", g_variant_builder_end (&list));
    // an empty table of Lua
    g_variant_dict_insert_value (&dict, "headers",
                                 g_variant_new_array (G_VARIANT_TYPE ("{sv}"), NULL, 0));
    answer = mc_service_call ("rest-ui", "set_request", g_variant_dict_end (&dict), NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);
    ck_assert_int_eq (rw->params->pairs->len, 2);
    ck_assert_int_eq (rw->headers->pairs->len, 0);
    ck_shown ("[Users / list]");
    // the widgets of the mode of the body stay on their page, hidden: none drawn over the page
    // seen when the window loses the focus
    key (KEY_F (9));
    ck_assert (!shown ("The request has no body"));
    key (ESC_CHAR);

    // the rows of the collections
    g_variant_builder_init (&list, G_VARIANT_TYPE ("av"));
    {
        const char *rows[][4] = {
            { "f1", "", "users.http", "" },
            { "1:1", "f1", "list", "GET" },
            { "1:2", "f1", "add", "POST" },
        };
        int i;

        for (i = 0; i < 3; i++)
        {
            GVariantDict d;

            g_variant_dict_init (&d, NULL);
            g_variant_dict_insert (&d, "id", "s", rows[i][0]);
            g_variant_dict_insert (&d, "parent", "s", rows[i][1]);
            g_variant_dict_insert (&d, "label", "s", rows[i][2]);
            g_variant_dict_insert (&d, "method", "s", rows[i][3]);
            g_variant_builder_add (&list, "v", g_variant_dict_end (&d));
        }
    }
    g_variant_dict_init (&dict, NULL);
    g_variant_dict_insert_value (&dict, "rows", g_variant_builder_end (&list));
    g_variant_dict_insert (&dict, "title", "s", "Collections (dev)");
    answer = mc_service_call ("rest-ui", "set_tree", g_variant_dict_end (&dict), NULL);
    g_variant_unref (answer);
    widget_draw (WIDGET (dlg));
    // the title trimmed at its left in a narrow column
    ck_shown ("ctions (dev");
    ck_shown ("users.http");
    ck_shown ("POST   add");
    // the request of the window is seen in the tree, which has not the focus
    ck_assert (tree_cursor_on ("POST   add"));
    ck_assert (!tree_cursor_on ("GET    list"));
    // and marked, wherever the cursor goes
    ck_assert (tree_marked ("POST   add"));
    got = mc_service_call ("rest-ui", "get_request", NULL, NULL);
    answer =
        mc_service_call ("rest-ui", "set_request", g_variant_new_parsed ("{'id': <'1:1'>}"), NULL);
    g_variant_unref (answer);
    widget_draw (WIDGET (dlg));
    ck_assert (tree_cursor_on ("GET    list"));
    ck_assert (!tree_cursor_on ("POST   add"));
    ck_assert (tree_marked ("GET    list"));
    ck_assert (!tree_marked ("POST   add"));
    answer = mc_service_call ("rest-ui", "set_request", got, NULL);
    g_variant_unref (answer);
    g_variant_unref (got);

    // a request sent: Send blocked and a wheel on the frame until its response comes
    answer = mc_service_call ("rest-ui", "busy", g_variant_new_parsed ("{'busy': <true>}"), NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);
    ck_assert (widget_get_state (WIDGET (rw->send), WST_DISABLED));
    ck_shown ("]-[| 0.0 s]");
    answer = mc_service_call ("rest-ui", "busy", g_variant_new_parsed ("{'busy': <false>}"), NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);
    ck_assert (!widget_get_state (WIDGET (rw->send), WST_DISABLED));
    ck_assert (!shown (" s]"));

    // the window of the body of the response: F4 is the window's own anywhere else
    answer = mc_service_call ("rest-ui", "set_body",
                              g_variant_new_parsed ("{'window': <int64 0>, "
                                                    "'name': <'response.json'>, 'text': <'{}'>}"),
                              NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);

    // the request as the window has it
    got = mc_service_call ("rest-ui", "get_request", NULL, NULL);
    ck_assert (g_variant_lookup (got, "url", "&s", &s));
    ck_assert_str_eq (s, "https://example.org/users");
    g_variant_unref (got);

    // F5: the script hears send, with the request and its id
    key (KEY_F (5));
    ck_assert_uint_eq (heard->len, 1);
    ck_assert (g_variant_lookup (g_ptr_array_index (heard, 0), "what", "&s", &what));
    ck_assert_str_eq (what, "send");
    ck_assert (g_variant_lookup (g_ptr_array_index (heard, 0), "id", "&s", &s));
    ck_assert_str_eq (s, "1:2");
    req = g_variant_lookup_value (g_ptr_array_index (heard, 0), "request", NULL);
    ck_assert_ptr_nonnull (req);
    ck_assert (g_variant_lookup (req, "method", "&s", &s));
    ck_assert_str_eq (s, "GET");
    g_variant_unref (req);

    mc_service_disconnect (id);
    g_ptr_array_free (heard, TRUE);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F4 in the body: its text in a file of the editor, the body read only till the file is closed,
   and given the text each time the file is saved */
START_TEST (test_edit_in_editor)
{
    rest_window_t *rw = request ();
    Widget *first;
    GVariant *answer;
    char *text;

    rest_window_set_body_mode (rw, REST_BODY_RAW);
    textarea_set_text (rw->body_raw, "{\"a\": 1}");
    rest_window_show_page (rw, REST_PAGE_BODY);
    widget_select (WIDGET (rw->pages[REST_PAGE_BODY]));
    widget_select (WIDGET (rw->body_raw));
    key (KEY_F (4));
    // the file window in front, of the name of the type of the body
    ck_assert ((void *) GROUP (dlg)->current->data != (void *) rw);
    ck_shown ("body.json");
    first = WIDGET (GROUP (dlg)->current->data);
    ck_assert (rw->locked[0]);
    ck_assert (rw->body_raw->read_only);

    key (KEY_END);
    type (",");
    key (KEY_F (2));
    text = textarea_get_text (rw->body_raw);
    ck_assert_str_eq (text, "{\"a\": 1},");
    g_free (text);

    answer = mc_service_call ("rest-ui", "set_request",
                              g_variant_new_parsed ("{'id': <'1:2'>, 'body_mode': <'raw'>, "
                                                    "'body': <'{\"b\": 2}'>}"),
                              NULL);
    ck_assert_ptr_nonnull (answer);
    g_variant_unref (answer);
    widget_select (WIDGET (rw));
    rest_window_show_page (rw, REST_PAGE_BODY);
    widget_select (WIDGET (rw->pages[REST_PAGE_BODY]));
    widget_select (WIDGET (rw->body_raw));
    key (KEY_F (4));
    ck_assert (WIDGET (GROUP (dlg)->current->data) != first);
    ck_assert (rw->locked[0]);
    widget_select (first);
    key (KEY_END);
    type ("x");
    key (KEY_F (2));
    text = textarea_get_text (rw->body_raw);
    ck_assert_str_eq (text, "{\"b\": 2}");
    g_free (text);
    ck_assert (rw->locked[0]);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Resized, the URL and the page grow and shrink with the window, the tabs with its height, Send
   stays at its right */
START_TEST (test_resize)
{
    rest_window_t *rw = request ();
    Widget *w = WIDGET (rw);
    const WRect r = w->rect;

    widget_set_size (w, r.y, r.x, r.lines - 4, r.cols - 20);
    widget_draw (WIDGET (dlg));
    ck_assert_int_eq (WIDGET (rw->send)->rect.x, r.x + r.cols - 20 - 10);
    ck_assert_int_eq (WIDGET (rw->url)->rect.cols, r.cols - 20 - 25);
    ck_assert_int_eq (WIDGET (rw->tabs)->rect.lines, r.lines - 4 - 4);
    ck_assert_int_eq (WIDGET (rw->pages[REST_PAGE_PARAMS])->rect.lines, r.lines - 4 - 4);
    ck_assert_int_eq (WIDGET (rw->pages[REST_PAGE_PARAMS])->rect.x
                          + WIDGET (rw->pages[REST_PAGE_PARAMS])->rect.cols,
                      r.x + r.cols - 20 - 1);
    ck_at ("[ Send ]", r.y + 1, r.x + r.cols - 20 - 10);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The entry of the menu Window closes the window in front */
START_TEST (test_close)
{
    (void) request ();
    key (KEY_F (9));
    type ("w");
    type ("e");
    ck_assert (!shown ("REST request"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;
    Suite *suite;
    SRunner *runner;
    int failed;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_open);
    tcase_add_test (tc_core, test_tabs);
    tcase_add_test (tc_core, test_focus);
    tcase_add_test (tc_core, test_method);
    tcase_add_test (tc_core, test_params);
    tcase_add_test (tc_core, test_auth);
    tcase_add_test (tc_core, test_body);
    tcase_add_test (tc_core, test_scripts_settings);
    tcase_add_test (tc_core, test_edit_area);
    tcase_add_test (tc_core, test_paste_curl);
    tcase_add_test (tc_core, test_private_curl_clipboard);
    tcase_add_test (tc_core, test_request);
    tcase_add_test (tc_core, test_service);
    tcase_add_test (tc_core, test_edit_in_editor);
    tcase_add_test (tc_core, test_resize);
    tcase_add_test (tc_core, test_close);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
