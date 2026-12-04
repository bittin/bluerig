/*
   The mouse in the editor on the screen: clicks, drags and the wheel in the text, the gutter of
   the line numbers and its folds, the title line of the screen; the commands of the screen of the
   editor: the windows, their list, About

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

#define TEST_SUITE_NAME "/screen/editor_mouse"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "src/editor/editwidget.h"  // struct WEdit
#include "src/editor/editwindow.h"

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

static WEdit *
editor (void)
{
    return edit_find_editor (dlg);
}

/* --------------------------------------------------------------------------------------------- */

/* a file of @text opened in a window of its own */
static WEdit *
open_text (const char *text)
{
    char *path;
    edit_arg_t *arg;

    put ("t.txt", text);
    path = g_build_filename (top, "t.txt", (char *) NULL);
    arg = edit_arg_new (path, 0);
    ck_assert (edit_load_file_from_filename (dlg, arg));
    edit_arg_free (arg);
    g_free (path);
    idle ();
    return editor ();
}

/* --------------------------------------------------------------------------------------------- */

/* the mouse at @row, @col of the window @w */
static void
mouse_on (Widget *w, mouse_msg_t msg, int row, int col, int count)
{
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = row;
    event.x = col;
    event.buttons = GPM_B_LEFT;
    event.count = count;
    w->mouse_callback (w, msg, &event);
    widget_draw (WIDGET (dlg));
}

/* --------------------------------------------------------------------------------------------- */

static void
mouse (mouse_msg_t msg, int row, int col, int count)
{
    mouse_on (WIDGET (editor ()), msg, row, col, count);
}

/* --------------------------------------------------------------------------------------------- */

