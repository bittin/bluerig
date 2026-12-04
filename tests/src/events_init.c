/*
   tests/src/events_init.c -- unit tests for the events bluerig starts with: the runtime told
   once of the start and once of the end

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

#define TEST_SUITE_NAME "/src/events_init"

#include "tests/mctest.h"

#include "lib/event.h"
#include "lib/mcconfig.h"
#include "lib/runtime-events.h"
#include "lib/util.h"  // MC_PTR_FREE

#include "src/events_init.h"

/* what the subscribers heard */
static int startups, shutdowns;
static char *reason = NULL;
static char *config_dir = NULL;

/* --------------------------------------------------------------------------------------------- */

static mc_runtime_event_result_t
heard (gpointer runtime_context, const mc_runtime_event_snapshot_t *snapshot, gpointer user_data)
{
    (void) runtime_context;
    (void) user_data;

    if (snapshot->event_id == MC_RUNTIME_EVENT_STARTUP)
    {
        startups++;
        g_free (config_dir);
        config_dir = g_strdup (snapshot->data.startup.config_dir);
    }
    else
    {
        shutdowns++;
        g_free (reason);
        reason = g_strdup (snapshot->data.shutdown.reason);
    }
    return MC_RUNTIME_EVENT_PASS;
}

/* --------------------------------------------------------------------------------------------- */

/* @Before */
static void
setup (void)
{
    static int context;

    startups = shutdowns = 0;
    mctest_assert_true (events_init (NULL));
    ck_assert (
        mc_runtime_events_subscribe (&context, MC_RUNTIME_EVENT_STARTUP, 0, heard, NULL, NULL, NULL)
        != 0);
    ck_assert (mc_runtime_events_subscribe (&context, MC_RUNTIME_EVENT_SHUTDOWN, 0, heard, NULL,
                                            NULL, NULL)
               != 0);
}

/* --------------------------------------------------------------------------------------------- */

/* @After */
static void
teardown (void)
{
    mctest_assert_true (events_deinit (NULL));
    MC_PTR_FREE (reason);
    MC_PTR_FREE (config_dir);
}

/* --------------------------------------------------------------------------------------------- */

/* the start told once, with the directory of the settings; the end once after it */
START_TEST (test_start_and_end)
{
    mctest_assert_false (events_runtime_is_started ());
    events_publish_runtime_startup ();
    mctest_assert_true (events_runtime_is_started ());
    events_publish_runtime_startup ();
    ck_assert_int_eq (startups, 1);
    mctest_assert_str_eq (config_dir, mc_config_get_home_dir ());

    events_publish_runtime_shutdown ("quit");
    mctest_assert_false (events_runtime_is_started ());
    events_publish_runtime_shutdown ("quit");
    ck_assert_int_eq (shutdowns, 1);
    mctest_assert_str_eq (reason, "quit");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* any other reason of the end is a normal one */
START_TEST (test_end_normal)
{
    events_publish_runtime_startup ();
    events_publish_runtime_shutdown (NULL);
    mctest_assert_str_eq (reason, "normal");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no end told before the start */
START_TEST (test_end_before_start)
{
    events_publish_runtime_shutdown ("quit");
    ck_assert_int_eq (shutdowns, 0);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* after the events are gone and made again the start is told again */
START_TEST (test_again)
{
    events_publish_runtime_startup ();
    mctest_assert_true (events_deinit (NULL));
    mctest_assert_false (events_runtime_is_started ());
    events_publish_runtime_startup ();
    mctest_assert_true (events_init (NULL));
    events_publish_runtime_startup ();
    mctest_assert_true (events_runtime_is_started ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the events of the core bluerig answers are there */
START_TEST (test_core_events)
{
    mctest_assert_true (mc_event_present (MCEVENT_GROUP_CORE, "help"));
    mctest_assert_true (mc_event_present (MCEVENT_GROUP_CORE, "suspend"));
    mctest_assert_true (mc_event_present (MCEVENT_GROUP_CORE, "clipboard_text_to_file"));
    mctest_assert_true (mc_event_present (MCEVENT_GROUP_CORE, "clipboard_file_from_ext_clip"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_start_and_end);
    tcase_add_test (tc_core, test_end_normal);
    tcase_add_test (tc_core, test_end_before_start);
    tcase_add_test (tc_core, test_again);
    tcase_add_test (tc_core, test_core_events);

    return mctest_run_all (tc_core);
}
