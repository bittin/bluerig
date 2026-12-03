/*
   lib/editor-plugin.c: the plugins added by hand, refused when they are not whole, and found as
   modules in the directories of BLUERIG_PLUGINS_DIR and of the user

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

#define TEST_SUITE_NAME "/lib/editor_plugin"

#include "tests/mctest.h"

#include <glib/gstdio.h>

#include "lib/editor-plugin.h"
#include "lib/mcconfig.h"
#include "lib/plugin-prefs.h"
#include "lib/strutil.h"

/*** file scope variables ************************************************************************/

/* the home of the test */
static char *home = NULL;

/*** file scope functions ************************************************************************/

static void *
plugin_open (mc_editor_host_t *host, void *editor_dialog)
{
    (void) host;
    (void) editor_dialog;
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void
plugin_close (void *plugin_data)
{
    (void) plugin_data;
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    char *dir;

    home = g_dir_make_tmp ("bluerig-editor-plugin-XXXXXX", NULL);
    ck_assert_ptr_nonnull (home);
    g_setenv ("HOME", home, TRUE);
    dir = g_build_filename (home, ".config", (char *) NULL);
    g_setenv ("XDG_CONFIG_HOME", dir, TRUE);
    g_free (dir);
    dir = g_build_filename (home, ".local", "share", (char *) NULL);
    g_setenv ("XDG_DATA_HOME", dir, TRUE);
    g_free (dir);
    dir = g_build_filename (home, ".cache", (char *) NULL);
    g_setenv ("XDG_CACHE_HOME", dir, TRUE);
    g_free (dir);
    // the settings are saved converted to UTF-8
    str_init_strings (NULL);
    mc_config_init_config_paths (NULL);
    // what load_setup () opens: with it the plugins switched off are read
    mc_global.main_config = mc_config_init (NULL, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", home, NULL };

    mc_editor_plugins_shutdown ();
    mc_config_deinit (mc_global.main_config);
    mc_global.main_config = NULL;
    mc_config_deinit_config_paths ();
    str_uninit_strings ();
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (home);
    home = NULL;
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* a plugin added once and found by its name; one of another version, without its callbacks,
   switched off by the user or added again refused */
START_TEST (test_add)
{
    static const mc_editor_plugin_t good = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION,
        .name = "good",
        .open = plugin_open,
        .close = plugin_close,
    };
    static const mc_editor_plugin_t old = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION - 1,
        .name = "old",
        .open = plugin_open,
        .close = plugin_close,
    };
    static const mc_editor_plugin_t old_nameless = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION - 1,
    };
    static const mc_editor_plugin_t no_close = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION,
        .name = "no-close",
        .open = plugin_open,
    };
    static const mc_editor_plugin_t no_open = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION,
        .name = "no-open",
        .close = plugin_close,
    };
    static const mc_editor_plugin_t nameless = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION,
        .open = plugin_open,
        .close = plugin_close,
    };
    static const mc_editor_plugin_t off = {
        .api_version = MC_EDITOR_PLUGIN_API_VERSION,
        .name = "off",
        .open = plugin_open,
        .close = plugin_close,
    };

    ck_assert_ptr_null (mc_editor_plugin_list ());
    ck_assert (!mc_editor_plugin_add (NULL));
    ck_assert (!mc_editor_plugin_add (&old));
    ck_assert (!mc_editor_plugin_add (&old_nameless));
    ck_assert (!mc_editor_plugin_add (&no_close));
    ck_assert (!mc_editor_plugin_add (&no_open));
    ck_assert (!mc_editor_plugin_add (&nameless));
    mc_plugin_prefs_set_disabled (MC_PLUGIN_KIND_EDITOR, "off", TRUE);
    ck_assert (!mc_editor_plugin_add (&off));
    ck_assert (mc_editor_plugin_add (&good));
    ck_assert (!mc_editor_plugin_add (&good));

    ck_assert_int_eq (g_slist_length ((GSList *) mc_editor_plugin_list ()), 1);
    ck_assert_ptr_eq (mc_editor_plugin_find_by_name ("good"), &good);
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("old"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("off"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name (NULL));

    mc_editor_plugins_shutdown ();
    ck_assert_ptr_null (mc_editor_plugin_list ());
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("good"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the modules of BLUERIG_PLUGINS_DIR and of the user: only a whole plugin, not switched off, is
   added, once; what is no module or has no entry is passed; a second load does nothing */
START_TEST (test_load)
{
    char *user_dir, *path, *dirs, *text;
    gsize len;

    user_dir = g_build_filename (home, ".local", "lib", "bluerig", "plugins", (char *) NULL);
    ck_assert_int_eq (g_mkdir_with_parents (user_dir, 0700), 0);
    // no module, for all its name says
    path = g_build_filename (user_dir, "broken.so", (char *) NULL);
    ck_assert (g_file_set_contents (path, "not a module", -1, NULL));
    g_free (path);
    path = g_build_filename (user_dir, "readme.txt", (char *) NULL);
    ck_assert (g_file_set_contents (path, "not a module either", -1, NULL));
    g_free (path);
    // the same plugin in the directory of the user too: once in the list
    ck_assert (g_file_get_contents (TEST_EDITOR_PLUGIN_GOOD, &text, &len, NULL));
    path = g_build_filename (user_dir, "again.so", (char *) NULL);
    ck_assert (g_file_set_contents (path, text, (gssize) len, NULL));
    g_free (path);
    g_free (text);

    mc_plugin_prefs_set_disabled (MC_PLUGIN_KIND_EDITOR, "fixture-disabled", TRUE);
    // an empty part and a directory that is not there are passed
    dirs = g_strconcat (G_SEARCHPATH_SEPARATOR_S, "/no/such/dir", G_SEARCHPATH_SEPARATOR_S,
                        TEST_EDITOR_PLUGIN_DIR, (char *) NULL);
    g_setenv ("BLUERIG_PLUGINS_DIR", dirs, TRUE);
    g_free (dirs);

    mc_editor_plugins_load ();

    ck_assert_ptr_nonnull (mc_editor_plugin_find_by_name ("fixture-good"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-disabled"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-null"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-version"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-no-close"));
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-no-entry"));

    // loaded once: the plugins shut down stay so
    mc_editor_plugins_shutdown ();
    mc_editor_plugins_load ();
    ck_assert_ptr_null (mc_editor_plugin_find_by_name ("fixture-good"));

    g_unsetenv ("BLUERIG_PLUGINS_DIR");
    g_free (user_dir);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_add);
    tcase_add_test (tc_core, test_load);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
