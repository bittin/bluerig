/*
   lib - tty function testing

   Copyright (C) 2011-2025
   Free Software Foundation, Inc.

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

#define TEST_SUITE_NAME "/lib"

#include <config.h>

// before lib/global.h: on Solaris it brings libintl.h, whose functions the stubs of gettext hide
#include <locale.h>

#include "tests/mctest.h"

#include <stdio.h>

#include "lib/strutil.h"
#include "lib/util.h"

#include "lib/tty/tty.h"
#include "lib/tty/tty-internal.h"
#include "lib/tty/mouse.h"

/* --------------------------------------------------------------------------------------------- */
/* @CapturedValue */
static int my_exit__status__captured;

/* @Mock */
void
my_exit (int status)
{
    my_exit__status__captured = status;
}

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tty_check_term_unset)
{
    // given
    setenv ("TERM", "", 1);
    my_exit__status__captured = 0;

    // when
    tty_check_xterm_compat (FALSE);

    // then
    ck_assert_int_eq (my_exit__status__captured, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tty_check_term_non_xterm)
{
    // given
    setenv ("TERM", "gnome-terminal", 1);
    my_exit__status__captured = 0;

    // when
    const gboolean actual_result_force_false = tty_check_xterm_compat (FALSE);
    const gboolean actual_result_force_true = tty_check_xterm_compat (TRUE);

    // then
    ck_assert_int_eq (my_exit__status__captured, 0);
    ck_assert_int_eq (actual_result_force_false, 0);
    ck_assert_int_eq (actual_result_force_true, 1);
}
END_TEST
/* --------------------------------------------------------------------------------------------- */

START_TEST (test_tty_check_term_xterm_like)
{
    // given
    setenv ("TERM", "alacritty-terminal", 1);
    my_exit__status__captured = 0;

    // when
    const gboolean actual_result_force_false = tty_check_xterm_compat (FALSE);
    const gboolean actual_result_force_true = tty_check_xterm_compat (TRUE);

    // then
    ck_assert_int_eq (my_exit__status__captured, 0);
    ck_assert_int_eq (actual_result_force_false, 1);
    ck_assert_int_eq (actual_result_force_true, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

#ifdef HAVE_SLANG
/* the mouse of a terminal like xterm: the old tracking for rxvt and Eterm and when asked for,
   that of the buttons else; none on cygwin; nothing for another terminal */
static const struct
{
    const char *term;
    const char *colorterm;
    gboolean old_mouse;
    gboolean is_xterm;
    Mouse_Type mouse;
} xterm_mouse[] = {
    { "xterm", NULL, FALSE, TRUE, MOUSE_XTERM_BUTTON_EVENT_TRACKING },
    { "xterm", NULL, TRUE, TRUE, MOUSE_XTERM_NORMAL_TRACKING },
    { "rxvt-unicode", NULL, FALSE, TRUE, MOUSE_XTERM_NORMAL_TRACKING },
    { "xterm", "rxvt-xpm", FALSE, TRUE, MOUSE_XTERM_NORMAL_TRACKING },
    { "Eterm", NULL, FALSE, TRUE, MOUSE_XTERM_NORMAL_TRACKING },
    { "cygwin", NULL, FALSE, FALSE, MOUSE_DISABLED },
    { "dumb", NULL, FALSE, FALSE, MOUSE_NONE },
};

START_TEST (test_xterm_mouse)
{
    setenv ("TERM", xterm_mouse[_i].term, 1);
    if (xterm_mouse[_i].colorterm != NULL)
        setenv ("COLORTERM", xterm_mouse[_i].colorterm, 1);
    else
        unsetenv ("COLORTERM");
    mc_global.tty.old_mouse = xterm_mouse[_i].old_mouse;
    use_mouse_p = MOUSE_NONE;
    xmouse_seq = NULL;

    tty_init_xterm_support (xterm_mouse[_i].is_xterm);

    ck_assert_int_eq (use_mouse_p, xterm_mouse[_i].mouse);
    if (xterm_mouse[_i].is_xterm || strcmp (xterm_mouse[_i].term, "cygwin") == 0)
    {
        ck_assert_str_eq (xmouse_seq, "\033[M");
        ck_assert_str_eq (xmouse_extended_seq, "\033[<");
    }
    mc_global.tty.old_mouse = FALSE;
}
END_TEST
#endif /* HAVE_SLANG */

/* --------------------------------------------------------------------------------------------- */

/* text in UTF-8 for a terminal in UTF-8 as it is */
START_TEST (test_normalize_utf8)
{
    char *s;

    ck_assert_ptr_nonnull (setlocale (LC_ALL, "C.UTF-8"));
    s = mc_tty_normalize_from_utf8 ("\xd1\x91lka");
    ck_assert_str_eq (s, "\xd1\x91lka");
    g_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* text in UTF-8 for a terminal in ASCII: converted; what does not go, as it was */
START_TEST (test_normalize_ascii)
{
    char *s;

    ck_assert_ptr_nonnull (setlocale (LC_ALL, "C"));
    s = mc_tty_normalize_from_utf8 ("plain");
    ck_assert_str_eq (s, "plain");
    g_free (s);
    // as it was; the iconv of musl gives nothing for it, and says no failure
    s = mc_tty_normalize_from_utf8 ("\xd1\x91lka");
    ck_assert_msg (strcmp (s, "\xd1\x91lka") == 0 || *s == '\0', "[%s]", s);
    g_free (s);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");

    // Add new tests here: ***************
    tcase_add_test (tc_core, test_tty_check_term_unset);
    tcase_add_test (tc_core, test_tty_check_term_non_xterm);
    tcase_add_test (tc_core, test_tty_check_term_xterm_like);
#ifdef HAVE_SLANG
    // ncurses reads the terminfo of a terminal only after setupterm (), and crashes before
    mctest_add_parameterized_test (tc_core, test_xterm_mouse, xterm_mouse);
#endif
    tcase_add_test (tc_core, test_normalize_utf8);
    tcase_add_test (tc_core, test_normalize_ascii);
    // ***********************************

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
