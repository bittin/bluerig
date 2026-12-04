/*
   tests/src/clipboard_events.c -- unit tests for the events of the clipboard: the clipfile of
   the user written and read, the external commands that copy and paste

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

#define TEST_SUITE_NAME "/src/clipboard_events"

#include "tests/mctest.h"

#include <unistd.h>
#include <glib/gstdio.h>

#include "lib/event-types.h"
#include "lib/fileloc.h"
#include "lib/mcconfig.h"
#include "lib/shell.h"
#include "lib/util.h"  // MC_PTR_FREE

#include "src/clipboard.h"

/* the home of the test */
static char *home = NULL;
/* the clipfile of the user there */
static char *clip = NULL;
/* the shell the command of the copy runs in */
static mc_shell_t shell = { SHELL_SH, NULL, NULL, NULL };

/* --------------------------------------------------------------------------------------------- */

static char *
clip_text (void)
{
    char *text = NULL;

    if (!g_file_get_contents (clip, &text, NULL, NULL))
        return NULL;
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* the text the event of the paste gives, NULL with none */
static char *
from_file (size_t *len)
{
    char *text = NULL;
    ev_clipboard_text_from_file_t data = { &text, FALSE, 0 };

    mctest_assert_true (clipboard_text_from_file (NULL, NULL, NULL, &data));
    ck_assert (data.ret == (text != NULL));
    *len = data.len;
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* @Before */
static void
setup (void)
{
    clip = mc_config_get_full_path (EDIT_HOME_CLIP_FILE);
    shell.path = g_find_program_in_path ("sh");
    mc_global.shell = &shell;
}

/* --------------------------------------------------------------------------------------------- */

/* @After */
static void
teardown (void)
{
    clipboard_info_drop (clip);
    (void) g_unlink (clip);
    MC_PTR_FREE (clip);
    MC_PTR_FREE (clipboard_store_path);
    MC_PTR_FREE (clipboard_paste_path);
    mc_global.shell = NULL;
    MC_PTR_FREE (shell.path);
}

/* --------------------------------------------------------------------------------------------- */

/* the text copied comes back from the clipfile, its info dropped: a text block now */
START_TEST (test_text_roundtrip)
{
    char *text;
    size_t len;

    clipboard_info_write (clip, "0123456789abcdef0123456789abcdef", TRUE, "UTF-8");
    mctest_assert_true (clipboard_text_to_file (NULL, NULL, NULL, (gpointer) "one\ntwo\n"));
    text = clip_text ();
    mctest_assert_str_eq (text, "one\ntwo\n");
    g_free (text);
    mctest_assert_false (clipboard_paste_is_column (clip, "one\ntwo\n", 8));

    text = from_file (&len);
    mctest_assert_str_eq (text, "one\ntwo\n");
    ck_assert_uint_eq (len, 8);
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no text: nothing written, the event says so */
START_TEST (test_text_none)
{
    mctest_assert_false (clipboard_text_to_file (NULL, NULL, NULL, NULL));
    mctest_assert_false (g_file_test (clip, G_FILE_TEST_EXISTS));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no clipfile, or an empty one: nothing to paste */
START_TEST (test_from_file_empty)
{
    size_t len = 1;

    mctest_assert_null (from_file (&len));
    ck_assert_uint_eq (len, 0);

    mctest_assert_true (g_file_set_contents (clip, "", 0, NULL));
    mctest_assert_null (from_file (&len));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the clipfile kept as it is, NUL bytes and all */
START_TEST (test_from_file_nul)
{
    char *text;
    size_t len;

    mctest_assert_true (g_file_set_contents (clip, "a\0b", 3, NULL));
    text = from_file (&len);
    ck_assert_uint_eq (len, 3);
    ck_assert_int_eq (memcmp (text, "a\0b", 3), 0);
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the directory of the clipfile made when the editor never made it */
START_TEST (test_text_makes_dir)
{
    char *dir = g_path_get_dirname (clip);
    char *text;

    (void) g_rmdir (dir);
    mctest_assert_false (g_file_test (dir, G_FILE_TEST_IS_DIR));
    mctest_assert_true (clipboard_text_to_file (NULL, NULL, NULL, (gpointer) "made"));
    text = clip_text ();
    mctest_assert_str_eq (text, "made");
    g_free (text);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the command of the copy gets the clipfile at the end of its line */
START_TEST (test_to_ext_clip)
{
    char *out_path = g_build_filename (home, "copied", (char *) NULL);
    char *text = NULL;

    mctest_assert_true (clipboard_text_to_file (NULL, NULL, NULL, (gpointer) "to the system"));
    clipboard_store_path = g_strdup_printf ("cat > %s <", out_path);
    mctest_assert_true (clipboard_file_to_ext_clip (NULL, NULL, NULL, NULL));
    mctest_assert_true (g_file_get_contents (out_path, &text, NULL, NULL));
    mctest_assert_str_eq (text, "to the system");
    g_free (text);
    g_free (out_path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with no command of the copy, nothing run */
START_TEST (test_to_ext_clip_none)
{
    mctest_assert_true (clipboard_file_to_ext_clip (NULL, NULL, NULL, NULL));
    clipboard_store_path = g_strdup ("");
    mctest_assert_true (clipboard_file_to_ext_clip (NULL, NULL, NULL, NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* what the command of the paste writes becomes the clipfile, and its info goes */
START_TEST (test_from_ext_clip)
{
    char *text;

    clipboard_info_write (clip, "0123456789abcdef0123456789abcdef", TRUE, "UTF-8");
    mctest_assert_true (g_file_set_contents (clip, "old", -1, NULL));
    clipboard_paste_path = g_strdup ("printf 'from the system'");
    mctest_assert_true (clipboard_file_from_ext_clip (NULL, NULL, NULL, NULL));
    text = clip_text ();
    mctest_assert_str_eq (text, "from the system");
    g_free (text);
    mctest_assert_false (clipboard_paste_is_column (clip, "from the system", 15));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a command of the paste that writes nothing leaves the clipfile; none set runs nothing */
START_TEST (test_from_ext_clip_nothing)
{
    char *text;

    mctest_assert_true (g_file_set_contents (clip, "kept", -1, NULL));
    clipboard_paste_path = g_strdup ("true");
    mctest_assert_true (clipboard_file_from_ext_clip (NULL, NULL, NULL, NULL));
    text = clip_text ();
    mctest_assert_str_eq (text, "kept");
    g_free (text);

    g_free (clipboard_paste_path);
    clipboard_paste_path = NULL;
    mctest_assert_true (clipboard_file_from_ext_clip (NULL, NULL, NULL, NULL));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;
    int result;
    const char *argv[] = { "rm", "-rf", NULL, NULL };

    home = g_dir_make_tmp ("clipboard_events_XXXXXX", NULL);
    g_assert_nonnull (home);
    g_setenv ("HOME", home, TRUE);
    g_setenv ("XDG_CONFIG_HOME", home, TRUE);
    g_setenv ("XDG_DATA_HOME", home, TRUE);
    g_setenv ("XDG_CACHE_HOME", home, TRUE);
    mc_config_init_config_paths (NULL);

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_text_roundtrip);
    tcase_add_test (tc_core, test_text_none);
    tcase_add_test (tc_core, test_from_file_empty);
    tcase_add_test (tc_core, test_from_file_nul);
    tcase_add_test (tc_core, test_text_makes_dir);
    tcase_add_test (tc_core, test_to_ext_clip);
    tcase_add_test (tc_core, test_to_ext_clip_none);
    tcase_add_test (tc_core, test_from_ext_clip);
    tcase_add_test (tc_core, test_from_ext_clip_nothing);

    result = mctest_run_all (tc_core);

    mc_config_deinit_config_paths ();
    argv[2] = home;
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (home);

    return result;
}
