/*
   The viewer on the screen of the editor: its windows as the service makes them for plugins and
   scripts, the preview of the file and its renderers, the keys and the mouse in a window of text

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

#define TEST_SUITE_NAME "/screen/viewer"

#include "tests/mctest.h"

#include "lib/plugin-service.h"

#include "tests/screen/editor.h"

#include "src/plugins/viewer/textwindow.h"

/* --------------------------------------------------------------------------------------------- */

/* the viewer, a module in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    editor_setup ("work");
    ck_assert (g_chdir (top) == 0);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* the method @method of the service viewer; NULL and the message of the error kept */
static char *call_error = NULL;

static GVariant *
call (const char *method, GVariant *args)
{
    GError *error = NULL;
    GVariant *reply = mc_service_call ("viewer", method, args, &error);

    g_clear_pointer (&call_error, g_free);
    if (reply == NULL)
    {
        call_error = g_strdup (error != NULL ? error->message : "");
        g_clear_error (&error);
    }
    idle ();
    return reply;
}

/* --------------------------------------------------------------------------------------------- */

/* a call that answers; its answer dropped */
static void
call_ok (const char *method, GVariant *args)
{
    GVariant *reply = call (method, args);

    ck_assert_msg (reply != NULL, "%s: %s", method, call_error);
    g_variant_unref (reply);
}

/* --------------------------------------------------------------------------------------------- */

/* a call that fails with @text in its error */
static void
call_fails (const char *method, GVariant *args, const char *text)
{
    ck_assert_ptr_null (call (method, args));
    ck_assert_msg (strstr (call_error, text) != NULL, "%s: %s", method, call_error);
}

/* --------------------------------------------------------------------------------------------- */

/* the arguments of window @id, with @key of @value, if given */
static GVariant *
with_id (gint64 id, const char *key, GVariant *value)
{
    GVariantDict d;

    g_variant_dict_init (&d, NULL);
    g_variant_dict_insert (&d, "id", "x", id);
    if (key != NULL)
        g_variant_dict_insert_value (&d, key, value);
    return g_variant_dict_end (&d);
}

/* --------------------------------------------------------------------------------------------- */

/* a window opened at @place with @text, its id */
static gint64
open_window (const char *place, const char *text, gboolean focus)
{
    GVariantDict d;
    GVariant *reply;
    gint64 id = 0;

    g_variant_dict_init (&d, NULL);
    if (place != NULL)
        g_variant_dict_insert (&d, "place", "s", place);
    g_variant_dict_insert (&d, "title", "s", "Shown");
    g_variant_dict_insert (&d, "text", "s", text);
    g_variant_dict_insert (&d, "focus", "b", focus);
    g_variant_dict_insert (&d, "size", "i", 50);
    reply = call ("open", g_variant_dict_end (&d));
    ck_assert_msg (reply != NULL, "%s", call_error);
    ck_assert (g_variant_lookup (reply, "id", "x", &id));
    g_variant_unref (reply);
    return id;
}

/* --------------------------------------------------------------------------------------------- */

/* what "info" says of window @id */
static gint64
info (gint64 id, const char *what)
{
    GVariant *reply = call ("info", with_id (id, NULL, NULL));
    gint64 n = -1;
    gboolean b;

    ck_assert_ptr_nonnull (reply);
    if (!g_variant_lookup (reply, what, "x", &n) && g_variant_lookup (reply, what, "b", &b))
        n = b;
    g_variant_unref (reply);
    return n;
}

/* --------------------------------------------------------------------------------------------- */

