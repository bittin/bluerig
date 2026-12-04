/*
   tests/src/setup_ini.c -- unit tests for the settings of bluerig: the ini found, read and
   saved, the keys of the terminal defined from it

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

#define TEST_SUITE_NAME "/src/setup_ini"

#include "tests/mctest.h"

#include <glib/gstdio.h>

#include "lib/charsets.h"
#include "lib/fileloc.h"
#include "lib/mcconfig.h"
#include "lib/strutil.h"
#include "lib/tty/key.h"
#include "lib/util.h"

#include "src/clipboard.h"
#include "src/execute.h"
#include "src/setup.h"
#include "src/editor/edit.h"

/* the home of the test; the directories of the system there */
static char *home = NULL;
static char *sysconfig = NULL;
static char *share = NULL;
/* the ini of the user */
static char *user_ini = NULL;

/* --------------------------------------------------------------------------------------------- */

static void
write_file (const char *path, const char *text)
{
    char *dir = g_path_get_dirname (path);

    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    ck_assert (g_file_set_contents (path, text, -1, NULL));
    g_free (dir);
}

/* --------------------------------------------------------------------------------------------- */

/* @Before */
static void
setup (void)
{
    const char *argv[] = { "rm", "-rf", NULL, NULL };

    // what a test before left goes
    argv[2] = home;
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    // the directory of the settings of the user, as bluerig makes it at the start
    ck_assert (g_mkdir_with_parents (mc_config_get_path (), 0700) == 0);
    ck_assert (g_mkdir_with_parents (sysconfig, 0700) == 0);
    ck_assert (g_mkdir_with_parents (share, 0700) == 0);
    // the codepages bluerig knows, from the data of bluerig
    {
        char *list = NULL;
        char *path = g_build_filename (share, CHARSETS_LIST, (char *) NULL);

        ck_assert (g_file_get_contents (TEST_SHARE_DIR "/" CHARSETS_LIST, &list, NULL, NULL));
        write_file (path, list);
        g_free (path);
        g_free (list);
    }
    mc_global.sysconfig_dir = sysconfig;
    mc_global.share_data_dir = share;
    user_ini = mc_config_get_full_path (MC_CONFIG_FILE);
    g_setenv ("TERM", "xterm-test", TRUE);
    g_unsetenv ("KEYBOARD_KEY_TIMEOUT_US");
}

/* --------------------------------------------------------------------------------------------- */

/* @After */
static void
teardown (void)
{
    MC_PTR_FREE (user_ini);
}

/* --------------------------------------------------------------------------------------------- */

