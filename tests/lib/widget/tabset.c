/*
   lib/widget - tests for WTabset, a row or a column of tabs

   Copyright (C) 2026
   Free Software Foundation, Inc.

   Written by:
   Ilia Maslakov <il.smind@gmail.com>, 2026

   This file is part of the Midnight Commander.

   The Midnight Commander is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   The Midnight Commander is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#define TEST_SUITE_NAME "/lib/widget"

#include "tests/mctest.h"

#include "lib/strutil.h"
#include "lib/tty/key.h"
#include "lib/widget.h"

/* --------------------------------------------------------------------------------------------- */

/* A client that counts what the tabs tell it, and the tab then */
static int notified;
static int notified_tab;
static Widget client;

static cb_ret_t
client_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    if (msg == MSG_NOTIFY && sender != NULL)
    {
        notified++;
        notified_tab = tabset_get_current (TABSET (sender));
        ck_assert_int_eq (parm, notified_tab);
        return MSG_HANDLED;
    }
    return widget_default_callback (w, sender, msg, parm, data);
}

/* The tabs of a request: [ Params ] is 10 columns, [ Headers ] 11, [ Body ] 8, [ Auth ] 8 */
static const char *const labels[] = { "&Params", "&Headers", "&Body", "&Auth", NULL };

static WTabset *
new_tabset (int cols)
{
    WRect r = { 0, 0, 1, 1 };
    WTabset *t;

    widget_init (&client, &r, client_callback, NULL);
    notified = 0;
    notified_tab = -1;
    t = tabset_new (0, 0, cols, labels);
    tabset_set_client (t, &client);
    return t;
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    str_init_strings ("UTF-8");
}

