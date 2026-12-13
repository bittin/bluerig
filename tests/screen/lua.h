/** \file lua.h
 *  \brief Header: the scripts of Lua bluerig ships, in the editor on the screen of a test
 */

#ifndef MC__TESTS_SCREEN_LUA_H
#define MC__TESTS_SCREEN_LUA_H

#include "lib/extension-runtime.h"

#include "src/runtime-host.h"

/* --------------------------------------------------------------------------------------------- */

/* @from copied to @to, written by its owner alone, as Lua takes a directory of scripts */
static inline void
copy_secure (const char *from, const char *to)
{
    const char *cp[] = { "cp", "-r", from, to, NULL };
    const char *chmod[] = { "chmod", "-R", "go-w", to, NULL };
    int status = -1;

    ck_assert (g_spawn_sync (NULL, (char **) cp, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                             &status, NULL));
    ck_assert_int_eq (status, 0);
    ck_assert (g_spawn_sync (NULL, (char **) chmod, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL,
                             NULL, &status, NULL));
    ck_assert_int_eq (status, 0);
}

/* --------------------------------------------------------------------------------------------- */

/* The scripts and the modules of bluerig, after editor_setup () */
static inline void
lua_shipped (void)
{
    // a copy of the scripts bluerig ships: Lua takes no directory others may write to, and a
    // tree checked out in a container may be one
    char *copy = g_build_filename (home, "shipped", (char *) NULL);
    char *modules = g_build_filename (home, "modules", (char *) NULL);

    copy_secure (TEST_LUA_SCRIPTS_DIR, copy);
    g_setenv ("MC_LUA_TEST_SYSTEM_SCRIPTS_DIR", copy, TRUE);
    copy_secure (TEST_LUA_MODULES_DIR, modules);
    g_setenv ("MC_LUA_TEST_SYSTEM_MODULES_DIR", modules, TRUE);
    g_free (modules);
    g_free (copy);
}

/* --------------------------------------------------------------------------------------------- */

/* Lua with its scripts, before editor_start () */
static inline void
lua_load (void)
{
    GError *error = NULL;

    runtime_host_services_init ();
    mc_runtime_plugins_set_directory_for_tests (TEST_LUA_RUNTIME_DIR);
    ck_assert_msg (mc_runtime_plugins_load (&error), "%s", error != NULL ? error->message : "");
}

#endif
