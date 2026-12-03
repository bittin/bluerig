/*
   An editor plugin for the loader of lib/editor-plugin.c to find: built once for every way a
   module can be, by FIXTURE_NAME, FIXTURE_NULL, FIXTURE_VERSION, FIXTURE_NO_CLOSE and
   FIXTURE_NO_ENTRY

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

#include <config.h>

#include "lib/editor-plugin.h"

/*** file scope functions ************************************************************************/

static void *
fixture_open (mc_editor_host_t *host, void *editor_dialog)
{
    (void) host;
    (void) editor_dialog;
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

#ifndef FIXTURE_NO_CLOSE
static void
fixture_close (void *plugin_data)
{
    (void) plugin_data;
}
#endif

/* --------------------------------------------------------------------------------------------- */

#ifndef FIXTURE_VERSION
#define FIXTURE_VERSION MC_EDITOR_PLUGIN_API_VERSION
#endif

static const mc_editor_plugin_t fixture = {
    .api_version = FIXTURE_VERSION,
    .name = FIXTURE_NAME,
    .display_name = FIXTURE_NAME,
    .open = fixture_open,
#ifndef FIXTURE_NO_CLOSE
    .close = fixture_close,
#endif
};

/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

#ifdef FIXTURE_NO_ENTRY
const mc_editor_plugin_t *fixture_register (void);

const mc_editor_plugin_t *
fixture_register (void)
#else
const mc_editor_plugin_t *mc_editor_plugin_register (void);

const mc_editor_plugin_t *
mc_editor_plugin_register (void)
#endif
{
#ifdef FIXTURE_NULL
    (void) fixture;
    return NULL;
#else
    return &fixture;
#endif
}

/* --------------------------------------------------------------------------------------------- */
