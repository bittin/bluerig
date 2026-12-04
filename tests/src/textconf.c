/*
   tests/src/textconf.c -- unit tests for what bluerig prints of itself: the version, the
   directories of its data, the plugins in them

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

#define TEST_SUITE_NAME "/src/textconf"

#include "tests/mctest.h"

#include <stdio.h>
#include <unistd.h>
#include <glib/gstdio.h>

#include "lib/fileloc.h"
#include "lib/mcconfig.h"
#include "lib/util.h"  // MC_PTR_FREE

#include "src/textconf.h"

/* the home of the test */
static char *home = NULL;
/* what is printed goes there */
static char *out_path = NULL;
static int saved_stdout = -1;

/* --------------------------------------------------------------------------------------------- */

/* stdout into the file of the test from now on */
static void
capture (void)
{
    int fd;

    fflush (stdout);
    saved_stdout = dup (STDOUT_FILENO);
    fd = open (out_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    ck_assert_int_ge (fd, 0);
    ck_assert_int_ge (dup2 (fd, STDOUT_FILENO), 0);
    close (fd);
}

/* --------------------------------------------------------------------------------------------- */

/* stdout back; what was printed */
static char *
captured (void)
{
    char *text = NULL;

    fflush (stdout);
    ck_assert_int_ge (dup2 (saved_stdout, STDOUT_FILENO), 0);
    close (saved_stdout);
    saved_stdout = -1;
    ck_assert (g_file_get_contents (out_path, &text, NULL, NULL));
    return text;
}

/* --------------------------------------------------------------------------------------------- */

#define ck_has(text, part)                                                                         \
    ck_assert_msg (strstr ((text), (part)) != NULL, "no [%s] in:\n%s", (part), (text))

/* --------------------------------------------------------------------------------------------- */

/* @Before */
static void
setup (void)
{
    out_path = g_build_filename (home, "out", (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* @After */
static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", NULL, NULL };

    (void) g_unlink (out_path);
    MC_PTR_FREE (out_path);
    // the plugins a test gave the user go with it
    argv[2] = g_build_filename (home, ".local", (char *) NULL);
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free ((char *) argv[2]);
}

/* --------------------------------------------------------------------------------------------- */

/* the version: the name, the libraries, the sizes of the types */
START_TEST (test_version)
{
    char *text;

    mc_global.mc_version = "9.8.7";
    capture ();
    show_version ();
    text = captured ();
    ck_has (text, PACKAGE_NAME " 9.8.7\n");
    ck_has (text, "Built with GLib ");
    // the library of the screen, S-Lang or ncurses
    ck_has (text, "Built with ");
#ifdef HAVE_SLANG
    ck_has (text, "Built with S-Lang");
#endif
    ck_has (text, "Data types:");
    ck_has (text, " int: 32;");
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the directory of the editor plugins of the user */
static char *
user_plugins (void)
{
    return g_build_filename (home, ".local", "lib", MC_USERCONF_DIR, "plugins", (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

/* the plugins of the user: those of the directory and of its subdirectories, nothing else */
START_TEST (test_plugins_in_dir)
{
    char *dir = user_plugins ();
    char *sub = g_build_filename (dir, "lsp", (char *) NULL);
    char *path, *text;

    ck_assert (g_mkdir_with_parents (sub, 0700) == 0);
    path = g_build_filename (dir, "spell.so", (char *) NULL);
    ck_assert (g_file_set_contents (path, "", 0, NULL));
    g_free (path);
    path = g_build_filename (sub, "lsp.dylib", (char *) NULL);
    ck_assert (g_file_set_contents (path, "", 0, NULL));
    g_free (path);
    path = g_build_filename (dir, "README", (char *) NULL);
    ck_assert (g_file_set_contents (path, "", 0, NULL));
    g_free (path);

    capture ();
    show_datadirs_extended ();
    text = captured ();
    path = g_strdup_printf ("    Editor plugins: %s\n", dir);
    ck_has (text, path);
    g_free (path);
    ck_has (text, "                   spell.so\n");
    ck_has (text, "                   lsp/lsp.dylib\n");
    ck_assert (strstr (text, "README") == NULL);
    g_free (text);
    g_free (sub);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the directory of the plugins of the user empty says none; not there, says so */
START_TEST (test_plugins_none)
{
    char *dir = user_plugins ();
    char *text, *line;

    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    capture ();
    show_datadirs_extended ();
    text = captured ();
    line = g_strdup_printf ("    Editor plugins: %s\n                   (none)\n", dir);
    ck_has (text, line);
    g_free (line);
    g_free (text);

    ck_assert (g_rmdir (dir) == 0);
    capture ();
    show_datadirs_extended ();
    text = captured ();
    line =
        g_strdup_printf ("    Editor plugins: %s\n                   (directory not found)\n", dir);
    ck_has (text, line);
    g_free (line);
    g_free (text);
    g_free (dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the directories: of the system, of the user, the files of the user in them */
START_TEST (test_datadirs)
{
    char *text, *line;

    mc_global.sysconfig_dir = (char *) "/etc/test-bluerig";
    mc_global.share_data_dir = (char *) "/usr/share/test-bluerig";
    capture ();
    show_datadirs_extended ();
    text = captured ();
    line = g_strdup_printf ("Home directory: %s\n", mc_config_get_home_dir ());
    ck_has (text, line);
    g_free (line);
    ck_has (text, "[System data]\n");
    ck_has (text, "    Config directory: /etc/test-bluerig\n");
    ck_has (text, "    Data directory:   /usr/share/test-bluerig\n");
    ck_has (text, "[User data]\n");
    line = g_strdup_printf ("    Config directory: %s/\n", mc_config_get_path ());
    ck_has (text, line);
    g_free (line);
    line =
        g_strdup_printf ("\t%-15s %s/%s\n", "macros:", mc_config_get_data_path (), MC_MACRO_FILE);
    ck_has (text, line);
    g_free (line);
    ck_has (text, "Cache directory:");
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

#ifdef ENABLE_CONFIGURE_ARGS
/* the options bluerig was configured with */
START_TEST (test_configure_options)
{
    char *text;

    capture ();
    show_configure_options ();
    text = captured ();
    ck_has (text, MC_CONFIGURE_ARGS "\n");
    g_free (text);
}
END_TEST
#endif

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;
    int result;
    const char *argv[] = { "rm", "-rf", NULL, NULL };

    home = g_dir_make_tmp ("textconf_XXXXXX", NULL);
    g_assert_nonnull (home);
    g_setenv ("HOME", home, TRUE);
    g_setenv ("XDG_CONFIG_HOME", home, TRUE);
    g_setenv ("XDG_DATA_HOME", home, TRUE);
    g_setenv ("XDG_CACHE_HOME", home, TRUE);
    mc_config_init_config_paths (NULL);

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_version);
    tcase_add_test (tc_core, test_plugins_in_dir);
    tcase_add_test (tc_core, test_plugins_none);
    tcase_add_test (tc_core, test_datadirs);
#ifdef ENABLE_CONFIGURE_ARGS
    tcase_add_test (tc_core, test_configure_options);
#endif

    result = mctest_run_all (tc_core);

    mc_config_deinit_config_paths ();
    argv[2] = home;
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (home);

    return result;
}