/* the key the editor has for @command */
static int
key_of (long command)
{
    const global_keymap_t *k;

    for (k = editor_map; k->key != 0; k++)
        if (k->command == command)
            return (int) k->key;
    ck_abort_msg ("no key for %ld", command);
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

/* the file @rel of the test in a window of the editor, in front */
static void
open_file (const char *rel)
{
    char *path = g_build_filename (top, rel, (char *) NULL);
    edit_arg_t *arg = edit_arg_new (path, 0);

    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* forty lines, numbered */
static char *
forty (void)
{
    GString *s = g_string_new (NULL);
    int i;

    for (i = 1; i <= 40; i++)
        g_string_append_printf (s, "row-%d of the text\n", i);
    return g_string_free (s, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

/* what was copied: the clipboard file of the editor */
static char *
clipboard (void)
{
    char *path = mc_config_get_full_path (EDIT_HOME_CLIP_FILE);
    char *text = NULL;

    (void) g_file_get_contents (path, &text, NULL, NULL);
    g_free (path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the windows of the service: at the right, at the bottom, full; the text and the title set, as
   a string and as bytes; scrolled, the cursor moved, hidden, shown, closed; what it says of them;
   the arguments it does not take */
START_TEST (test_service)
{
    char *text = forty ();
    gint64 right, bottom, full;
    static const char bytes[] = "bytes \xff of no UTF-8\nline two";

    right = open_window (NULL, "on the right", FALSE);
    ck_shown ("on the right");
    ck_shown ("[Shown]");
    ck_assert_int_eq (info (right, "focused"), 0);
    bottom = open_window ("bottom", "at the bottom", TRUE);
    ck_shown ("at the bottom");
    ck_assert_int_eq (info (bottom, "focused"), 1);
    full = open_window ("full", "", TRUE);
    call_ok ("set_text", with_id (full, "text", g_variant_new_string (text)));
    ck_shown ("row-1 of");
    ck_assert_int_eq (info (full, "total"), 40);
    call_ok ("set_title", with_id (full, "title", g_variant_new_string ("Renamed")));
    // a full window has no frame: the title is on the top row alone
    ck_shown ("Renamed");
    call_ok ("scroll_to", with_id (full, "line", g_variant_new_int64 (10)));
    ck_assert_int_eq (info (full, "top"), 10);
    ck_shown ("row-11 of");
    call_ok ("move_to", with_id (full, "line", g_variant_new_int32 (30)));
    ck_assert_int_eq (info (full, "line"), 30);
    call_ok ("move_to", with_id (full, "line", g_variant_new_double (2.0)));
    ck_assert_int_eq (info (full, "line"), 2);
    ck_assert_int_gt (info (full, "cols"), 0);
    ck_assert_int_gt (info (full, "lines"), 0);
    ck_assert_int_eq (info (full, "selected"), 0);

    call_ok ("set_text",
             with_id (full, "text",
                      g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, bytes, sizeof (bytes), 1)));
    ck_shown ("line two");
    {
        GVariantDict d;

        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "id", "x", full);
        g_variant_dict_insert (&d, "text", "s", "a list\nof lines");
        g_variant_dict_insert (&d, "cursorline", "b", TRUE);
        call_ok ("set_text", g_variant_dict_end (&d));
    }
    ck_shown ("of lines");

    call_ok ("hide", with_id (full, NULL, NULL));
    ck_assert (!shown ("of lines"));
    ck_assert_int_eq (info (full, "visible"), 0);
    call_ok ("show", with_id (full, "focus", g_variant_new_boolean (FALSE)));
    ck_shown ("of lines");
    call_ok ("close", with_id (full, NULL, NULL));
    ck_assert (!shown ("of lines"));
    call_ok ("close", with_id (bottom, NULL, NULL));
    call_ok ("close", with_id (right, NULL, NULL));

    call_fails ("info", NULL, "no window id");
    call_fails ("info", with_id (right, NULL, NULL), "no window");
    right = open_window ("right", "again", FALSE);
    call_fails ("scroll_to", with_id (right, NULL, NULL), "no line");
    call_fails ("move_to", with_id (right, "line", g_variant_new_string ("x")), "no line");
    call_fails ("nothing", with_id (right, NULL, NULL), "has no nothing");
    call_fails ("add_type", with_id (right, NULL, NULL), "no type");
    {
        GVariantDict d;

        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "place", "s", "above");
        call_fails ("open", g_variant_dict_end (&d), "no place above");
    }
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A renderer, as a script is: it names its type when asked, renders what is of it, scrolls to the
   line of the cursor */
static int renders = 0, follows = 0;

static void
renderer (const char *name, const char *signal, GVariant *args, void *user_data)
{
    GError *error = NULL;
    GVariantDict d;
    const char *type = NULL;
    gint64 id = 0;

    (void) name;
    (void) user_data;
    if (strcmp (signal, "types") == 0)
    {
        static const char *suffixes[] = { ".md", NULL };
        GVariant *starts[] = { g_variant_new_variant (g_variant_new_string ("#")) };

        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "type", "s", "md");
        g_variant_dict_insert_value (&d, "suffixes", g_variant_new_strv (suffixes, -1));
        g_variant_dict_insert_value (&d, "starts",
                                     g_variant_new_array (G_VARIANT_TYPE_VARIANT, starts, 1));
        g_variant_unref (mc_service_call ("viewer", "add_type", g_variant_dict_end (&d), &error));
        ck_assert_ptr_null (error);
        return;
    }
    (void) g_variant_lookup (args, "id", "x", &id);
    (void) g_variant_lookup (args, "type", "&s", &type);
    if (g_strcmp0 (type, "md") != 0)
        return;
    if (strcmp (signal, "render") == 0)
    {
        renders++;
        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "id", "x", id);
        g_variant_dict_insert (&d, "text", "s", "RENDERED heading\n\x1b[1mbold\x1b[0m text");
        g_variant_unref (mc_service_call ("viewer", "set_text", g_variant_dict_end (&d), &error));
        ck_assert_ptr_null (error);
    }
    else if (strcmp (signal, "follow") == 0)
    {
        follows++;
        g_variant_dict_init (&d, NULL);
        g_variant_dict_insert (&d, "id", "x", id);
        g_variant_dict_insert (&d, "line", "x", (gint64) 0);
        g_variant_unref (mc_service_call ("viewer", "scroll_to", g_variant_dict_end (&d), &error));
        ck_assert_ptr_null (error);
    }
}

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-Alt-P: the preview of the file, the text as it is when no renderer takes its type;
   rendered when one does, again as the text changes, scrolled as the cursor moves; hidden */
START_TEST (test_preview)
{
    const int preview_key = ALT (XCTRL ('p'));
    guint id;

    type ("plain text typed");
    key (preview_key);
    ck_shown ("[Preview]");
    ck_shown ("|plain text typed");
    key (preview_key);
    ck_assert (!shown ("[Preview]"));

    id = mc_service_connect ("viewer", renderer, NULL);
    put ("a.md", "# heading\n\ntext\n");
    open_file ("a.md");
    key (preview_key);
    ck_shown ("RENDERED heading");
    ck_shown ("bold text");
    ck_assert_int_gt (renders, 0);
    ck_assert_int_gt (follows, 0);
    renders = follows = 0;
    type ("more");
    ck_assert_int_gt (renders, 0);
    key (preview_key);
    ck_assert (!shown ("RENDERED heading"));
    mc_service_disconnect (id);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keys in a window of text: the cursor over it, a page, the ends; marked by Shift and a move,
   by F3, all of it; copied by Enter and by Ctrl-Insert, unmarked */
START_TEST (test_keys)
{
    char *text = forty ();
    char *copied;
    gint64 id;

    id = open_window ("full", "", TRUE);
    call_ok ("set_text", with_id (id, "text", g_variant_new_string (text)));
    g_free (text);

    key (key_of (CK_Down));
    key (key_of (CK_Down));
    key (key_of (CK_Up));
    ck_assert_int_eq (info (id, "line"), 1);
    key (key_of (CK_PageDown));
    key (key_of (CK_PageDown));
    key (key_of (CK_PageUp));
    key (key_of (CK_Bottom));
    ck_assert_int_eq (info (id, "line"), 39);
    key (key_of (CK_Top));
    ck_assert_int_eq (info (id, "line"), 0);
    key (key_of (CK_BottomOnScreen));
    key (key_of (CK_TopOnScreen));
    key (key_of (CK_End));
    key (key_of (CK_Right));
    ck_assert_int_eq (info (id, "line"), 1);
    key (key_of (CK_Left));
    ck_assert_int_eq (info (id, "line"), 0);
    key (key_of (CK_Home));
    key (key_of (CK_Left));
    key (key_of (CK_WordRight));
    key (key_of (CK_WordLeft));

    // Shift and a move from the start of the line: "row-1"
    key (key_of (CK_Home));
    key (key_of (CK_MarkRight));
    key (key_of (CK_MarkRight));
    key (key_of (CK_MarkRight));
    key (key_of (CK_MarkRight));
    key (key_of (CK_MarkRight));
    ck_assert_int_eq (info (id, "selected"), 1);
    key (key_of (CK_Enter));
    copied = clipboard ();
    ck_assert_str_eq (copied, "row-1");
    g_free (copied);
    ck_assert_int_eq (info (id, "selected"), 0);

    // F3, a line down, F3; Ctrl-Insert
    key (key_of (CK_Home));
    key (key_of (CK_Mark));
    key (key_of (CK_Down));
    key (key_of (CK_Mark));
    ck_assert_int_eq (info (id, "selected"), 1);
    key (key_of (CK_Store));
    copied = clipboard ();
    ck_assert_str_eq (copied, "row-1 of the text\n");
    g_free (copied);

    key (key_of (CK_MarkAll));
    ck_assert_int_eq (info (id, "selected"), 1);
    // a move alone: nothing marked any more
    key (key_of (CK_Up));
    ck_assert_int_eq (info (id, "selected"), 0);
    // the other Shift moves
    key (key_of (CK_MarkDown));
    key (key_of (CK_MarkUp));
    key (key_of (CK_MarkLeft));
    key (key_of (CK_MarkPageDown));
    key (key_of (CK_MarkPageUp));
    key (key_of (CK_MarkToEnd));
    key (key_of (CK_MarkToHome));
    key (key_of (CK_MarkToFileEnd));
    key (key_of (CK_MarkToFileBegin));
    key (key_of (CK_MarkToWordEnd));
    key (key_of (CK_MarkToWordBegin));
    ck_assert_int_eq (info (id, "selected"), 1);
    // a key it has no use for: what is marked stays
    key (KEY_F (9) + 100);
    ck_assert_int_eq (info (id, "selected"), 1);
    // Unmark: the mark gone, the cursor where it is
    key (key_of (CK_Unmark));
    ck_assert_int_eq (info (id, "selected"), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the line a double click on a list chose, and the line of its cursor */
static long activated = -1;

static void
on_activate (void *data, long line)
{
    (void) data;
    activated = line;
}

/* --------------------------------------------------------------------------------------------- */

static void
mouse (Widget *w, mouse_msg_t msg, int row, int col, int count, int buttons)
{
    mouse_event_t event = { 0 };

    event.msg = msg;
    event.y = row;
    event.x = col;
    event.count = count;
    event.buttons = buttons;
    w->mouse_callback (w, msg, &event);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */

/* the mouse in a window of text: a click puts the cursor, a drag marks, a double click marks a
   word, a triple one its line; the wheel scrolls, sideways with Shift; a double click on a list
   chooses its line */
START_TEST (test_mouse)
{
    char *text = forty ();
    char *copied;
    gint64 id;
    WEditWindow *win;
    Widget *w;

    id = open_window ("full", "", TRUE);
    call_ok ("set_text", with_id (id, "text", g_variant_new_string (text)));
    g_free (text);
    win = EDIT_WINDOW (GROUP (dlg)->current->data);
    w = WIDGET (win);

    mouse (w, MSG_MOUSE_DOWN, 3, 1, GPM_SINGLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_UP, 3, 1, GPM_SINGLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_CLICK, 3, 1, GPM_SINGLE, GPM_B_LEFT);
    // a full window has no frame: the rows of the text from the top
    ck_assert_int_eq (info (id, "line"), 3);

    mouse (w, MSG_MOUSE_DOWN, 3, 0, GPM_SINGLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_DRAG, 3, 5, GPM_SINGLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_UP, 3, 5, GPM_SINGLE, GPM_B_LEFT);
    ck_assert_int_eq (info (id, "selected"), 1);
    key (key_of (CK_Store));
    copied = clipboard ();
    ck_assert_str_eq (copied, "row-4");
    g_free (copied);

    // the press puts the cursor, the second click of it marks the word there
    mouse (w, MSG_MOUSE_DOWN, 3, 7, GPM_DOUBLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_UP, 3, 7, GPM_DOUBLE, GPM_B_LEFT);
    mouse (w, MSG_MOUSE_CLICK, 3, 7, GPM_DOUBLE, GPM_B_LEFT);
    key (key_of (CK_Store));
    copied = clipboard ();
    ck_assert_str_eq (copied, "of");
    g_free (copied);
    mouse (w, MSG_MOUSE_CLICK, 3, 7, GPM_TRIPLE, GPM_B_LEFT);
    key (key_of (CK_Store));
    copied = clipboard ();
    ck_assert_str_eq (copied, "row-4 of the text");
    g_free (copied);

    mouse (w, MSG_MOUSE_SCROLL_DOWN, 4, 9, GPM_SINGLE, 0);
    mouse (w, MSG_MOUSE_SCROLL_DOWN, 4, 9, GPM_SINGLE, 0);
    ck_assert_int_gt (info (id, "top"), 0);
    mouse (w, MSG_MOUSE_SCROLL_UP, 4, 9, GPM_SINGLE, 0);
    mouse (w, MSG_MOUSE_SCROLL_RIGHT, 4, 9, GPM_SINGLE, 0);
    mouse (w, MSG_MOUSE_SCROLL_LEFT, 4, 9, GPM_SINGLE, 0);

    // a list: a double click chooses the line
    edit_text_window_set_line_cursor (win, TRUE);
    edit_text_window_on_activate (win, on_activate, NULL);
    mouse (w, MSG_MOUSE_CLICK, 5, 2, GPM_DOUBLE, GPM_B_LEFT);
    ck_assert_int_ge (activated, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_service);
    tcase_add_test (tc_core, test_preview);
    tcase_add_test (tc_core, test_keys);
    tcase_add_test (tc_core, test_mouse);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
