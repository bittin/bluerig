/*
   The table on the screen: its rows moved over by keys, commands and the mouse, its check and
   choice columns, its columns scrolled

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

#define TEST_SUITE_NAME "/screen/table"

#include "tests/mctest.h"

#include "lib/keybind.h"
#include "lib/widget.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

#define NROWS 20

static WDialog *dlg;
static WTable *table;
/* the data of the table: a name, a mark, a choice of three */
static int nrows = NROWS;
static gboolean checked[NROWS];
static int choice[NROWS];
static char cell[32];
/* what the dialog was told by the table */
static int enters, changes;
/* what the table asked for before it drew */
static int prefetch_first, prefetch_count;

/* --------------------------------------------------------------------------------------------- */

static int
get_nrows (const void *data)
{
    (void) data;
    return nrows;
}

/* --------------------------------------------------------------------------------------------- */

static const char *
get_text (const void *data, int row, int col)
{
    static const char *const choices[] = { "low", "mid", "high" };

    (void) data;
    switch (col)
    {
    case 0:
        g_snprintf (cell, sizeof (cell), "row%02d", row);
        break;
    case 2:
        g_strlcpy (cell, choices[choice[row]], sizeof (cell));
        break;
    default:
        g_snprintf (cell, sizeof (cell), "col%d-%02d", col, row);
        break;
    }
    return cell;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
get_checked (const void *data, int row, int col)
{
    (void) data;
    (void) col;
    return checked[row];
}

/* --------------------------------------------------------------------------------------------- */

static void
set_checked (void *data, int row, int col, gboolean val)
{
    (void) data;
    (void) col;
    checked[row] = val;
}

/* --------------------------------------------------------------------------------------------- */

static void
cycle_choice (void *data, int row, int col, int dir)
{
    (void) data;
    (void) col;
    choice[row] = (choice[row] + dir + 3) % 3;
}

/* --------------------------------------------------------------------------------------------- */

static void
prefetch (void *data, int first, int count)
{
    (void) data;
    prefetch_first = first;
    prefetch_count = count;
}

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
dlg_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    if (msg == MSG_NOTIFY && sender == WIDGET (table))
    {
        if (parm == CK_Enter)
            enters++;
        else
            changes++;
        return MSG_HANDLED;
    }
    return dlg_default_callback (w, sender, msg, parm, data);
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (24, 80);
    dlg = dlg_create (TRUE, 0, 0, 20, 60, WPOS_CENTER, FALSE, dialog_colors, dlg_callback, NULL,
                      NULL, "Table");
    nrows = NROWS;
    memset (checked, 0, sizeof (checked));
    memset (choice, 0, sizeof (choice));
    enters = changes = 0;
    prefetch_first = prefetch_count = -1;
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    dlg_run_done (dlg);
    widget_destroy (WIDGET (dlg));
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */

/* a table of @lines at row 2 and column 2 of the dialog, 40 wide, of the columns @defs */
static void
table_open (int lines, int ncols, const table_column_def_t *defs)
{
    table_datasource_t ds = { get_nrows, get_text, get_checked, set_checked, NULL, cycle_choice };

    table = table_new (2, 2, lines, 40, ncols, defs);
    table_set_datasource (table, ds);
    table->scrollbar = TRUE;
    group_add_widget (GROUP (dlg), table);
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
mouse (mouse_msg_t msg, int y, int x, int count)
{
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = y;
    event.x = x;
    event.buttons = GPM_B_LEFT;
    event.count = count;
    WIDGET (table)->mouse_callback (WIDGET (table), msg, &event);
}

/* --------------------------------------------------------------------------------------------- */

/* The row and the column on the screen of a place in the table */
#define AT_X(n) (WIDGET (table)->rect.x + (n))
#define AT_Y(n) (WIDGET (table)->rect.y + (n))

static const table_column_def_t text_cols[] = {
    { 10, J_LEFT, TABLE_COL_TEXT },
    { 10, J_LEFT, TABLE_COL_TEXT },
};

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the arrows go round, Home and End, the pages; the row of the cursor in the color of a row chosen
 */
START_TEST (test_keys)
{
    int row;

    table_open (5, 2, text_cols);
    ck_assert (screen_find ("row00", &row, NULL));
    ck_assert_int_eq (row, AT_Y (0));
    ck_assert_int_eq (screen_color (AT_Y (0), AT_X (1)), dialog_colors[DLG_COLOR_SELECTED_FOCUS]);
    ck_assert_int_eq (screen_color (AT_Y (1), AT_X (1)), dialog_colors[DLG_COLOR_NORMAL]);

    keys ((const int[]) { KEY_UP, 0 });
    ck_assert_int_eq (table_get_current (table), NROWS - 1);
    ck_assert (screen_find ("row19", NULL, NULL));
    ck_assert (!screen_find ("row00", NULL, NULL));
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert_int_eq (table_get_current (table), 0);
    keys ((const int[]) { KEY_NPAGE, 0 });
    ck_assert_int_eq (table_get_current (table), 4);
    keys ((const int[]) { KEY_END, KEY_PPAGE, 0 });
    ck_assert_int_eq (table_get_current (table), 15);
    keys ((const int[]) { KEY_HOME, 0 });
    ck_assert_int_eq (table_get_current (table), 0);
    ck_assert_int_gt (changes, 0);

    // Enter told to the dialog; a key the table has no use for is not taken
    keys ((const int[]) { '\n', 0 });
    ck_assert_int_eq (enters, 1);
    ck_assert_int_eq (send_message (table, NULL, MSG_KEY, KEY_LEFT, NULL), MSG_NOT_HANDLED);
    ck_assert_int_eq (send_message (table, NULL, MSG_KEY, ' ', NULL), MSG_NOT_HANDLED);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the commands of the keymap move the same way */
START_TEST (test_commands)
{
    table_open (5, 2, text_cols);
    ck_assert_int_eq (send_message (table, NULL, MSG_ACTION, CK_Up, NULL), MSG_HANDLED);
    ck_assert_int_eq (table_get_current (table), NROWS - 1);
    (void) send_message (table, NULL, MSG_ACTION, CK_Down, NULL);
    ck_assert_int_eq (table_get_current (table), 0);
    (void) send_message (table, NULL, MSG_ACTION, CK_PageDown, NULL);
    ck_assert_int_eq (table_get_current (table), 4);
    (void) send_message (table, NULL, MSG_ACTION, CK_Bottom, NULL);
    ck_assert_int_eq (table_get_current (table), NROWS - 1);
    (void) send_message (table, NULL, MSG_ACTION, CK_PageUp, NULL);
    ck_assert_int_eq (table_get_current (table), 15);
    (void) send_message (table, NULL, MSG_ACTION, CK_Top, NULL);
    ck_assert_int_eq (table_get_current (table), 0);
    (void) send_message (table, NULL, MSG_ACTION, CK_Enter, NULL);
    ck_assert_int_eq (enters, 1);
    ck_assert_int_eq (send_message (table, NULL, MSG_ACTION, CK_Help, NULL), MSG_NOT_HANDLED);

    // Enter as the hotkey of the focused table goes to it, not to the default button
    ck_assert_int_eq (send_message (table, NULL, MSG_HOTKEY, '\n', NULL), MSG_HANDLED);
    ck_assert_int_eq (enters, 2);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with no rows nothing moves */
START_TEST (test_empty)
{
    nrows = 0;
    table_open (5, 2, text_cols);
    ck_assert_int_eq (send_message (table, NULL, MSG_KEY, KEY_DOWN, NULL), MSG_NOT_HANDLED);
    ck_assert_int_eq (send_message (table, NULL, MSG_ACTION, CK_Down, NULL), MSG_NOT_HANDLED);
    mouse (MSG_MOUSE_DOWN, 1, 2, GPM_SINGLE);
    mouse (MSG_MOUSE_SCROLL_DOWN, 0, 0, 0);
    ck_assert_int_eq (table_get_current (table), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a check column: the space turns the mark of the row over */
START_TEST (test_check)
{
    static const table_column_def_t cols[] = {
        { 3, J_LEFT, TABLE_COL_CHECK },
        { 10, J_LEFT, TABLE_COL_TEXT },
    };

    table_open (5, 2, cols);
    ck_assert (screen_find ("[ ]", NULL, NULL));
    keys ((const int[]) { KEY_DOWN, ' ', 0 });
    ck_assert (checked[1]);
    ck_assert (screen_find ("[x]", NULL, NULL));
    keys ((const int[]) { ' ', 0 });
    ck_assert (!checked[1]);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with a choice column, Left and Right go over the columns that act, the space acts on that one */
START_TEST (test_choice)
{
    static const table_column_def_t cols[] = {
        { 3, J_LEFT, TABLE_COL_CHECK },
        { 10, J_LEFT, TABLE_COL_TEXT },
        { 6, J_LEFT, TABLE_COL_CHOICE },
    };

    table_open (5, 3, cols);
    ck_assert (screen_find ("low", NULL, NULL));
    keys ((const int[]) { KEY_RIGHT, ' ', 0 });
    ck_assert_int_eq (table->current_col, 2);
    ck_assert_int_eq (choice[0], 1);
    ck_assert (screen_find ("mid", NULL, NULL));
    // no column that acts beyond the last
    keys ((const int[]) { KEY_RIGHT, ' ', 0 });
    ck_assert_int_eq (table->current_col, 2);
    ck_assert_int_eq (choice[0], 2);

    keys ((const int[]) { KEY_LEFT, ' ', 0 });
    ck_assert_int_eq (table->current_col, 0);
    ck_assert (checked[0]);
    ck_assert_int_eq (choice[0], 2);

    // a text column under the column cursor takes no space
    table->current_col = 1;
    ck_assert_int_eq (send_message (table, NULL, MSG_KEY, ' ', NULL), MSG_NOT_HANDLED);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* columns wider than the table scroll with Left and Right, by half of them with Ctrl */
START_TEST (test_scroll_columns)
{
    static const table_column_def_t cols[] = {
        { 12, J_LEFT, TABLE_COL_TEXT }, { 12, J_LEFT, TABLE_COL_TEXT },
        { 12, J_LEFT, TABLE_COL_TEXT }, { 12, J_LEFT, TABLE_COL_TEXT },
        { 12, J_LEFT, TABLE_COL_TEXT }, { 12, J_LEFT, TABLE_COL_TEXT },
    };

    table_open (5, 6, cols);
    table_set_scroll_columns (table, TRUE);
    ck_assert (screen_find ("row00", NULL, NULL));
    keys ((const int[]) { KEY_RIGHT, 0 });
    ck_assert_int_eq (table_get_first_column (table), 1);
    widget_draw (WIDGET (table));
    ck_assert (!screen_find ("row00", NULL, NULL));
    ck_assert (screen_find ("col1-00", NULL, NULL));
    keys ((const int[]) { KEY_M_CTRL | KEY_RIGHT, KEY_M_CTRL | KEY_RIGHT, 0 });
    ck_assert_int_gt (table_get_first_column (table), 1);
    // no further than the last columns fit
    keys ((const int[]) { KEY_M_CTRL | KEY_RIGHT, KEY_M_CTRL | KEY_RIGHT, KEY_RIGHT, 0 });
    ck_assert_int_lt (table_get_first_column (table), 6);
    keys ((const int[]) { KEY_M_CTRL | KEY_LEFT, KEY_M_CTRL | KEY_LEFT, KEY_LEFT, KEY_LEFT, 0 });
    ck_assert_int_eq (table_get_first_column (table), 0);

    keys ((const int[]) { KEY_RIGHT, 0 });
    table_set_scroll_columns (table, FALSE);
    ck_assert_int_eq (table_get_first_column (table), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the rows to draw asked for before they are drawn */
START_TEST (test_prefetch)
{
    table_open (5, 2, text_cols);
    table_set_prefetch (table, prefetch);
    widget_draw (WIDGET (table));
    ck_assert_int_eq (prefetch_first, 0);
    ck_assert_int_eq (prefetch_count, 5);
    keys ((const int[]) { KEY_END, 0 });
    ck_assert_int_eq (prefetch_first, 15);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a click puts the cursor on a row, the wheel steps, a double click is Enter, a drag moves */
START_TEST (test_mouse)
{
    table_open (5, 2, text_cols);
    mouse (MSG_MOUSE_DOWN, 3, 2, GPM_SINGLE);
    ck_assert_int_eq (table_get_current (table), 3);
    mouse (MSG_MOUSE_SCROLL_DOWN, 0, 0, 0);
    ck_assert_int_eq (table_get_current (table), 4);
    mouse (MSG_MOUSE_SCROLL_UP, 0, 0, 0);
    mouse (MSG_MOUSE_SCROLL_UP, 0, 0, 0);
    ck_assert_int_eq (table_get_current (table), 2);
    mouse (MSG_MOUSE_CLICK, 2, 2, GPM_DOUBLE);
    ck_assert_int_eq (enters, 1);
    mouse (MSG_MOUSE_CLICK, 2, 2, GPM_SINGLE);
    ck_assert_int_eq (enters, 1);
    mouse (MSG_MOUSE_DRAG, 4, 2, 0);
    ck_assert_int_eq (table_get_current (table), 4);
    // the wheel does not go round
    mouse (MSG_MOUSE_DOWN, 0, 2, GPM_SINGLE);
    mouse (MSG_MOUSE_SCROLL_UP, 0, 0, 0);
    ck_assert_int_eq (table_get_current (table), 0);
    mouse (MSG_MOUSE_UP, 0, 2, 0);
    ck_assert_int_eq (table_get_current (table), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the last column is the scrollbar's: a click below its thumb pages the rows */
START_TEST (test_scrollbar)
{
    table_open (5, 2, text_cols);
    mouse (MSG_MOUSE_DOWN, 4, WIDGET (table)->rect.cols - 1, GPM_SINGLE);
    mouse (MSG_MOUSE_UP, 4, WIDGET (table)->rect.cols - 1, GPM_SINGLE);
    ck_assert_int_gt (table->top, 0);
    // the cursor kept among the rows shown
    ck_assert_int_ge (table_get_current (table), table->top);
    ck_assert_int_lt (table_get_current (table), table->top + 5);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a smaller table keeps its cursor shown */
START_TEST (test_resize)
{
    WRect r;

    table_open (8, 2, text_cols);
    keys ((const int[]) { KEY_NPAGE, 0 });
    ck_assert_int_eq (table_get_current (table), 7);
    r = WIDGET (table)->rect;
    r.lines = 3;
    widget_set_size_rect (WIDGET (table), &r);
    ck_assert_int_ge (table_get_current (table), table->top);
    ck_assert_int_lt (table_get_current (table), table->top + 3);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_keys);
    tcase_add_test (tc_core, test_commands);
    tcase_add_test (tc_core, test_empty);
    tcase_add_test (tc_core, test_check);
    tcase_add_test (tc_core, test_choice);
    tcase_add_test (tc_core, test_scroll_columns);
    tcase_add_test (tc_core, test_prefetch);
    tcase_add_test (tc_core, test_mouse);
    tcase_add_test (tc_core, test_scrollbar);
    tcase_add_test (tc_core, test_resize);

    return mctest_run_all (tc_core);
}