/* the options of the ini of the user read; those that make no sense get their defaults */
START_TEST (test_load)
{
    write_file (user_ini,
                "[bluerig]\n"
                "editor_visible_tabs=true\n"
                "pause_after_run=0\n"
                "editor_tab_spacing=0\n"
                "editor_word_wrap_line_length=-3\n"
                "editor_backup_extension=.bak\n"
                "[Layout]\n"
                "[Misc]\n"
                "clipboard_store=xclip -i\n"
                "clipboard_paste=xclip -o\n"
                "autodetect_codeset=UTF-8\n"
                "source_codepage=KOI8-R\n"
                "[Colors]\n"
                "base_color=normal=white,blue\n");
    g_setenv ("KEYBOARD_KEY_TIMEOUT_US", "12345", TRUE);
    load_setup ();
    mctest_assert_str_eq (setup_init (), user_ini);
    mctest_assert_true (edit_options.visible_tabs);
    ck_assert_int_eq (pause_after_run, 0);
    ck_assert_int_eq (option_tab_spacing, DEFAULT_TAB_SPACING);
    ck_assert_int_eq (edit_options.word_wrap_line_length, DEFAULT_WRAP_LINE_LENGTH);
    mctest_assert_str_eq (edit_options.backup_ext, ".bak");
    mctest_assert_str_eq (edit_options.filesize_threshold, "64M");
    mctest_assert_str_eq (clipboard_store_path, "xclip -i");
    mctest_assert_str_eq (clipboard_paste_path, "xclip -o");
    mctest_assert_true (is_autodetect_codeset_enabled);
    ck_assert_int_eq (mc_global.source_codepage, get_codepage_index ("KOI8-R"));
    ck_assert_int_ge (mc_global.source_codepage, 0);
    mctest_assert_str_eq (mc_global.tty.setup_color_string, "normal=white,blue");
    ck_assert_int_eq (old_esc_mode_timeout, 12345);
    done_setup ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no ini of the user: that of the system, then that of the data of bluerig */
START_TEST (test_system_ini)
{
    char *sys_ini = g_build_filename (sysconfig, "bluerig.ini", (char *) NULL);

    write_file (sys_ini, "[bluerig]\neditor_visible_spaces=true\n");
    load_setup ();
    mctest_assert_str_eq (setup_init (), sys_ini);
    mctest_assert_true (edit_options.visible_tws);
    done_setup ();
    g_free (sys_ini);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_share_ini)
{
    char *share_ini = g_build_filename (share, "bluerig.ini", (char *) NULL);

    write_file (share_ini, "[bluerig]\nauto_save_setup=false\n");
    load_setup ();
    mctest_assert_str_eq (setup_init (), share_ini);
    mctest_assert_false (auto_save_setup);
    done_setup ();
    g_free (share_ini);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no ini anywhere: the one of the user, to be made */
START_TEST (test_no_ini)
{
    load_setup ();
    mctest_assert_str_eq (setup_init (), user_ini);
    mctest_assert_false (is_autodetect_codeset_enabled);
    done_setup ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the options saved into the ini of the user */
START_TEST (test_save)
{
    char *text = NULL;

    load_setup ();
    edit_options.visible_tabs = TRUE;
    option_tab_spacing = 4;
    g_free (clipboard_store_path);
    clipboard_store_path = g_strdup ("wl-copy");
    mctest_assert_true (save_setup ());
    ck_assert (g_file_get_contents (user_ini, &text, NULL, NULL));
    ck_assert_msg (strstr (text, "editor_visible_tabs=true") != NULL, "%s", text);
    ck_assert_msg (strstr (text, "editor_tab_spacing=4") != NULL, "%s", text);
    ck_assert_msg (strstr (text, "clipboard_store=wl-copy") != NULL, "%s", text);
    g_free (text);
    done_setup ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the file of the keys the user taught bluerig: one for every terminal, its directory made */
START_TEST (test_term_keys_path)
{
    char *path = mc_term_keys_path ();
    char *want = g_build_filename (mc_config_get_path (), "term", "xterm-test", (char *) NULL);
    char *dir = g_path_get_dirname (path);

    mctest_assert_str_eq (path, want);
    mctest_assert_true (g_file_test (dir, G_FILE_TEST_IS_DIR));
    g_free (dir);
    g_free (path);
    g_free (want);

    g_setenv ("TERM", "", TRUE);
    path = mc_term_keys_path ();
    mctest_assert_true (g_str_has_suffix (path, "/term/unknown"));
    g_free (path);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the sequence a key has now, as Learn keys shows it; NULL with none */
static char *
sequence (const char *keyname)
{
    return tty_key_lookup_sequence (tty_normalize_keycode (tty_keyname_to_keycode (keyname, NULL)));
}

/* --------------------------------------------------------------------------------------------- */

/* the keys of the terminal: those of the defaults, of the terminal, of xterm for an xterm-*,
   of a section copied, of the ini of the user, and those the user taught */
START_TEST (test_key_defs)
{
    char *defaults = g_build_filename (sysconfig, MC_GLOBAL_CONFIG_FILE, (char *) NULL);
    char *taught;
    char *seq;

    write_file (defaults,
                "[terminal:general]\n"
                "f13=\\\\e[general13~\n"
                "[terminal:xterm]\n"
                "f14=\\\\e[xterm14~\n"
                "[terminal:xterm-test]\n"
                "copy=other\n"
                "f15=\\\\e[test15~;\\\\e[test15b~\n"
                "[terminal:other]\n"
                "f16=\\\\e[other16~\n"
                "nosuchkey=\\\\e[none~\n");
    write_file (user_ini, "[terminal:xterm-test]\nf17=\\\\e[user17~\n");
    load_setup ();
    taught = mc_term_keys_path ();
    // as Learn keys writes it: the escape itself
    write_file (taught, "[keys]\nf18=\033[taught18~\n");
    load_key_defs ();

    seq = sequence ("f13");
    mctest_assert_str_eq (seq, "\\e[general13~");
    g_free (seq);
    seq = sequence ("f14");
    mctest_assert_str_eq (seq, "\\e[xterm14~");
    g_free (seq);
    seq = sequence ("f15");
    mctest_assert_true (g_str_has_prefix (seq, "\\e[test15"));
    g_free (seq);
    seq = sequence ("f16");
    mctest_assert_str_eq (seq, "\\e[other16~");
    g_free (seq);
    seq = sequence ("f17");
    mctest_assert_str_eq (seq, "\\e[user17~");
    g_free (seq);
    seq = sequence ("f18");
    mctest_assert_str_eq (seq, "\\e[taught18~");
    g_free (seq);

    g_free (taught);
    g_free (defaults);
    done_setup ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;
    int result;
    const char *argv[] = { "rm", "-rf", NULL, NULL };

    home = g_dir_make_tmp ("setup_ini_XXXXXX", NULL);
    g_assert_nonnull (home);
    g_setenv ("HOME", home, TRUE);
    g_setenv ("XDG_CONFIG_HOME", home, TRUE);
    g_setenv ("XDG_DATA_HOME", home, TRUE);
    g_setenv ("XDG_CACHE_HOME", home, TRUE);
    mc_config_init_config_paths (NULL);
    // the strings in UTF-8, as on the terminal of the test
    str_init_strings ("UTF-8");
    sysconfig = g_build_filename (home, "etc", (char *) NULL);
    share = g_build_filename (home, "share", (char *) NULL);

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_load);
    tcase_add_test (tc_core, test_system_ini);
    tcase_add_test (tc_core, test_share_ini);
    tcase_add_test (tc_core, test_no_ini);
    tcase_add_test (tc_core, test_save);
    tcase_add_test (tc_core, test_term_keys_path);
    tcase_add_test (tc_core, test_key_defs);

    result = mctest_run_all (tc_core);

    str_uninit_strings ();
    mc_config_deinit_config_paths ();
    argv[2] = home;
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (sysconfig);
    g_free (share);
    g_free (home);

    return result;
}
