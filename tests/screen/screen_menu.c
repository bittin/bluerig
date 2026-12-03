/*
   The menu bar on the screen: its menus dropped and gone through by keys, hotkeys and the mouse,
   its long menu scrolled, its help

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

#define TEST_SUITE_NAME "/screen/menu"

#include "tests/mctest.h"

#include "lib/event.h"
#include "lib/event-types.h"
#include "lib/keybind.h"
#include "lib/util.h"  // MC_PTR_FREE
#include "lib/widget.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

/* the entries of the long menu, more than the screen holds */
#define LONG_ENTRIES 30

static WDialog *dlg;
static WMenuBar *bar;
/* the last command the menu gave the dialog, and how many */
static long command;
static int commands;
/* the node of the help asked for */
static char *help_node = NULL;
/* how many times the menu of the windows was made */
static int remakes;

/* --------------------------------------------------------------------------------------------- */

static cb_ret_t
dlg_callback (Widget *w, Widget *sender, widget_msg_t msg, int parm, void *data)
{
    if (msg == MSG_ACTION && sender == WIDGET (bar))
    {
        command = parm;
        commands++;
        return MSG_HANDLED;
    }
    return dlg_default_callback (w, sender, msg, parm, data);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
help_asked (const gchar *group, const gchar *name, gpointer init_data, gpointer data)
{
    (void) group;
    (void) name;
    (void) init_data;

    g_free (help_node);
    help_node = g_strdup (((ev_help_t *) data)->node);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* the menu of the windows: one entry for every time it drops */
static GList *
windows_remake (void *data)
{
    GList *entries = NULL;
    int i;

    (void) data;
    remakes++;
    for (i = remakes; i > 0; i--)
    {
        char *name = g_strdup_printf ("Window &%d", i);

        entries = g_list_prepend (entries, menu_entry_new (name, CK_Edit));
        g_free (name);
    }
    return entries;
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    GList *file = NULL, *edit = NULL, *more = NULL;
    menu_t *windows;
    int i;

    screen_open (24, 80);
    ck_assert (mc_event_init (NULL));
    ck_assert (mc_event_add (MCEVENT_GROUP_CORE, "help", help_asked, NULL, NULL));
    command = 0;
    commands = 0;
    remakes = 0;

    file = g_list_append (file, menu_entry_new ("&Open", CK_Edit));
    file = g_list_append (file, menu_entry_new ("&Save", CK_Save));
    file = g_list_append (file, menu_separator_new ());
    file = g_list_append (file, menu_entry_new ("&Quit", CK_Quit));
    edit = g_list_append (edit, menu_entry_new ("Cu&t", CK_Cut));
    edit = g_list_append (edit, menu_entry_new ("&Copy", CK_Copy));
    for (i = 0; i < LONG_ENTRIES; i++)
    {
        char *name = g_strdup_printf ("Entry %02d", i);

        more = g_list_append (more, menu_entry_new (name, CK_Mark));
        g_free (name);
    }
    windows = menu_new ("&Windows", g_list_append (NULL, menu_entry_new ("Window &1", CK_Edit)),
                        "[Windows]");
    menu_set_remake (windows, windows_remake, NULL);

    dlg = dlg_create (TRUE, 0, 0, 24, 80, WPOS_KEEP_DEFAULT, FALSE, dialog_colors, dlg_callback,
                      NULL, NULL, NULL);
    // as the editor makes it: the menus added to the bar in the dialog, which gives their shortcuts
    bar = menubar_new (NULL);
    group_add_widget (GROUP (dlg), bar);
    menubar_add_menu (bar, menu_new ("&File", file, "[File Menu]"));
    menubar_add_menu (bar, menu_new ("&Edit", edit, "[Edit Menu]"));
    menubar_add_menu (bar, menu_new ("&Long", more, "[Long Menu]"));
    menubar_add_menu (bar, windows);
    group_add_widget (GROUP (dlg), button_new (10, 10, B_CANCEL, NORMAL_BUTTON, "&Stay", NULL));
    dlg_init (dlg);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    dlg_run_done (dlg);
    widget_destroy (WIDGET (dlg));
    MC_PTR_FREE (help_node);
    (void) mc_event_deinit (NULL);
    screen_close ();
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
mouse (mouse_msg_t msg, int y, int x, int buttons)
{
    mouse_event_t event;

    memset (&event, 0, sizeof (event));
    event.msg = msg;
    event.y = y;
    event.x = x;
    event.buttons = buttons;
    event.count = GPM_SINGLE;
    WIDGET (bar)->mouse_callback (WIDGET (bar), msg, &event);
}

/* --------------------------------------------------------------------------------------------- */

/* the entry the menu dropped has under the cursor: the row of @name in the color of a selected
   entry */
static gboolean
selected (const char *name)
{
    int row, col;

    // the letter after the first: that one may be the hotkey, in a color of its own
    return screen_find (name, &row, &col) && screen_color (row, col + 1) == MENU_SELECTED_COLOR;
}

/* --------------------------------------------------------------------------------------------- */

/* the column of the title of a menu on the bar */
static int
title_x (const char *title)
{
    int row, col;

    ck_assert (screen_find (title, &row, &col));
    ck_assert_int_eq (row, 0);
    return col;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* Down and Up go round the entries over the separator, Home and End, Enter gives the command */
START_TEST (test_keys)
{
    menubar_activate (bar, TRUE, 0);
    widget_draw (WIDGET (dlg));
    ck_assert (screen_find (" File ", NULL, NULL));
    ck_assert (selected ("Open"));

    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert (selected ("Save"));
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert (selected ("Quit"));
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert (selected ("Open"));
    keys ((const int[]) { KEY_UP, 0 });
    ck_assert (selected ("Quit"));
    keys ((const int[]) { KEY_HOME, 0 });
    ck_assert (selected ("Open"));
    keys ((const int[]) { KEY_END, KEY_UP, '\n', 0 });
    ck_assert_int_eq (command, CK_Save);
    ck_assert (!bar->is_dropped);
    ck_assert (!screen_find ("Quit", NULL, NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Left and Right go over the menus and round; Esc leaves the bar */
START_TEST (test_left_right)
{
    menubar_activate (bar, TRUE, 0);
    keys ((const int[]) { KEY_RIGHT, 0 });
    ck_assert_int_eq (bar->current, 1);
    ck_assert (screen_find ("Copy", NULL, NULL));
    keys ((const int[]) { KEY_LEFT, KEY_LEFT, 0 });
    ck_assert_int_eq (bar->current, 3);
    keys ((const int[]) { KEY_RIGHT, 0 });
    ck_assert_int_eq (bar->current, 0);
    keys ((const int[]) { ESC_CHAR, 0 });
    ck_assert (!widget_get_state (WIDGET (bar), WST_FOCUSED));
    ck_assert_int_eq (commands, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the bar not dropped: Down and Enter drop the menu; letters drop menus and give entries */
START_TEST (test_bar_and_hotkeys)
{
    menubar_activate (bar, FALSE, 1);
    keys ((const int[]) { KEY_UP, 0 });
    ck_assert (!bar->is_dropped);
    keys ((const int[]) { KEY_DOWN, 0 });
    ck_assert (bar->is_dropped);
    keys ((const int[]) { KEY_F (10), 0 });
    ck_assert (!widget_get_state (WIDGET (bar), WST_FOCUSED));

    menubar_activate (bar, FALSE, 0);
    keys ((const int[]) { '\n', 0 });
    ck_assert (bar->is_dropped);
    keys ((const int[]) { KEY_F (10), 0 });

    menubar_activate (bar, FALSE, 0);
    keys ((const int[]) { 'e', 't', 0 });
    ck_assert_int_eq (command, CK_Cut);
    // a letter of no menu and of no entry does nothing
    menubar_activate (bar, FALSE, 0);
    keys ((const int[]) { 'z', 'f', 'z', 0 });
    ck_assert (bar->is_dropped);
    ck_assert_int_eq (commands, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a menu longer than the screen: the pages, a scrollbar, the entries scrolled with it */
START_TEST (test_long)
{
    menubar_activate (bar, TRUE, 2);
    widget_draw (WIDGET (dlg));
    ck_assert (selected ("Entry 00"));
    ck_assert (!screen_find ("Entry 29", NULL, NULL));
    keys ((const int[]) { KEY_NPAGE, 0 });
    ck_assert (!selected ("Entry 00"));
    keys ((const int[]) { KEY_END, 0 });
    ck_assert (selected ("Entry 29"));
    ck_assert (!screen_find ("Entry 00", NULL, NULL));
    keys ((const int[]) { KEY_PPAGE, KEY_PPAGE, KEY_PPAGE, 0 });
    ck_assert (selected ("Entry 00"));

    // the wheel on the menu pages, and does not go round
    mouse (MSG_MOUSE_SCROLL_DOWN, 5, title_x ("Long") + 2, 0);
    ck_assert (!selected ("Entry 00"));
    mouse (MSG_MOUSE_SCROLL_UP, 5, title_x ("Long") + 2, 0);
    mouse (MSG_MOUSE_SCROLL_UP, 5, title_x ("Long") + 2, 0);
    ck_assert (selected ("Entry 00"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a click on the scrollbar of the long menu below its thumb: the entries go a page down */
START_TEST (test_long_scrollbar)
{
    const WRect *r;

    menubar_activate (bar, TRUE, 2);
    widget_draw (WIDGET (dlg));
    ck_assert (screen_find ("Entry 00", NULL, NULL));
    // the bar the drop placed beside its entries, clicked near its end
    r = &WIDGET (bar->bar)->rect;
    ck_assert (scrollbar_needed (bar->bar));
    mouse (MSG_MOUSE_DOWN, r->y + r->lines - 3, r->x, GPM_B_LEFT);
    mouse (MSG_MOUSE_UP, r->y + r->lines - 3, r->x, GPM_B_LEFT);
    widget_draw (WIDGET (dlg));
    ck_assert (!screen_find ("Entry 00", NULL, NULL));
    // the entry under the cursor kept among those shown
    ck_assert (!selected ("Entry 00"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F1: the help of the menu dropped, of the bar when none is */
START_TEST (test_help)
{
    menubar_activate (bar, TRUE, 1);
    keys ((const int[]) { KEY_F (1), 0 });
    ck_assert_str_eq (help_node, "[Edit Menu]");
    keys ((const int[]) { KEY_F (10), 0 });
    menubar_activate (bar, FALSE, 1);
    keys ((const int[]) { KEY_F (1), 0 });
    ck_assert_str_eq (help_node, "[Menu Bar]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a click on a title drops its menu, a click on an entry gives it, one outside leaves */
START_TEST (test_mouse)
{
    int row, col;

    mouse (MSG_MOUSE_DOWN, 0, 1, GPM_B_LEFT);
    ck_assert (widget_get_state (WIDGET (bar), WST_FOCUSED));
    ck_assert (bar->is_dropped);
    ck_assert_int_eq (bar->current, 0);
    // the wheel on the bar goes over the menus
    mouse (MSG_MOUSE_SCROLL_DOWN, 0, 1, 0);
    ck_assert_int_eq (bar->current, 1);
    mouse (MSG_MOUSE_SCROLL_UP, 0, 1, 0);
    ck_assert_int_eq (bar->current, 0);

    ck_assert (screen_find ("Save", &row, &col));
    mouse (MSG_MOUSE_DOWN, row, col, GPM_B_LEFT);
    ck_assert (selected ("Save"));
    mouse (MSG_MOUSE_CLICK, row, col, GPM_B_LEFT);
    ck_assert_int_eq (command, CK_Save);

    // a click on the separator gives nothing, one outside the menu leaves it
    mouse (MSG_MOUSE_DOWN, 0, title_x ("Edit"), GPM_B_LEFT);
    ck_assert_int_eq (bar->current, 1);
    mouse (MSG_MOUSE_CLICK, 15, 70, GPM_B_LEFT);
    ck_assert (!bar->is_dropped);
    mouse (MSG_MOUSE_DOWN, 0, title_x ("File"), GPM_B_LEFT);
    mouse (MSG_MOUSE_DOWN, 20, 70, GPM_B_LEFT);
    ck_assert (!widget_get_state (WIDGET (bar), WST_FOCUSED));
    ck_assert_int_eq (commands, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a drag over the titles drops their menus, a drag onto an entry and up gives it; the middle
   button gives the entry under the cursor */
START_TEST (test_drag)
{
    int row, col;

    mouse (MSG_MOUSE_DOWN, 0, 1, GPM_B_LEFT);
    mouse (MSG_MOUSE_DRAG, 0, title_x ("Edit"), GPM_B_LEFT);
    ck_assert_int_eq (bar->current, 1);
    ck_assert (screen_find ("Copy", &row, &col));
    mouse (MSG_MOUSE_DRAG, row, col, GPM_B_LEFT);
    ck_assert (selected ("Copy"));
    mouse (MSG_MOUSE_UP, row, col, GPM_B_LEFT);
    ck_assert_int_eq (command, CK_Copy);

    mouse (MSG_MOUSE_DOWN, 0, 1, GPM_B_LEFT);
    mouse (MSG_MOUSE_CLICK, 15, 70, GPM_B_MIDDLE);
    ck_assert_int_eq (command, CK_Edit);
    ck_assert_int_eq (commands, 2);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a menu made again when it drops: once a drop; a new name on the bar */
START_TEST (test_remake_and_name)
{
    menubar_activate (bar, TRUE, 3);
    widget_draw (WIDGET (dlg));
    ck_assert_int_eq (remakes, 1);
    keys ((const int[]) { KEY_DOWN, KEY_UP, 0 });
    ck_assert_int_eq (remakes, 1);
    keys ((const int[]) { KEY_F (10), 0 });
    menubar_activate (bar, TRUE, 3);
    widget_draw (WIDGET (dlg));
    ck_assert_int_eq (remakes, 2);
    ck_assert (screen_find ("Window 2", NULL, NULL));
    keys ((const int[]) { KEY_F (10), 0 });

    menu_set_name ((menu_t *) g_list_nth_data (bar->menu, 1), "&Change");
    menubar_arrange (bar);
    menubar_activate (bar, FALSE, 0);
    widget_draw (WIDGET (dlg));
    ck_assert (screen_find (" Change ", NULL, NULL));
    ck_assert (!screen_find (" Edit ", NULL, NULL));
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
    tcase_add_test (tc_core, test_left_right);
    tcase_add_test (tc_core, test_bar_and_hotkeys);
    tcase_add_test (tc_core, test_long);
    tcase_add_test (tc_core, test_long_scrollbar);
    tcase_add_test (tc_core, test_help);
    tcase_add_test (tc_core, test_mouse);
    tcase_add_test (tc_core, test_drag);
    tcase_add_test (tc_core, test_remake_and_name);

    return mctest_run_all (tc_core);
}
