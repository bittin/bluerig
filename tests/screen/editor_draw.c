/*
   The text of the editor drawn on the screen: tabs and trailing spaces made visible, the right
   margin, a block past the ends of its lines, bookmarks, control characters, the code of the
   character under the cursor, a note of a plugin after a line, folds, the simple status line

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

#define TEST_SUITE_NAME "/screen/editor_draw"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/editor/editwidget.h"  // struct WEdit

/*** file scope functions ************************************************************************/

static void
setup (void)
{
    editor_setup ("files");
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* the window drawn again, all of it */
static void
redraw (void)
{
    WEdit *e = edit_find_editor (dlg);

    e->force |= REDRAW_COMPLETELY;
    widget_draw (WIDGET (dlg));
    tty_refresh ();
}

/* a file of @text opened in a window of its own, drawn */
static WEdit *
open_text (const char *text)
{
    char *path;
    edit_arg_t *arg;
    WEdit *e;

    put ("t.txt", text);
    path = g_build_filename (top, "t.txt", (char *) NULL);
    arg = edit_arg_new (path, 0);
    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    e = edit_find_editor (dlg);
    redraw ();
    return e;
}

/* --------------------------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* tabs of every width and trailing spaces, made visible */
START_TEST (test_tabs_and_spaces)
{
    enable_show_tabs_tws = TRUE;
    edit_options.visible_tabs = TRUE;
    edit_options.visible_tws = TRUE;
    open_text ("\tA\n123456\tB\n1234567\tC\nx   \n");
    // a tab of eight columns, of two, of one; spaces at the end
    ck_shown ("<------>A");
    ck_shown ("123456<>B");
    ck_shown ("1234567>C");
    ck_shown ("x...");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the right margin; a block over lines and an empty one; a bookmark */
START_TEST (test_margin_and_block)
{
    WEdit *e = open_text ("a long line of text\nshort\n\nmore text here\n");

    edit_options.show_right_margin = TRUE;
    edit_options.word_wrap_line_length = 8;
    edit_execute_key_command (e, CK_Mark, -1);
    edit_execute_key_command (e, CK_Down, -1);
    edit_execute_key_command (e, CK_Down, -1);
    edit_execute_key_command (e, CK_Mark, -1);
    edit_execute_key_command (e, CK_Bookmark, -1);
    redraw ();
    ck_shown ("[B---]");
    ck_shown ("a long line of text");
    ck_shown ("more text here");
    ck_assert (book_mark_query_color (e, 2, EDITOR_BOOKMARK_COLOR));
    edit_options.show_right_margin = FALSE;
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a control character drawn, and the codes of the characters under the cursor */
START_TEST (test_codes)
{
    WEdit *e = open_text ("\x7f\xd0\xb6\xff\n");

    // DEL, a letter of two bytes, a byte that is no UTF-8
    ck_shown ("^?\xd0\xb6.");
    ck_shown ("[127 0x7F]");
    edit_execute_key_command (e, CK_Right, -1);
    redraw ();
    ck_shown ("[  U+0436]");
    edit_execute_key_command (e, CK_Right, -1);
    redraw ();
    ck_shown ("[255 0xFF]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a note of a plugin after the line; the simple status line with its percent */
START_TEST (test_note_and_status)
{
    WEdit *e = open_text ("x = 1\n");

    e->line_notes = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL, g_free);
    g_hash_table_insert (e->line_notes, GINT_TO_POINTER (0), g_strdup ("x: 1"));
    edit_options.simple_statusbar = TRUE;
    redraw ();
    ck_shown ("x = 1  x: 1");
    ck_shown (" 0% [*][X]");
    edit_options.simple_statusbar = FALSE;
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a fold over many lines; the view scrolled to the end of a long line */
START_TEST (test_folds_and_scroll)
{
    GString *text = g_string_new ("f {\n");
    WEdit *e;
    int i;

    for (i = 0; i < 40; i++)
        g_string_append_printf (text, " line %d;\n", i);
    g_string_append (text, "}\n");
    g_string_append_printf (text, "%0300d\n", 7);
    e = open_text (text->str);
    g_string_free (text, TRUE);
    edit_execute_key_command (e, CK_FoldToggle, -1);
    edit_execute_key_command (e, CK_Down, -1);
    edit_execute_key_command (e, CK_End, -1);
    redraw ();
    // the long line after the fold, scrolled to its end
    ck_assert_int_eq (e->buffer.curs_line, 42);
    ck_assert (e->start_col < 0);
    ck_shown ("0000007");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_tabs_and_spaces);
    tcase_add_test (tc_core, test_margin_and_block);
    tcase_add_test (tc_core, test_codes);
    tcase_add_test (tc_core, test_note_and_status);
    tcase_add_test (tc_core, test_folds_and_scroll);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