/* a command as the menu gives it */
static void
cmd (long command)
{
    (void) send_message (dlg, WIDGET (menubar_find (dlg)), MSG_ACTION, command, NULL);
    idle ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

#define T_ESC "\033\033"

/* a click puts the cursor there, a drag marks the text, double and triple clicks a word and a
   line; the wheel scrolls up, down and sideways */
START_TEST (test_click_and_drag)
{
    WEdit *e = open_text ("one two\nthree four\nfive\n");
    int fs = EDIT_WINDOW (e)->fullscreen != 0 ? 0 : 1;

    mouse (MSG_MOUSE_DOWN, 1 + fs, 2 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_UP, 1 + fs, 2 + fs, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs_line, 1);
    ck_assert_int_eq (e->buffer.curs1, 10);

    mouse (MSG_MOUSE_DOWN, 0 + fs, 0 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_DRAG, 0 + fs, 3 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_DRAG, 2 + fs, 2 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_UP, 2 + fs, 2 + fs, GPM_SINGLE);
    ck_assert_int_eq (e->mark1, 0);
    ck_assert_int_eq (e->mark2, 21);

    mouse (MSG_MOUSE_CLICK, 0 + fs, 5 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_DOWN, 0 + fs, 5 + fs, GPM_DOUBLE);
    mouse (MSG_MOUSE_UP, 0 + fs, 5 + fs, GPM_DOUBLE);
    mouse (MSG_MOUSE_DOWN, 1 + fs, 1 + fs, GPM_TRIPLE);
    mouse (MSG_MOUSE_UP, 1 + fs, 1 + fs, GPM_TRIPLE);
    ck_assert_int_eq (e->buffer.curs_line, 1);

    // past the end of a short line: the cursor stays at its end, or goes there when it may
    mouse (MSG_MOUSE_CLICK, 2 + fs, 30 + fs, GPM_SINGLE);
    mouse (MSG_MOUSE_DOWN, 2 + fs, 30 + fs, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs1, 23);
    edit_options.cursor_beyond_eol = TRUE;
    mouse (MSG_MOUSE_DOWN, 2 + fs, 30 + fs, GPM_SINGLE);
    ck_assert_int_eq (e->over_col, 26);
    mouse (MSG_MOUSE_DOWN, 2 + fs, 1 + fs, GPM_SINGLE);
    ck_assert_int_eq (e->over_col, 0);
    edit_options.cursor_beyond_eol = FALSE;
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the wheel: up, down, left and right */
START_TEST (test_wheel)
{
    GString *text = g_string_new ("");

    // a line wider than the screen in the view
    g_string_append_printf (text, "%0200d\n", 0);
    WEdit *e;
    int i;

    for (i = 0; i < 100; i++)
        g_string_append_printf (text, "%d %s\n", i, "");

    e = open_text (text->str);
    g_string_free (text, TRUE);
    mouse (MSG_MOUSE_SCROLL_RIGHT, 1, 1, GPM_SINGLE);
    ck_assert_int_eq (e->start_col, -8);
    mouse (MSG_MOUSE_SCROLL_LEFT, 1, 1, GPM_SINGLE);
    ck_assert_int_eq (e->start_col, 0);
    mouse (MSG_MOUSE_SCROLL_DOWN, 1, 1, GPM_SINGLE);
    mouse (MSG_MOUSE_SCROLL_DOWN, 1, 1, GPM_SINGLE);
    ck_assert_int_eq (e->start_line, 4);
    mouse (MSG_MOUSE_SCROLL_UP, 1, 1, GPM_SINGLE);
    ck_assert_int_eq (e->start_line, 2);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the gutter of the line numbers: a click on a line with a bracket folds it, a click on the fold
   unfolds it; a click in the text under a fold, before its bracket and after it */
START_TEST (test_gutter_folds)
{
    WEdit *e = open_text ("f {\n a;\n b;\n}\nx\n");
    int fs = EDIT_WINDOW (e)->fullscreen != 0 ? 0 : 1;
    const int text_x = fs + LINE_STATE_WIDTH;

    cmd (CK_ShowNumbers);
    mouse (MSG_MOUSE_DOWN, 0 + fs, fs, GPM_SINGLE);
    ck_assert_ptr_nonnull (e->folds);
    // the line under the fold is the one after it
    mouse (MSG_MOUSE_DOWN, 1 + fs, text_x, GPM_SINGLE);
    mouse (MSG_MOUSE_UP, 1 + fs, text_x, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs_line, 4);
    mouse (MSG_MOUSE_DOWN, 0 + fs, text_x, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs_line, 0);
    mouse (MSG_MOUSE_DOWN, 0 + fs, text_x + 2, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs1, 2);
    mouse (MSG_MOUSE_DOWN, 0 + fs, text_x + 20, GPM_SINGLE);
    ck_assert_int_eq (e->buffer.curs1, 2);
    edit_options.cursor_beyond_eol = TRUE;
    mouse (MSG_MOUSE_DOWN, 0 + fs, text_x + 20, GPM_SINGLE);
    ck_assert_int_eq (e->over_col, 18);
    mouse (MSG_MOUSE_DOWN, 0 + fs, text_x + 3, GPM_SINGLE);
    ck_assert_int_eq (e->over_col, 0);
    edit_options.cursor_beyond_eol = FALSE;

    // the gutter on the fold: unfolded; on a line with no bracket: nothing
    mouse (MSG_MOUSE_DOWN, 0 + fs, fs, GPM_SINGLE);
    ck_assert_ptr_null (e->folds);
    mouse (MSG_MOUSE_DOWN, 4 + fs, fs, GPM_SINGLE);
    ck_assert_ptr_null (e->folds);
    cmd (CK_ShowNumbers);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the title line of the screen: the menu, and on a window as big as the screen its buttons:
   back to its size, and closed */
START_TEST (test_title_line)
{
    WEdit *e = open_text ("text\n");
    WEditWindow *win = EDIT_WINDOW (e);

    if (win->fullscreen == 0)
        cmd (CK_WindowFullscreen);
    ck_assert (win->fullscreen != 0);
    mouse_on (WIDGET (dlg), MSG_MOUSE_DOWN, 0, SCREEN_COLS - 5, GPM_SINGLE);
    ck_assert (win->fullscreen == 0);
    cmd (CK_WindowFullscreen);
    mouse_on (WIDGET (dlg), MSG_MOUSE_DOWN, 0, SCREEN_COLS - 2, GPM_SINGLE);
    ck_assert_ptr_ne (editor (), e);

    // elsewhere: the menu, left with Esc
    mouse_on (WIDGET (dlg), MSG_MOUSE_DOWN, 0, 3, GPM_SINGLE);
    ck_assert (widget_get_state (WIDGET (menubar_find (dlg)), WST_FOCUSED));
    key (ESC_CHAR);
    key (ESC_CHAR);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the scrollbars of a window not as big as the screen move its text */
START_TEST (test_scrollbars)
{
    GString *text = g_string_new ("");

    // a line wider than the screen in the view
    g_string_append_printf (text, "%0200d\n", 0);
    WEdit *e;
    WEditWindow *win;
    int i;

    for (i = 0; i < 100; i++)
        g_string_append_printf (text, "%d %s\n", i, "");

    e = open_text (text->str);
    g_string_free (text, TRUE);
    win = EDIT_WINDOW (e);
    if (win->fullscreen != 0)
        cmd (CK_WindowFullscreen);
    ck_assert_ptr_nonnull (win->vbar);
    scrollbar_set_range (win->hbar, 200, 10, 4);
    (void) send_message (win, WIDGET (win->hbar), MSG_NOTIFY, 0, NULL);
    ck_assert_int_eq (e->start_col, -4);
    scrollbar_set_range (win->vbar, 101, 10, 10);
    (void) send_message (win, WIDGET (win->vbar), MSG_NOTIFY, 0, NULL);
    ck_assert_int_eq (e->start_line, 10);
    scrollbar_set_range (win->vbar, 101, 10, 5);
    (void) send_message (win, WIDGET (win->vbar), MSG_NOTIFY, 0, NULL);
    ck_assert_int_eq (e->start_line, 5);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the commands of the screen: a new window, the next and the one before, their tabs, the list of
   them, sticky windows, moved and given up, About, the setup saved */
START_TEST (test_window_commands)
{
    WEdit *first = open_text ("first\n");
    WEdit *second;
    WEditWindow *win;
    char *ini;

    cmd (CK_EditNew);
    second = editor ();
    ck_assert_ptr_ne (second, first);
    cmd (CK_WindowNext);
    cmd (CK_WindowPrev);
    cmd (CK_WindowTabNext);
    cmd (CK_WindowTabPrev);

    answer ("t.txt", T_DOWN T_ENTER);
    cmd (CK_WindowList);
    ck_assert (answered ());

    cmd (CK_WindowSticky);
    ck_assert (edit_options.sticky_windows);
    cmd (CK_WindowSticky);

    // moved, the move given up: the window back where it was
    win = EDIT_WINDOW (editor ());
    if (win->fullscreen != 0)
        cmd (CK_WindowFullscreen);
    cmd (CK_WindowMove);
    ck_assert (win->drag_state != EDIT_WINDOW_DRAG_NONE);
    cmd (CK_Cancel);
    ck_assert (win->drag_state == EDIT_WINDOW_DRAG_NONE);

    answer ("About", T_ENTER);
    cmd (CK_About);
    ck_assert (answered ());

    cmd (CK_Shell);
    answer ("Setup saved", T_ENTER);
    cmd (CK_SaveSetup);
    ck_assert (answered ());
    ini = mc_config_get_full_path (MC_CONFIG_FILE);
    ck_assert (g_file_test (ini, G_FILE_TEST_IS_REGULAR));
    g_free (ini);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keys of a character of more than one byte: whole, broken, not printable */
START_TEST (test_multibyte_keys)
{
    WEdit *e = editor ();

    type ("\xd0\xb6");
    ck_assert_int_eq (e->buffer.size, 2);
    // a byte of a start, then no byte to follow it
    type ("\xd0"
          "a");
    // the byte of the start kept, the key that broke it typed too
    ck_assert_int_eq (e->buffer.size, 4);
    ck_assert_int_eq (edit_buffer_get_byte (&e->buffer, 3), 'a');
    // NEL: no character to show
    type ("\xc2\x85");
    ck_assert_int_eq (e->buffer.size, 5);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_click_and_drag);
    tcase_add_test (tc_core, test_wheel);
    tcase_add_test (tc_core, test_gutter_folds);
    tcase_add_test (tc_core, test_title_line);
    tcase_add_test (tc_core, test_scrollbars);
    tcase_add_test (tc_core, test_window_commands);
    tcase_add_test (tc_core, test_multibyte_keys);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
