/*
   The colors the highlighting of the syntax takes on the terminal: the pairs of a rule set, the
   colors of the scopes the skin names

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

#define TEST_SUITE_NAME "/screen/syntax_colors"

#include "tests/mctest.h"

#include <glib/gstdio.h>

#include "lib/util.h"  // MC_PTR_FREE

#include "src/syntax/tty-backend.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (24, 80);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */

/* the pair has @fg on @bg */
static void
ck_pair (int pair, const char *fg, const char *bg)
{
    ck_assert_int_ge (pair, 0);
    ck_assert_str_eq (tty_color_pair_foreground (pair), fg);
    ck_assert_str_eq (tty_color_pair_background (pair), bg);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* both colors given: those; the 256-color alternative after the slash is not drawn with */
START_TEST (test_both)
{
    ck_pair (syntax_tty_alloc_color (NULL, "yellow", "black", NULL), "yellow", "black");
    ck_pair (syntax_tty_alloc_color (NULL, "brightgreen/color46", "blue/color18", NULL),
             "brightgreen", "blue");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* one color given: the other of the text around, in the section given or in core */
START_TEST (test_half)
{
    // [core] _default_ = lightgray;blue
    ck_pair (syntax_tty_alloc_color (NULL, "yellow", NULL, NULL), "yellow", "blue");
    ck_pair (syntax_tty_alloc_color (NULL, NULL, "red", ""), "lightgray", "red");
    // [dialog] _default_ = black;lightgray
    ck_pair (syntax_tty_alloc_color ((void *) "dialog", "", "cyan", NULL), "black", "cyan");
    ck_pair (syntax_tty_alloc_color ((void *) "dialog", "white", NULL, NULL), "white", "lightgray");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a section the skin does not have: default for the color not given */
START_TEST (test_half_no_section)
{
    ck_pair (syntax_tty_alloc_color ((void *) "no-such-section", "yellow", NULL, NULL), "yellow",
             "default");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no color at all: the pair of the default colors; the attributes cut at the slash too */
START_TEST (test_none_and_attrs)
{
    int pair;

    ck_assert_int_ge (syntax_tty_alloc_color (NULL, NULL, NULL, NULL), 0);
    ck_assert_int_ge (syntax_tty_alloc_color (NULL, "", "", "bold"), 0);

    pair = syntax_tty_alloc_color (NULL, "yellow", "black", "bold/underline");
    ck_pair (pair, "yellow", "black");
    ck_assert_int_eq (pair, syntax_tty_alloc_color (NULL, "yellow", "black", "bold"));
    ck_assert_int_ne (pair, syntax_tty_alloc_color (NULL, "yellow", "black", NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the same colors share a pair; it goes when the last holder gives it back */
START_TEST (test_release)
{
    int pair, again;

    pair = syntax_tty_alloc_color (NULL, "magenta", "green", NULL);
    again = syntax_tty_alloc_color (NULL, "magenta", "green", NULL);
    ck_assert_int_eq (pair, again);
    syntax_tty_release_color (again);
    ck_pair (pair, "magenta", "green");
    syntax_tty_release_color (pair);
    ck_assert_ptr_null (tty_color_pair_foreground (pair));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the colors of a scope from the section [syntax] of the skin; FALSE for one it does not name */
START_TEST (test_token_colors)
{
    char *skin_path, *text = NULL, *fg, *bg, *attrs;
    GError *error = NULL;
    int fd;

    // the skin of the tree with a section [syntax]
    ck_assert (g_file_get_contents (TEST_SKIN_DIR "/default.ini", &text, NULL, NULL));
    fd = g_file_open_tmp ("syntax-skin-XXXXXX.ini", &skin_path, NULL);
    ck_assert_int_ge (fd, 0);
    close (fd);
    {
        char *skin = g_strconcat (text,
                                  "\n[syntax]\n"
                                  "    comment = brown\n"
                                  "    keyword.control = yellow;black;bold\n",
                                  (char *) NULL);

        ck_assert (g_file_set_contents (skin_path, skin, -1, NULL));
        g_free (skin);
    }
    g_free (text);
    mc_skin_deinit ();
    ck_assert_msg (mc_skin_init (skin_path, &error), "%s", error != NULL ? error->message : "");

    ck_assert (syntax_tty_token_colors ("comment", &fg, &bg, &attrs, NULL));
    ck_assert_str_eq (fg, "brown");
    ck_assert_ptr_null (bg);
    ck_assert_ptr_null (attrs);
    g_free (fg);

    ck_assert (syntax_tty_token_colors ("keyword.control", &fg, &bg, &attrs, NULL));
    ck_assert_str_eq (fg, "yellow");
    ck_assert_str_eq (bg, "black");
    ck_assert_str_eq (attrs, "bold");
    g_free (fg);
    g_free (bg);
    g_free (attrs);

    ck_assert (!syntax_tty_token_colors ("string", &fg, &bg, &attrs, NULL));
    ck_assert_ptr_null (fg);

    (void) g_unlink (skin_path);
    g_free (skin_path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the skin of the tree has no [syntax]: no scope named */
START_TEST (test_token_colors_none)
{
    char *fg, *bg, *attrs;

    ck_assert (!syntax_tty_token_colors ("comment", &fg, &bg, &attrs, NULL));
    ck_assert_ptr_null (fg);
    ck_assert_ptr_null (bg);
    ck_assert_ptr_null (attrs);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_both);
    tcase_add_test (tc_core, test_half);
    tcase_add_test (tc_core, test_half_no_section);
    tcase_add_test (tc_core, test_none_and_attrs);
    tcase_add_test (tc_core, test_release);
    tcase_add_test (tc_core, test_token_colors);
    tcase_add_test (tc_core, test_token_colors_none);

    return mctest_run_all (tc_core);
}
