/*
   lib/tty - color pair numbering testing

   Copyright (C) 2026
   Ilia Maslakov il.smind@gmail.com

   This file is part of bluerig,
   a text editor based on GNU Midnight Commander.

   bluerig is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   bluerig is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see https://www.gnu.org/licenses/.
 */

#define TEST_SUITE_NAME "/lib/tty"

#include "tests/mctest.h"

#include <stdio.h>
#include <stdlib.h>

#include "lib/global.h"
#include "lib/tty/color.h"
#include "lib/tty/color-internal.h"

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    setenv ("TERM", "xterm", 1);
    tty_init_colors (TRUE, FALSE);
}

static void
teardown (void)
{
    tty_colors_done ();
}

/* --------------------------------------------------------------------------------------------- */

static int
test_pair (int fg, int bg, gboolean is_temp)
{
    char fg_name[16], bg_name[16];
    tty_color_pair_t color = { .fg = fg_name, .bg = bg_name, .attrs = NULL, .pair_index = 0 };

    // colors 0-15 go by their names, "red" and the like
    g_snprintf (fg_name, sizeof (fg_name), "color%d", fg + 16);
    g_snprintf (bg_name, sizeof (bg_name), "color%d", bg + 16);

    return tty_try_alloc_color_pair (&color, is_temp);
}

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_numbers_in_order_and_shared)
{
    ck_assert_int_eq (test_pair (1, 2, FALSE), 0);
    ck_assert_int_eq (test_pair (3, 4, FALSE), 1);
    ck_assert_int_eq (test_pair (5, 6, TRUE), 2);

    // the same colors are the same pair
    ck_assert_int_eq (test_pair (3, 4, FALSE), 1);
    ck_assert_int_eq (test_pair (5, 6, TRUE), 2);

    ck_assert_str_eq (tty_color_pair_foreground (1), "color19");
    ck_assert_str_eq (tty_color_pair_background (1), "color20");
    ck_assert_ptr_null (tty_color_pair_foreground (3));
    ck_assert_ptr_null (tty_color_pair_foreground (-1));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A released number is the first one given out again. */
START_TEST (test_released_number_is_reused)
{
    ck_assert_int_eq (test_pair (1, 2, TRUE), 0);
    ck_assert_int_eq (test_pair (3, 4, TRUE), 1);
    ck_assert_int_eq (test_pair (5, 6, TRUE), 2);
    ck_assert_int_eq (test_pair (7, 8, TRUE), 3);

    tty_color_release_temp (2);
    tty_color_release_temp (1);
    ck_assert_ptr_null (tty_color_pair_foreground (1));
    ck_assert_ptr_null (tty_color_pair_foreground (2));
    ck_assert_str_eq (tty_color_pair_foreground (3), "color23");

    ck_assert_int_eq (test_pair (9, 10, TRUE), 1);
    ck_assert_int_eq (test_pair (11, 12, TRUE), 2);
    ck_assert_int_eq (test_pair (13, 14, TRUE), 4);

    // the old colors are gone with the old numbers
    ck_assert_int_eq (test_pair (3, 4, TRUE), 5);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A pair taken twice goes away with its last owner only. */
START_TEST (test_shared_temp_pair_needs_every_release)
{
    ck_assert_int_eq (test_pair (1, 2, TRUE), 0);
    ck_assert_int_eq (test_pair (1, 2, TRUE), 0);

    tty_color_release_temp (0);
    ck_assert_str_eq (tty_color_pair_foreground (0), "color17");

    tty_color_release_temp (0);
    ck_assert_ptr_null (tty_color_pair_foreground (0));

    // a permanent pair is not released
    ck_assert_int_eq (test_pair (3, 4, FALSE), 0);
    tty_color_release_temp (0);
    ck_assert_str_eq (tty_color_pair_foreground (0), "color19");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_free_temp_keeps_permanent)
{
    ck_assert_int_eq (test_pair (1, 2, TRUE), 0);
    ck_assert_int_eq (test_pair (3, 4, FALSE), 1);
    ck_assert_int_eq (test_pair (5, 6, TRUE), 2);

    tty_color_free_temp ();
    ck_assert_ptr_null (tty_color_pair_foreground (0));
    ck_assert_str_eq (tty_color_pair_foreground (1), "color19");
    ck_assert_ptr_null (tty_color_pair_foreground (2));

    ck_assert_int_eq (test_pair (7, 8, TRUE), 0);
    ck_assert_int_eq (test_pair (9, 10, TRUE), 2);
    ck_assert_int_eq (test_pair (11, 12, TRUE), 3);

    tty_color_free_all ();
    ck_assert_ptr_null (tty_color_pair_foreground (1));
    ck_assert_int_eq (test_pair (3, 4, FALSE), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_many_pairs)
{
    int fg, bg, n = 0;

    for (fg = 0; fg < 240; fg++)
        for (bg = 0; bg < 16; bg++)
            ck_assert_int_eq (test_pair (fg, bg, TRUE), n++);

    for (fg = 0; fg < 240; fg += 17)
    {
        char name[16];

        g_snprintf (name, sizeof (name), "color%d", fg + 16);
        ck_assert_str_eq (tty_color_pair_foreground (fg * 16 + 5), name);
    }
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a pair of @fg on @bg with @attrs, by their names */
static int
named_pair (const char *fg, const char *bg, const char *attrs)
{
    tty_color_pair_t color = {
        .fg = (char *) fg, .bg = (char *) bg, .attrs = (char *) attrs, .pair_index = 0
    };

    return tty_try_alloc_color_pair (&color, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

/* the names of the colors: of the 16, of the 256, of the grays, of the cube and of the true
   colors; and back */
START_TEST (test_color_names)
{
    ck_assert_int_eq (tty_color_get_index_by_name ("default"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name (NULL), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("nonsense"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("color200"), 200);
    ck_assert_int_eq (tty_color_get_index_by_name ("color256"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("color20x"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("gray5"), 237);
    ck_assert_int_eq (tty_color_get_index_by_name ("gray24"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb123"), 16 + 36 + 12 + 3);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb555"), 231);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb623"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb163"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb126"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("rgb1234"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("#fA0"), FLAG_TRUECOLOR | 0xFFAA00);
    ck_assert_int_eq (tty_color_get_index_by_name ("#1a2B3c"), FLAG_TRUECOLOR | 0x1A2B3C);
    ck_assert_int_eq (tty_color_get_index_by_name ("#09"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("#12345g"), -1);
    ck_assert_int_eq (tty_color_get_index_by_name ("#-12"), -1);

    ck_assert_str_eq (tty_color_get_name_by_index (-1), "default");
    ck_assert_str_eq (tty_color_get_name_by_index (200), "color200");
    ck_assert_str_eq (tty_color_get_name_by_index (FLAG_TRUECOLOR | 0x1A2B3C), "#1A2B3C");
    ck_assert_str_eq (tty_color_get_name_by_index (300), "default");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the 256 colors as true colors: the grays, the cube; the 16 stay, past 255 none */
START_TEST (test_256_to_truecolor)
{
    int gray;

    /* a gray: xterm has 8 + 10 * (n - 232), here it is a step lighter; only that it is a gray is
       checked */
    gray = convert_256color_to_truecolor (240);
    ck_assert_int_ne (gray & FLAG_TRUECOLOR, 0);
    ck_assert_int_eq ((gray >> 16) & 0xFF, gray & 0xFF);
    ck_assert_int_eq ((gray >> 8) & 0xFF, gray & 0xFF);
    ck_assert_int_eq (convert_256color_to_truecolor (16), FLAG_TRUECOLOR | 0x000000);
    ck_assert_int_eq (convert_256color_to_truecolor (196), FLAG_TRUECOLOR | 0xFF0000);
    ck_assert_int_eq (convert_256color_to_truecolor (16 + 36 * 1 + 6 * 2 + 3),
                      FLAG_TRUECOLOR | 0x5F87AF);
    ck_assert_int_eq (convert_256color_to_truecolor (9), 9);
    ck_assert_int_eq (convert_256color_to_truecolor (256), 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a pair as 24-bit colors; the terminal's own as -1; an unknown pair */
START_TEST (test_pair_rgb)
{
    int p = named_pair ("#102030", "color196", NULL);
    int q = named_pair ("default", "rgb555", NULL);
    int fg = 0, bg = 0;

    ck_assert (tty_color_pair_rgb (p, &fg, &bg));
    ck_assert_int_eq (fg, 0x102030);
    ck_assert_int_eq (bg, 0xFF0000);
    ck_assert (tty_color_pair_rgb (q, &fg, NULL));
    ck_assert_int_eq (fg, -1);
    ck_assert (tty_color_pair_rgb (q, NULL, &bg));
    ck_assert_int_eq (bg, 0xFFFFFF);
    ck_assert (!tty_color_pair_rgb (9999, &fg, &bg));
    ck_assert_str_eq (tty_color_pair_background (p), "color196");
    ck_assert_ptr_null (tty_color_pair_background (9999));
    ck_assert_ptr_null (tty_color_pair_foreground (9999));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the text of one pair on the background of another, with attributes of its own; an unknown
   pair */
START_TEST (test_pair_compose)
{
    int text = named_pair ("red", "blue", "bold");
    int ground = named_pair ("green", "yellow", NULL);
    int both = tty_color_pair_compose (text, ground, "underline", FALSE);

    ck_assert_int_ge (both, 0);
    ck_assert_str_eq (tty_color_pair_foreground (both), "red");
    ck_assert_str_eq (tty_color_pair_background (both), "yellow");
    // the same again: the same pair
    ck_assert_int_eq (tty_color_pair_compose (text, ground, "underline", FALSE), both);
    ck_assert_int_eq (tty_color_pair_compose (text, 9999, NULL, FALSE), -1);
    ck_assert_int_eq (tty_color_pair_compose (9999, ground, NULL, FALSE), -1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* on a terminal of true colors only the 256 colors of a pair go as true colors */
START_TEST (test_pair_converted)
{
    int p, q;

    need_convert_256color = TRUE;
    p = named_pair ("color196", "color21", NULL);
    q = named_pair ("#010203", "#040506", NULL);
    need_convert_256color = FALSE;
    ck_assert_str_eq (tty_color_pair_foreground (p), "#FF0000");
    ck_assert_str_eq (tty_color_pair_background (p), "#0000FF");
    ck_assert_str_eq (tty_color_pair_foreground (q), "#010203");
    ck_assert_str_eq (tty_color_pair_background (q), "#040506");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");

    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_numbers_in_order_and_shared);
    tcase_add_test (tc_core, test_released_number_is_reused);
    tcase_add_test (tc_core, test_shared_temp_pair_needs_every_release);
    tcase_add_test (tc_core, test_free_temp_keeps_permanent);
    tcase_add_test (tc_core, test_many_pairs);
    tcase_add_test (tc_core, test_color_names);
    tcase_add_test (tc_core, test_256_to_truecolor);
    tcase_add_test (tc_core, test_pair_rgb);
    tcase_add_test (tc_core, test_pair_compose);
    tcase_add_test (tc_core, test_pair_converted);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
