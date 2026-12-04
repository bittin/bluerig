/*
   A list box on the screen: its quick search, its entries deleted, chosen by digits, hotkeys and
   the mouse, and added where they are asked for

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

#define TEST_SUITE_NAME "/screen/listbox"

#include "tests/mctest.h"

#include "lib/keybind.h"
#include "lib/widget.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

static const char *fruits[] = {
    "apple", "banana", "cherry", "date", "elder", "fig", "grape", "mango", "orange", "\xd1\x91lka",
};

static WDialog *dlg;
static WListbox *list;
/* the commands the list told the dialog, and how many times the selection moved */
static long told;
static int moves;
/* what the action of the list answers */
static lcback_ret_t action;
static int actions;

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
dlg_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    if (msg == MSG_NOTIFY && sender == WIDGET (list))
    {
        if (parm == 0)
        {
            moves++;
            return MSG_HANDLED;
        }
        told = parm;
        return MSG_HANDLED;
    }
    return dlg_default_callback (w, sender, msg, parm, data);
}

/* --------------------------------------------------------------------------------------------- */

static lcback_ret_t
list_action (WListbox *l)
{
    (void) l;
    actions++;
    return action;
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (24, 80);
    dlg = dlg_create (TRUE, 0, 0, 20, 60, WPOS_CENTER, FALSE, dialog_colors, dlg_callback, NULL,
                      NULL, "List");
    told = 0;
    moves = 0;
    action = LISTBOX_CONT;
    actions = 0;
    mc_global.widget.confirm_history_cleanup = FALSE;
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

#define AT_X(n) (WIDGET (dlg)->rect.x + (n))
#define AT_Y(n) (WIDGET (dlg)->rect.y + (n))

/* A list of the fruits at row 2 of the dialog, @lines high */
static void
list_open (int lines, gboolean deletable)
{
    size_t i;

    list = listbox_new (2, 4, lines, 20, deletable, list_action);
    for (i = 0; i < G_N_ELEMENTS (fruits); i++)
        listbox_add_item (list, LISTBOX_APPEND_AT_END, 0, fruits[i], NULL, FALSE);
    group_add_widget (GROUP (dlg), list);
    group_add_widget (GROUP (dlg), button_new (16, 4, B_CANCEL, NORMAL_BUTTON, "&Quit", NULL));
    dlg_init (dlg);
    widget_select (WIDGET (list));
}

/* --------------------------------------------------------------------------------------------- */

static const char *
current (void)
{
    char *text = NULL;

    listbox_get_current (list, &text, NULL);
    return text;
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
mouse (mouse_msg_t msg, int row, int count)
{
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = row;
    event.x = 2;
    event.buttons = GPM_B_LEFT;
    event.count = count;
    WIDGET (list)->mouse_callback (WIDGET (list), msg, &event);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Ctrl-s searches as letters are typed, on the last line; again goes to the next match; a letter
   of no match is not taken; Esc leaves the search */
START_TEST (test_search)
{
    int row;

    list_open (5, FALSE);
    list->quick_search = TRUE;
    keys ((const int[]) { XCTRL ('s'), 0 });
    ck_assert_ptr_nonnull (list->search);
    ck_assert (screen_find ("/", &row, NULL));
    ck_assert_int_eq (row, AT_Y (2 + 4));
    // the last line is the search's: four entries above it
    ck_assert (screen_find ("date", NULL, NULL));
    ck_assert (!screen_find ("elder", NULL, NULL));

    keys ((const int[]) { 'a', 'n', 0 });
    ck_assert_str_eq (current (), "banana");
    ck_assert (screen_find ("/an", NULL, NULL));
    keys ((const int[]) { XCTRL ('s'), 0 });
    ck_assert_str_eq (current (), "mango");
    keys ((const int[]) { XCTRL ('s'), 0 });
    ck_assert_str_eq (current (), "orange");
    keys ((const int[]) { XCTRL ('s'), 0 });
    ck_assert_str_eq (current (), "banana");
    // no fruit has "anz": the letter is not taken
    keys ((const int[]) { 'z', 0 });
    ck_assert_str_eq (list->search->str, "an");
    keys ((const int[]) { KEY_BACKSPACE, KEY_BACKSPACE, KEY_BACKSPACE, 0 });
    ck_assert_str_eq (list->search->str, "");
    // a letter of two bytes, given one byte at a time
    keys ((const int[]) { 0xd1, 0 });
    ck_assert_str_eq (list->search->str, "");
    keys ((const int[]) { 0x91, 0 });
    ck_assert_str_eq (list->search->str, "\xd1\x91");
    ck_assert_str_eq (current (), fruits[9]);
    keys ((const int[]) { ESC_CHAR, 0 });
    ck_assert_ptr_null (list->search);
    ck_assert (!screen_find ("/", NULL, NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* any other key leaves the search and does what it does; with no quick search Ctrl-s is not the
   list's; losing the focus or a click leaves the search too */
START_TEST (test_search_leave)
{
    list_open (5, FALSE);
    list->quick_search = TRUE;
    keys ((const int[]) { XCTRL ('s'), 'g', KEY_DOWN, 0 });
    ck_assert_ptr_null (list->search);
    ck_assert_str_eq (current (), "grape");

    keys ((const int[]) { XCTRL ('s'), 0 });
    ck_assert_ptr_nonnull (list->search);
    mouse (MSG_MOUSE_DOWN, 1, GPM_SINGLE);
    ck_assert_ptr_null (list->search);

    keys ((const int[]) { XCTRL ('s'), 0 });
    send_message (list, NULL, MSG_UNFOCUS, 0, NULL);
    ck_assert_ptr_null (list->search);

    list->quick_search = FALSE;
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Search, NULL), MSG_NOT_HANDLED);
    ck_assert_ptr_null (list->search);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Up from the first goes to the last, Down from the last to the first; the pages; a digit goes to
   that entry */
START_TEST (test_moves)
{
    list_open (4, FALSE);
    keys ((const int[]) { KEY_UP, 0 });
    ck_assert_str_eq (current (), fruits[9]);
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert_str_eq (current (), "apple");
    keys ((const int[]) { KEY_NPAGE, 0 });
    ck_assert_str_eq (current (), "date");
    keys ((const int[]) { KEY_NPAGE, KEY_NPAGE, KEY_NPAGE, 0 });
    ck_assert_str_eq (current (), fruits[9]);
    keys ((const int[]) { KEY_PPAGE, 0 });
    ck_assert_str_eq (current (), "grape");
    keys ((const int[]) { KEY_PPAGE, KEY_PPAGE, KEY_PPAGE, 0 });
    ck_assert_str_eq (current (), "apple");
    keys ((const int[]) { '5', 0 });
    ck_assert_str_eq (current (), "fig");
    ck_assert (screen_find ("fig", NULL, NULL));
    ck_assert (moves > 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter and F4 are told to the dialog */
START_TEST (test_notify)
{
    list_open (4, FALSE);
    keys ((const int[]) { '\n', 0 });
    ck_assert_int_eq (told, CK_Enter);
    keys ((const int[]) { KEY_F (4), 0 });
    ck_assert_int_eq (told, CK_Edit);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Del and d delete in a list that lets them, the last row scrolled back; Shift-Del clears it
   once asked;
   a list that does not let them keeps its entries */
START_TEST (test_delete)
{
    list_open (4, TRUE);
    keys ((const int[]) { KEY_DC, 0 });
    ck_assert_int_eq (listbox_get_length (list), 9);
    ck_assert_str_eq (current (), "banana");
    keys ((const int[]) { 'd', 0 });
    ck_assert_str_eq (current (), "cherry");
    keys ((const int[]) { KEY_END, 0 });
    ck_assert_int_gt (list->top, 0);
    {
        const int top = list->top;

        keys ((const int[]) { KEY_DC, 0 });
        ck_assert_int_eq (list->top, top - 1);
    }
    ck_assert_str_eq (current (), "orange");
    ck_assert (!screen_find ("\xd1\x91lka", NULL, NULL));

    // the question answered Yes
    mc_global.widget.confirm_history_cleanup = TRUE;
    screen_type ("\r");
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Clear, NULL), MSG_HANDLED);
    ck_assert (listbox_is_empty (list));
    // nothing to act on an empty list
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Down, NULL), MSG_NOT_HANDLED);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_keep)
{
    list_open (4, FALSE);
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Delete, NULL), MSG_NOT_HANDLED);
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Clear, NULL), MSG_NOT_HANDLED);
    ck_assert_int_eq (listbox_get_length (list), 10);
    ck_assert_int_eq (send_message (list, NULL, MSG_ACTION, CK_Undo, NULL), MSG_NOT_HANDLED);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the hotkey of an entry selects it and acts: the dialog closed when the action says done */
START_TEST (test_hotkeys)
{
    list = listbox_new (2, 4, 4, 20, FALSE, list_action);
    listbox_add_item (list, LISTBOX_APPEND_AT_END, 'x', "x-ray", NULL, FALSE);
    listbox_add_item (list, LISTBOX_APPEND_AT_END, 'y', "yak", NULL, FALSE);
    group_add_widget (GROUP (dlg), button_new (16, 4, B_CANCEL, NORMAL_BUTTON, "&Quit", NULL));
    group_add_widget (GROUP (dlg), list);
    dlg_init (dlg);
    widget_select (WIDGET (list));

    ck_assert_int_eq (send_message (list, NULL, MSG_HOTKEY, 'y', NULL), MSG_HANDLED);
    ck_assert_str_eq (current (), "yak");
    ck_assert_int_eq (actions, 1);
    ck_assert (widget_get_state (WIDGET (dlg), WST_ACTIVE));
    ck_assert_int_eq (send_message (list, NULL, MSG_HOTKEY, 'z', NULL), MSG_NOT_HANDLED);

    action = LISTBOX_DONE;
    ck_assert_int_eq (send_message (list, NULL, MSG_HOTKEY, 'x', NULL), MSG_HANDLED);
    ck_assert_str_eq (current (), "x-ray");
    ck_assert_int_eq (dlg->ret_value, B_ENTER);
    ck_assert (widget_get_state (WIDGET (dlg), WST_CLOSED));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a click selects the entry of its row, the wheel moves without going round, a drag follows, a
   double click acts */
START_TEST (test_mouse)
{
    list_open (4, FALSE);
    mouse (MSG_MOUSE_DOWN, 2, GPM_SINGLE);
    ck_assert_str_eq (current (), "cherry");
    mouse (MSG_MOUSE_SCROLL_UP, 0, GPM_SINGLE);
    mouse (MSG_MOUSE_SCROLL_UP, 0, GPM_SINGLE);
    mouse (MSG_MOUSE_SCROLL_UP, 0, GPM_SINGLE);
    ck_assert_str_eq (current (), "apple");
    mouse (MSG_MOUSE_DRAG, 3, GPM_SINGLE);
    ck_assert_str_eq (current (), "date");
    keys ((const int[]) { KEY_END, 0 });
    mouse (MSG_MOUSE_SCROLL_DOWN, 0, GPM_SINGLE);
    ck_assert_str_eq (current (), fruits[9]);
    // a row below the last entry gives the last
    mouse (MSG_MOUSE_DOWN, 3, GPM_SINGLE);
    ck_assert_str_eq (current (), fruits[9]);

    mouse (MSG_MOUSE_CLICK, 3, GPM_SINGLE);
    ck_assert_int_eq (actions, 0);
    mouse (MSG_MOUSE_CLICK, 3, GPM_DOUBLE);
    ck_assert_int_eq (actions, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* entries added before and after the current one, in order, none twice when that is not allowed;
   one emphasized in the hot color; found by their data */
START_TEST (test_add)
{
    static int one = 1, two = 2;
    int row, col;

    list = listbox_new (2, 4, 8, 20, FALSE, NULL);
    // the first added makes the list, wherever it was asked for
    listbox_add_item (list, LISTBOX_APPEND_BEFORE, 0, "m", &one, FALSE);
    listbox_add_item (list, LISTBOX_APPEND_BEFORE, 0, "b", NULL, FALSE);
    listbox_add_item (list, LISTBOX_APPEND_AFTER, 0, "n", &two, FALSE);
    listbox_add_item (list, LISTBOX_APPEND_SORTED, 0, "k", NULL, FALSE);
    listbox_add_item (list, LISTBOX_APPEND_SORTED, 0, "z", NULL, FALSE);
    list->allow_duplicates = FALSE;
    ck_assert_ptr_null (listbox_add_item (list, LISTBOX_APPEND_AT_END, 0, "k", NULL, FALSE));
    ck_assert_ptr_nonnull (listbox_add_item_take (list, LISTBOX_APPEND_AT_END, 0, g_strdup ("q"),
                                                  g_strdup ("q"), TRUE));
    ck_assert_ptr_null (listbox_add_item (NULL, LISTBOX_APPEND_AT_END, 0, "k", NULL, FALSE));
    listbox_set_emphasis (list, 1, TRUE);
    listbox_set_emphasis (list, 99, TRUE);
    group_add_widget (GROUP (dlg), list);
    dlg_init (dlg);

    {
        // one after the current first entry; sorted ones before the first greater
        const char *order[] = { "b", "k", "n", "m", "z", "q" };
        int i;

        for (i = 0; i < (int) G_N_ELEMENTS (order); i++)
            ck_assert_str_eq (listbox_get_nth_entry (list, i)->text, order[i]);
    }
    ck_assert_int_eq (listbox_search_data (list, &two), 2);
    ck_assert_int_eq (listbox_search_data (list, &list), -1);
    ck_assert_int_eq (listbox_search_text (list, "z"), 4);

    ck_assert (screen_find ("k", &row, &col));
    ck_assert_int_eq (row, AT_Y (3));
    ck_assert_int_eq (screen_color (row, col), dialog_colors[DLG_COLOR_HOT_NORMAL]);
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert_int_eq (screen_color (row, col), dialog_colors[DLG_COLOR_HOT_FOCUS]);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a list given at once in place of the one it had */
START_TEST (test_set_list)
{
    GQueue *q = g_queue_new ();
    WLEntry *e = g_new0 (WLEntry, 1);

    list_open (6, FALSE);
    e->text = g_strdup ("lone");
    g_queue_push_tail (q, e);
    listbox_set_list (list, q);
    widget_draw (WIDGET (list));
    ck_assert_int_eq (listbox_get_length (list), 1);
    ck_assert (screen_find ("lone", NULL, NULL));
    ck_assert (!screen_find ("apple", NULL, NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a list made smaller keeps its current entry in sight, made taller shows more from the top */
START_TEST (test_resize)
{
    WRect r;

    list_open (6, FALSE);
    keys ((const int[]) { KEY_END, KEY_UP, 0 });
    ck_assert_int_eq (list->top, 4);
    r = WIDGET (list)->rect;
    r.lines = 3;
    widget_set_size_rect (WIDGET (list), &r);
    ck_assert_int_eq (list->top, 6);
    keys ((const int[]) { KEY_HOME, 0 });
    ck_assert_int_eq (list->top, 0);
    keys ((const int[]) { '4', 0 });
    r.lines = 2;
    widget_set_size_rect (WIDGET (list), &r);
    ck_assert_int_eq (list->top, 3);
    r.lines = 8;
    widget_set_size_rect (WIDGET (list), &r);
    ck_assert_int_eq (list->top, 2);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_search);
    tcase_add_test (tc_core, test_search_leave);
    tcase_add_test (tc_core, test_moves);
    tcase_add_test (tc_core, test_notify);
    tcase_add_test (tc_core, test_delete);
    tcase_add_test (tc_core, test_keep);
    tcase_add_test (tc_core, test_hotkeys);
    tcase_add_test (tc_core, test_mouse);
    tcase_add_test (tc_core, test_add);
    tcase_add_test (tc_core, test_set_list);
    tcase_add_test (tc_core, test_resize);

    return mctest_run_all (tc_core);
}
