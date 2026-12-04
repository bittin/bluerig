/*
   src/util.c: the file of the user made from the default one, and an error with a file told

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

#define TEST_SUITE_NAME "/src/util"

#include "tests/mctest.h"

#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lib/strutil.h"
#include "lib/widget.h"

#include "src/util.h"

/* --------------------------------------------------------------------------------------------- */

static char *dir;      // the files of the test
static GString *told;  // what message () has shown
static int told_flags;

/* --------------------------------------------------------------------------------------------- */

/* @Mock */
void
message (int flags, const char *title, const char *text, ...)
{
    va_list args;
    char *line;

    told_flags = flags;
    // MSG_ERROR is no text: the title message () gives it
    g_string_append_printf (told, "[%s] ", title == MSG_ERROR ? "Error" : title);
    va_start (args, text);
    line = g_strdup_vprintf (text, args);
    va_end (args);
    g_string_append (told, line);
    g_free (line);
}

/* --------------------------------------------------------------------------------------------- */

static char *
in_dir (const char *name)
{
    return g_build_filename (dir, name, (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    str_init_strings ("UTF-8");
    dir = g_dir_make_tmp ("bluerig-util-XXXXXX", NULL);
    ck_assert_ptr_nonnull (dir);
    told = g_string_new ("");
    told_flags = 0;
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", dir, NULL };

    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (dir);
    g_string_free (told, TRUE);
    str_uninit_strings ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* a file of the user that is there stays as it is, the default not read */
START_TEST (test_default_kept)
{
    char *def = in_dir ("default"), *user = in_dir ("user");
    char *text = NULL;

    ck_assert (g_file_set_contents (user, "mine", -1, NULL));
    ck_assert (check_for_default (def, user));
    ck_assert (g_file_get_contents (user, &text, NULL, NULL));
    ck_assert_str_eq (text, "mine");
    ck_assert_str_eq (told->str, "");
    g_free (text);
    g_free (user);
    g_free (def);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* none of the user: the default copied byte for byte, a NUL in it too */
START_TEST (test_default_copied)
{
    char *def = in_dir ("default"), *user = in_dir ("user");
    char *text = NULL;
    gsize len = 0;

    ck_assert (g_file_set_contents (def, "one\0two\n", 8, NULL));
    ck_assert (check_for_default (def, user));
    ck_assert (g_file_get_contents (user, &text, &len, NULL));
    ck_assert_uint_eq (len, 8);
    ck_assert_mem_eq (text, "one\0two\n", 8);
    ck_assert_str_eq (told->str, "");
    g_free (text);
    g_free (user);
    g_free (def);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* neither of them: nothing made, nothing told */
START_TEST (test_default_missing)
{
    char *def = in_dir ("default"), *user = in_dir ("user");

    ck_assert (!check_for_default (def, user));
    ck_assert (!g_file_test (user, G_FILE_TEST_EXISTS));
    ck_assert_str_eq (told->str, "");
    g_free (user);
    g_free (def);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the copy cannot be written: an error that names both files */
START_TEST (test_default_unwritable)
{
    char *def = in_dir ("default"), *user = in_dir ("no/such/dir/user");

    ck_assert (g_file_set_contents (def, "text", -1, NULL));
    ck_assert (!check_for_default (def, user));
    ck_assert_int_eq (told_flags, D_ERROR);
    ck_assert_msg (strstr (told->str, "Cannot copy") != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, def) != NULL, "%s", told->str);
    ck_assert_msg (strstr (told->str, user) != NULL, "%s", told->str);
    g_free (user);
    g_free (def);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* an error with a file: the text, the file and what errno says */
START_TEST (test_error_with_file)
{
    errno = ENOENT;
    file_error_message ("Cannot open file %s", "/tmp/some file");
    ck_assert_int_eq (told_flags, D_ERROR);
    ck_assert_str_eq (told->str,
                      "[Error] Cannot open file /tmp/some file\nNo such file or directory (2)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with no file, or an empty name: the text as it is, a % in it not read as a format */
START_TEST (test_error_without_file)
{
    errno = EACCES;
    file_error_message ("Cannot save 100%s", NULL);
    ck_assert_str_eq (told->str, "[Error] Cannot save 100%s\nPermission denied (13)");
    g_string_truncate (told, 0);
    // the call before may change errno, as it does on Solaris
    errno = EACCES;
    file_error_message ("Cannot save", "");
    ck_assert_str_eq (told->str, "[Error] Cannot save\nPermission denied (13)");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_default_kept);
    tcase_add_test (tc_core, test_default_copied);
    tcase_add_test (tc_core, test_default_missing);
    tcase_add_test (tc_core, test_default_unwritable);
    tcase_add_test (tc_core, test_error_with_file);
    tcase_add_test (tc_core, test_error_without_file);

    return mctest_run_all (tc_core);
}
