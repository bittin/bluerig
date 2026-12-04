/*
   The text area on the screen: a field of several lines, typed into, moved over, marked,
   copied through the clipboard, and clicked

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

#define TEST_SUITE_NAME "/screen/textarea"

#include "tests/mctest.h"

#include "lib/event.h"
#include "lib/event-types.h"
#include "lib/util.h"  // MC_PTR_FREE
#include "lib/widget.h"
#include "lib/widget/textarea.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

static WDialog *dlg;
static WTextArea *area;
/* the clipboard of the test, in place of the file of the user */
static char *clip = NULL;

/* --------------------------------------------------------------------------------------------- */

static gboolean
clip_to_file (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    (void) group;
    (void) name;
    (void) init_data;

    g_free (clip);
    clip = g_strdup ((const char *) data);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
clip_from_file (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    ev_clipboard_text_from_file_t *event_data = (ev_clipboard_text_from_file_t *) data;

    (void) group;
    (void) name;
    (void) init_data;

    *event_data->text = g_strdup (clip);
    event_data->ret = clip != NULL;
    event_data->len = clip != NULL ? strlen (clip) : 0;
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
clip_nothing (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    (void) group;
    (void) name;
    (void) init_data;
    (void) data;

    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (24, 80);
    ck_assert (mc_event_init (NULL));
    ck_assert (
        mc_event_add (MCEVENT_GROUP_CORE, "clipboard_text_to_file", clip_to_file, NULL, NULL));
    ck_assert (
        mc_event_add (MCEVENT_GROUP_CORE, "clipboard_text_from_file", clip_from_file, NULL, NULL));
    ck_assert (
        mc_event_add (MCEVENT_GROUP_CORE, "clipboard_file_to_ext_clip", clip_nothing, NULL, NULL));
    ck_assert (mc_event_add (MCEVENT_GROUP_CORE, "clipboard_file_from_ext_clip", clip_nothing, NULL,
                             NULL));
    dlg = dlg_create (TRUE, 0, 0, 20, 60, WPOS_CENTER, FALSE, dialog_colors, NULL, NULL, NULL,
                      "Text");
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    dlg_run_done (dlg);
    widget_destroy (WIDGET (dlg));
    MC_PTR_FREE (clip);
    (void) mc_event_deinit (NULL);
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */

/* the text area of @lines and @cols with @text, at row 2 and column 4 of the dialog, focused */
static void
area_open (int lines, int cols, const char *text)
{
    area = textarea_new (2, 4, lines, cols, text);
    group_add_widget (GROUP (dlg), area);
    dlg_init (dlg);
}

/* --------------------------------------------------------------------------------------------- */

static void
keys (const int *k)
{
    for (; *k != 0; k++)
        dlg_process_event (dlg, *k, NULL);
}

/* --------------------------------------------------------------------------------------------- */

static void
type (const char *text)
{
    for (; *text != '\0'; text++)
        dlg_process_event (dlg, (unsigned char) *text, NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* the whole text is @want */
#define ck_text(want)                                                                              \
    do                                                                                             \
    {                                                                                              \
        char *text_ = textarea_get_text (area);                                                    \
                                                                                                   \
        ck_assert_str_eq (text_, (want));                                                          \
        g_free (text_);                                                                            \
    }                                                                                              \
    while (0)

/* the cursor on @l at @p */
#define ck_cursor(l, p)                                                                            \
    do                                                                                             \
    {                                                                                              \
        ck_assert_int_eq (area->line, (l));                                                        \
        ck_assert_int_eq (area->point, (p));                                                       \
    }                                                                                              \
    while (0)

/* The row and the column on the screen of a place in the area */
#define AT_X(n) (WIDGET (area)->rect.x + (n))
#define AT_Y(n) (WIDGET (area)->rect.y + (n))

/* @s is on the screen at @row and @col of the area */
#define ck_drawn(s, r, c)                                                                          \
    do                                                                                             \
    {                                                                                              \
        int row_, col_;                                                                            \
                                                                                                   \
        ck_assert_msg (screen_find ((s), &row_, &col_), "not drawn: %s", (s));                     \
        ck_assert_int_eq (row_, AT_Y (r));                                                         \
        ck_assert_int_eq (col_, AT_X (c));                                                         \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */

static void
click (mouse_msg_t msg, int y, int x)
{
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = y;
    event.x = x;
    event.buttons = GPM_B_LEFT;
    WIDGET (area)->mouse_callback (WIDGET (area), msg, &event);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the lines drawn where the area is; what is typed goes in at the cursor, Enter breaks a line */
START_TEST (test_type)
{
    area_open (4, 20, "one\ntwo");
    ck_drawn ("one", 0, 0);
    ck_drawn ("two", 1, 0);
    // the field in the color of a field with the focus
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (0)), CORE_INPUT_COLOR);

    type ("a\nb");
    ck_text ("a\nbone\ntwo");
    ck_cursor (1, 1);
    ck_drawn ("bone", 1, 0);
    ck_drawn ("two", 2, 0);

    // Enter at the end of the text: an empty last line
    keys ((const int[]) { KEY_DOWN, KEY_END, KEY_ENTER, 0 });
    type ("z");
    ck_text ("a\nbone\ntwo\nz");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the arrows over the ends of the lines, Home and End, and their Ctrl keys */
START_TEST (test_move)
{
    area_open (4, 20, "ab\ncd\nef");
    keys ((const int[]) { KEY_RIGHT, KEY_RIGHT, KEY_RIGHT, 0 });
    ck_cursor (1, 0);
    keys ((const int[]) { KEY_LEFT, 0 });
    ck_cursor (0, 2);
    keys ((const int[]) { KEY_DOWN, KEY_DOWN, KEY_DOWN, 0 });
    ck_cursor (2, 2);
    keys ((const int[]) { KEY_HOME, 0 });
    ck_cursor (2, 0);
    // at the start of the text the cursor stays
    keys ((const int[]) { KEY_UP, KEY_UP, KEY_UP, KEY_LEFT, 0 });
    ck_cursor (0, 0);
    keys ((const int[]) { XCTRL ('e'), 0 });
    ck_cursor (0, 2);
    keys ((const int[]) { XCTRL ('n'), XCTRL ('a'), 0 });
    ck_cursor (1, 0);
    keys ((const int[]) { XCTRL ('p'), KEY_C1, 0 });
    ck_cursor (0, 2);
    keys ((const int[]) { KEY_A1, 0 });
    ck_cursor (0, 0);
    // at the end of the text Right stays
    keys ((const int[]) { KEY_NPAGE, KEY_END, KEY_RIGHT, 0 });
    ck_cursor (2, 2);
    keys ((const int[]) { KEY_PPAGE, 0 });
    ck_cursor (0, 2);
    // a key the area has no use for is not taken
    ck_assert_int_eq (send_message (area, NULL, MSG_KEY, KEY_F (5), NULL), MSG_NOT_HANDLED);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Backspace and Del, in a line and over the ends of the lines */
START_TEST (test_delete)
{
    area_open (4, 20, "ab\ncd");
    // nothing before the text, nothing after it
    keys ((const int[]) { KEY_BACKSPACE, 0 });
    ck_text ("ab\ncd");
    keys ((const int[]) { KEY_DOWN, KEY_END, KEY_DC, 0 });
    ck_text ("ab\ncd");

    keys ((const int[]) { KEY_BACKSPACE, 0 });
    ck_text ("ab\nc");
    keys ((const int[]) { KEY_HOME, KEY_BACKSPACE, 0 });
    ck_text ("abc");
    ck_cursor (0, 2);
    keys ((const int[]) { KEY_HOME, KEY_DC, 0 });
    ck_text ("bc");
    keys ((const int[]) { KEY_END, KEY_ENTER, KEY_LEFT, KEY_DC, 0 });
    ck_text ("bc");
    ck_drawn ("bc", 0, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* more lines than the area shows, and a line wider than it: the area scrolls with the cursor */
START_TEST (test_scroll)
{
    area_open (2, 6, "1\n2\n3\nabcdefghij");
    keys ((const int[]) { KEY_DOWN, KEY_DOWN, 0 });
    ck_assert_int_eq (area->top, 1);
    ck_drawn ("2", 0, 0);
    ck_drawn ("3", 1, 0);

    keys ((const int[]) { KEY_DOWN, KEY_END, 0 });
    ck_assert_int_eq (area->top, 2);
    // one column kept for the cursor after the last character
    ck_assert_int_eq (area->left, 5);
    ck_drawn ("fghij", 1, 0);
    // a line shorter than where the area begins shows nothing
    ck_assert (!screen_find ("3", NULL, NULL));

    keys ((const int[]) { KEY_HOME, 0 });
    ck_assert_int_eq (area->left, 0);
    ck_drawn ("abcdef", 1, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Shift and an arrow mark, drawn in the color of a mark; a motion of its own drops it */
START_TEST (test_mark)
{
    char *marked;

    area_open (4, 20, "hello\nworld");
    keys ((const int[]) { KEY_M_SHIFT | KEY_RIGHT, KEY_M_SHIFT | KEY_RIGHT, 0 });
    marked = textarea_get_marked (area);
    ck_assert_str_eq (marked, "he");
    g_free (marked);
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (0)), input_colors[WINPUTC_MARK]);
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (2)), CORE_INPUT_COLOR);

    // over the end of a line
    keys ((const int[]) { KEY_M_SHIFT | KEY_DOWN, 0 });
    marked = textarea_get_marked (area);
    ck_assert_str_eq (marked, "hello\nwo");
    g_free (marked);
    ck_assert_int_eq (screen_color (AT_Y (1), AT_X (0)), input_colors[WINPUTC_MARK]);

    keys ((const int[]) { KEY_LEFT, 0 });
    ck_assert_ptr_null (textarea_get_marked (area));
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (0)), CORE_INPUT_COLOR);

    // the other Shift motions mark as well
    keys ((const int[]) { KEY_M_SHIFT | KEY_HOME, 0 });
    marked = textarea_get_marked (area);
    ck_assert_str_eq (marked, "w");
    g_free (marked);
    keys ((const int[]) { KEY_M_SHIFT | KEY_UP, KEY_M_SHIFT | KEY_END, KEY_M_SHIFT | KEY_LEFT,
                          KEY_M_SHIFT | KEY_PPAGE, KEY_M_SHIFT | KEY_NPAGE, 0 });
    // from where the mark began, on the second line, to where PgDn left the cursor
    marked = textarea_get_marked (area);
    ck_assert_str_eq (marked, "orl");
    g_free (marked);
    // Shift with a key that is no motion types it
    keys ((const int[]) { KEY_M_SHIFT | KEY_F (3), KEY_HOME, 0 });
    ck_text ("hello\nworld");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* what is marked goes away under a character typed over it, Backspace, Del and Enter */
START_TEST (test_mark_replaced)
{
    area_open (4, 20, "hello world");
    keys ((const int[]) { KEY_M_SHIFT | KEY_RIGHT, KEY_M_SHIFT | KEY_RIGHT, 0 });
    type ("J");
    ck_text ("Jllo world");
    keys ((const int[]) { KEY_M_SHIFT | KEY_RIGHT, KEY_BACKSPACE, 0 });
    ck_text ("Jlo world");
    keys ((const int[]) { KEY_M_SHIFT | KEY_RIGHT, KEY_DC, 0 });
    ck_text ("Jo world");
    keys ((const int[]) { KEY_RIGHT, KEY_M_SHIFT | KEY_RIGHT, KEY_ENTER, 0 });
    ck_text ("Jo\nworld");
    ck_cursor (1, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-Insert copies what is marked, Shift-Delete cuts it, Shift-Insert pastes lines */
START_TEST (test_clipboard)
{
    area_open (4, 20, "copy me");
    // nothing marked, nothing copied
    keys ((const int[]) { KEY_M_CTRL | KEY_IC, 0 });
    ck_assert_ptr_null (clip);

    keys ((const int[]) { KEY_M_SHIFT | KEY_END, KEY_M_CTRL | KEY_IC, 0 });
    ck_assert_str_eq (clip, "copy me");
    // the text taken, the mark gone
    ck_assert_ptr_null (textarea_get_marked (area));

    keys (
        (const int[]) { KEY_M_SHIFT | KEY_HOME, KEY_M_SHIFT | KEY_RIGHT, KEY_M_SHIFT | KEY_DC, 0 });
    ck_assert_str_eq (clip, "opy me");
    ck_text ("c");

    // the lines of the clipboard, the returns of other systems dropped
    g_free (clip);
    clip = g_strdup ("x\r\ny");
    keys ((const int[]) { KEY_M_SHIFT | KEY_IC, 0 });
    ck_text ("cx\ny");
    ck_cursor (1, 1);

    // an empty clipboard pastes nothing
    MC_PTR_FREE (clip);
    keys ((const int[]) { KEY_M_SHIFT | KEY_IC, 0 });
    ck_text ("cx\ny");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a letter of two bytes is one letter; a control character is not typed */
START_TEST (test_multibyte)
{
    area_open (4, 20, "");
    type ("\xd0\xb4"
          "a");
    ck_text ("\xd0\xb4"
             "a");
    ck_cursor (0, 2);
    ck_drawn ("\xd0\xb4"
              "a",
              0, 0);
    ck_assert_int_eq (send_message (area, NULL, MSG_KEY, XCTRL ('b'), NULL), MSG_NOT_HANDLED);
    keys ((const int[]) { KEY_LEFT, KEY_BACKSPACE, 0 });
    ck_text ("a");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a click puts the cursor and the focus there, a drag marks, the wheel scrolls */
START_TEST (test_mouse)
{
    WInput *other;
    char *marked;

    area_open (2, 20, "first\nsecond\nthird");
    other = input_new (8, 4, input_colors, 10, "", NULL, INPUT_COMPLETE_NONE);
    group_add_widget (GROUP (dlg), other);
    widget_select (WIDGET (other));
    // without the focus, the field in the color of one that has none
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (0)), CORE_INPUT_UNCHANGED_COLOR);

    click (MSG_MOUSE_DOWN, 1, 2);
    ck_assert (widget_get_state (WIDGET (area), WST_FOCUSED));
    ck_cursor (1, 2);
    click (MSG_MOUSE_DRAG, 1, 5);
    marked = textarea_get_marked (area);
    ck_assert_str_eq (marked, "con");
    g_free (marked);

    click (MSG_MOUSE_SCROLL_DOWN, 0, 0);
    ck_cursor (2, 5);
    ck_assert_int_eq (area->top, 1);
    ck_drawn ("third", 1, 0);
    click (MSG_MOUSE_SCROLL_UP, 0, 0);
    click (MSG_MOUSE_SCROLL_UP, 0, 0);
    ck_assert_int_eq (area->line, 0);
    ck_drawn ("first", 0, 0);
    // another message of the mouse does nothing
    click (MSG_MOUSE_UP, 0, 0);
    ck_assert_int_eq (area->line, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a new size: the cursor kept in what is shown */
START_TEST (test_resize)
{
    WRect r;

    area_open (4, 20, "1\n2\n3\n4");
    keys ((const int[]) { KEY_NPAGE, 0 });
    ck_cursor (3, 0);
    r = WIDGET (area)->rect;
    r.lines = 1;
    ck_assert_int_eq (send_message (area, NULL, MSG_RESIZE, 0, &r), MSG_HANDLED);
    ck_assert_int_eq (area->top, 3);
    widget_draw (WIDGET (area));
    ck_drawn ("4", 0, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_type);
    tcase_add_test (tc_core, test_move);
    tcase_add_test (tc_core, test_delete);
    tcase_add_test (tc_core, test_scroll);
    tcase_add_test (tc_core, test_mark);
    tcase_add_test (tc_core, test_mark_replaced);
    tcase_add_test (tc_core, test_clipboard);
    tcase_add_test (tc_core, test_multibyte);
    tcase_add_test (tc_core, test_mouse);
    tcase_add_test (tc_core, test_resize);

    return mctest_run_all (tc_core);
}