static void
teardown (void)
{
    str_uninit_strings ();
}

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tabset_keys)
{
    WTabset *t = new_tabset (80);

    ck_assert_int_eq (tabset_get_count (t), 4);
    ck_assert_int_eq (tabset_get_current (t), 0);

    // Left at the first tab: nothing, nobody told
    ck_assert_int_eq (send_message (t, NULL, MSG_KEY, KEY_LEFT, NULL), MSG_HANDLED);
    ck_assert_int_eq (notified, 0);

    send_message (t, NULL, MSG_KEY, KEY_RIGHT, NULL);
    ck_assert_int_eq (tabset_get_current (t), 1);
    ck_assert_int_eq (notified, 1);
    ck_assert_int_eq (notified_tab, 1);

    send_message (t, NULL, MSG_KEY, KEY_END, NULL);
    ck_assert_int_eq (tabset_get_current (t), 3);
    send_message (t, NULL, MSG_KEY, KEY_HOME, NULL);
    ck_assert_int_eq (tabset_get_current (t), 0);
    ck_assert_int_eq (notified, 3);

    // other keys are the owner's
    ck_assert_int_eq (send_message (t, NULL, MSG_KEY, 'x', NULL), MSG_NOT_HANDLED);

    // the hotkey of a tab, from anywhere in the group
    ck_assert_int_eq (send_message (t, NULL, MSG_HOTKEY, 'b', NULL), MSG_HANDLED);
    ck_assert_int_eq (tabset_get_current (t), 2);
    ck_assert_int_eq (send_message (t, NULL, MSG_HOTKEY, 'z', NULL), MSG_NOT_HANDLED);

    // the owner sets it: nobody is told
    notified = 0;
    tabset_set_current (t, 3);
    ck_assert_int_eq (tabset_get_current (t), 3);
    ck_assert_int_eq (notified, 0);

    widget_destroy (WIDGET (t));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tabset_columns)
{
    WTabset *t = new_tabset (80);

    ck_assert_int_eq (tabset_tab_at (t, 0), 0);
    ck_assert_int_eq (tabset_tab_at (t, 9), 0);
    ck_assert_int_eq (tabset_tab_at (t, 10), 1);
    ck_assert_int_eq (tabset_tab_at (t, 20), 1);
    ck_assert_int_eq (tabset_tab_at (t, 21), 2);
    ck_assert_int_eq (tabset_tab_at (t, 29), 3);
    ck_assert_int_eq (tabset_tab_at (t, 37), -1);

    // a note widens its tab
    tabset_set_note (t, 1, "2");
    ck_assert_int_eq (tabset_tab_at (t, 22), 1);
    ck_assert_int_eq (tabset_tab_at (t, 23), 2);

    // a gap column belongs to no tab
    tabset_set_note (t, 1, NULL);
    tabset_set_gap (t, 1);
    ck_assert_int_eq (tabset_tab_at (t, 9), 0);
    ck_assert_int_eq (tabset_tab_at (t, 10), -1);
    ck_assert_int_eq (tabset_tab_at (t, 11), 1);
    ck_assert_int_eq (tabset_tab_at (t, 21), 1);
    ck_assert_int_eq (tabset_tab_at (t, 22), -1);
    ck_assert_int_eq (tabset_tab_at (t, 23), 2);

    widget_destroy (WIDGET (t));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tabset_arrows)
{
    WTabset *t = new_tabset (30);

    ck_assert_int_eq (tabset_tab_at (t, 0), TABSET_ARROW_LEFT);
    ck_assert_int_eq (tabset_tab_at (t, 29), TABSET_ARROW_RIGHT);
    ck_assert_int_eq (tabset_tab_at (t, 4), 0);
    ck_assert_int_eq (tabset_tab_at (t, 14), 1);
    ck_assert_int_eq (tabset_tab_at (t, 25), -1);

    // the current tab is always seen: the row scrolls to it
    send_message (t, NULL, MSG_KEY, KEY_END, NULL);
    ck_assert_int_eq (tabset_get_current (t), 3);
    ck_assert_int_eq (tabset_tab_at (t, 4), 2);
    ck_assert_int_eq (tabset_tab_at (t, 12), 3);

    // an arrow scrolls the row, the current tab staying what it is
    send_message (t, NULL, MSG_KEY, KEY_HOME, NULL);
    ck_assert_int_eq (tabset_tab_at (t, 4), 0);
    ck_assert_int_eq (tabset_get_current (t), 0);

    widget_destroy (WIDGET (t));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A column: a tab a line, Up and Down go from tab to tab, the column scrolls to the current one */
START_TEST (test_tabset_vertical)
{
    WTabset *t = new_tabset (20);

    tabset_set_vertical (t, TRUE);
    widget_set_size (WIDGET (t), 0, 0, 4, 20);
    // the widest tab, "[ Headers ]"
    ck_assert_int_eq (tabset_get_width (t), 11);

    ck_assert_int_eq (tabset_tab_at_line (t, 0), 0);
    ck_assert_int_eq (tabset_tab_at_line (t, 3), 3);
    ck_assert_int_eq (tabset_tab_at_line (t, 4), -1);

    // Left and Right are the owner's, Up at the first tab does nothing
    ck_assert_int_eq (send_message (t, NULL, MSG_KEY, KEY_RIGHT, NULL), MSG_NOT_HANDLED);
    ck_assert_int_eq (send_message (t, NULL, MSG_KEY, KEY_UP, NULL), MSG_HANDLED);
    ck_assert_int_eq (notified, 0);
    send_message (t, NULL, MSG_KEY, KEY_DOWN, NULL);
    ck_assert_int_eq (tabset_get_current (t), 1);
    ck_assert_int_eq (notified_tab, 1);

    // fewer lines than tabs: the column scrolls to the current tab
    widget_set_size (WIDGET (t), 0, 0, 2, 20);
    send_message (t, NULL, MSG_KEY, KEY_END, NULL);
    widget_draw (WIDGET (t));
    ck_assert_int_eq (tabset_tab_at_line (t, 1), 3);
    ck_assert_int_eq (tabset_tab_at_line (t, 0), 2);

    // a row again
    tabset_set_vertical (t, FALSE);
    ck_assert_int_eq (tabset_tab_at_line (t, 0), -1);

    widget_destroy (WIDGET (t));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");

    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_tabset_keys);
    tcase_add_test (tc_core, test_tabset_columns);
    tcase_add_test (tc_core, test_tabset_arrows);
    tcase_add_test (tc_core, test_tabset_vertical);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
