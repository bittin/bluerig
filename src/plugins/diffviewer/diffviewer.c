/*
   Two-panel comparison for bluerig, based on the M-Commander diff viewer.

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   This file is part of M-Commander.

   M-Commander is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   M-Commander is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <config.h>

#include <string.h>
#include <unistd.h>

#include "lib/global.h"
#include "lib/editor-plugin.h"
#include "lib/plugin-service.h"
#include "lib/tty/tty.h"
#include "lib/util.h"

#include "diffviewer-limits.h"
#include "ydiff.h"

#define DIFFVIEWER_SERVICE "diffviewer"

typedef struct
{
    char *file[DIFF_COUNT];
    WDiff *view;
} comparison_t;

typedef struct
{
    mc_editor_host_t *host;
    GHashTable *views;
    guint64 last_id;
} diffviewer_t;

const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* --------------------------------------------------------------------------------------------- */

static void
comparison_free (gpointer data)
{
    comparison_t *cmp = data;
    guint i;

    if (cmp->view != NULL)
        dview_embedded_free (cmp->view);
    for (i = 0; i < G_N_ELEMENTS (cmp->file); i++)
        if (cmp->file[i] != NULL)
        {
            unlink (cmp->file[i]);
            g_free (cmp->file[i]);
        }
    g_free (cmp);
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
comparison_source (GVariant *args, const char *key, const char *label, char **file)
{
    GVariant *bytes = g_variant_lookup_value (args, key, G_VARIANT_TYPE_BYTESTRING);
    const char *text, *suffix;
    gsize len;
    int fd;
    gboolean ok = FALSE;

    if (bytes == NULL)
        return FALSE;
    text = g_variant_get_fixed_array (bytes, &len, sizeof (guint8));
    if (len > DIFFVIEWER_MAX_BYTES || (len > 0 && memchr (text, '\0', len) != NULL))
        goto done;

    suffix = strrchr (x_basename (label), '.');
    fd = mc_mkstemps (file, "bluerig-diff", suffix);
    if (fd >= 0)
    {
        close (fd);
        ok = g_file_set_contents (*file, text != NULL ? text : "", (gssize) len, NULL);
    }

done:
    g_variant_unref (bytes);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
comparison_open (diffviewer_t *plugin, GVariant *args)
{
    comparison_t *cmp;
    const char *left, *right, *result = NULL, *left_name, *right_name;
    guint64 *id;
    guint width = 0, side, line;
    int first_change = -1;

    if (!g_variant_lookup (args, "left-title", "&s", &left)
        || !g_variant_lookup (args, "right-title", "&s", &right))
        return NULL;
    left_name = left;
    right_name = right;
    (void) g_variant_lookup (args, "left-name", "^&ay", &left_name);
    (void) g_variant_lookup (args, "right-name", "^&ay", &right_name);
    cmp = g_new0 (comparison_t, 1);
    (void) g_variant_lookup (args, "result-title", "&s", &result);
    if (comparison_source (args, "left", left_name, &cmp->file[DIFF_LEFT])
        && comparison_source (args, "right", right_name, &cmp->file[DIFF_RIGHT])
        && (result == NULL || comparison_source (args, "base", result, &cmp->file[DIFF_MERGED])))
        cmp->view = dview_embedded_new (cmp->file[DIFF_LEFT], cmp->file[DIFF_RIGHT], left, right,
                                        cmp->file[DIFF_MERGED], result, left_name, right_name);
    if (cmp->view == NULL)
    {
        comparison_free (cmp);
        return NULL;
    }

    for (side = 0; side < (guint) cmp->view->nfiles; side++)
        for (line = 0; line < cmp->view->a[side]->len; line++)
        {
            const DIFFLN *row = &g_array_index (cmp->view->a[side], DIFFLN, line);

            if (row->line != 0)
                width = MAX (width, (guint) row->u.len);
            if (side == DIFF_LEFT && first_change < 0 && row->ch != ' ')
                first_change = (int) line;
        }
    id = g_new (guint64, 1);
    *id = ++plugin->last_id;
    g_hash_table_insert (plugin->views, id, cmp);
    return g_variant_new ("(tuui)", *id, cmp->view->a[DIFF_LEFT]->len, width, first_change);
}

/* --------------------------------------------------------------------------------------------- */

static GVariant *
diffviewer_call (void *data, const char *method, GVariant *args, GError **error)
{
    diffviewer_t *plugin = data;
    comparison_t *cmp;
    guint64 id;

    if (strcmp (method, "available") == 0)
        return g_variant_new_boolean (TRUE);
    if (strcmp (method, "compare") == 0)
        return comparison_open (plugin, args);
    if (!g_variant_lookup (args, "id", "t", &id))
        return NULL;
    if (strcmp (method, "close") == 0)
        return g_variant_new_boolean (g_hash_table_remove (plugin->views, &id));

    cmp = g_hash_table_lookup (plugin->views, &id);
    if (cmp == NULL)
        return NULL;
    if (strcmp (method, "draw") == 0)
    {
        WRect area;
        int top, offset, side;
        gboolean focused = FALSE;

        if (!g_variant_lookup (args, "area", "(iiiiii)", &area.y, &area.x, &area.cols, &area.lines,
                               &top, &offset)
            || area.x < 0 || area.y < 0 || area.cols < 20 || area.lines < 4
            || area.cols > COLS - area.x || area.lines > LINES - area.y)
            return NULL;
        (void) g_variant_lookup (args, "focused", "b", &focused);
        // the side of two files the keys are on, in the double frame
        if (g_variant_lookup (args, "active", "i", &side) && cmp->view->nfiles == 2
            && (side == DIFF_LEFT || side == DIFF_RIGHT))
            cmp->view->active = side;
        dview_embedded_draw (cmp->view, &area, top, offset, focused);
        return g_variant_new_boolean (TRUE);
    }
    if (strcmp (method, "mark") == 0)
    {
        int side, from = 0, to = 0, from_col = 0, to_col = G_MAXINT;

        // the columns: whole lines when there are none
        if (!g_variant_lookup (args, "side", "i", &side)
            || (side >= 0
                && (!g_variant_lookup (args, "from", "i", &from)
                    || !g_variant_lookup (args, "to", "i", &to))))
            return NULL;
        (void) g_variant_lookup (args, "from_col", "i", &from_col);
        (void) g_variant_lookup (args, "to_col", "i", &to_col);
        if (!dview_embedded_mark (cmp->view, side, from, from_col, to, to_col))
            return NULL;
        return g_variant_new_boolean (TRUE);
    }
    if (strcmp (method, "width") == 0)
    {
        int side, row;

        if (!g_variant_lookup (args, "side", "i", &side)
            || !g_variant_lookup (args, "row", "i", &row))
            return NULL;
        return g_variant_new_int32 (dview_embedded_width (cmp->view, side, row));
    }
    if (strcmp (method, "cells") == 0)
    {
        int side, row, from, to;

        if (!g_variant_lookup (args, "side", "i", &side)
            || !g_variant_lookup (args, "row", "i", &row)
            || !g_variant_lookup (args, "from", "i", &from)
            || !g_variant_lookup (args, "to", "i", &to))
            return NULL;
        return g_variant_new_int32 (dview_embedded_cells (cmp->view, side, row, from, to));
    }
    if (strcmp (method, "column-at") == 0)
    {
        int side, row, from, cell;

        if (!g_variant_lookup (args, "side", "i", &side)
            || !g_variant_lookup (args, "row", "i", &row)
            || !g_variant_lookup (args, "from", "i", &from)
            || !g_variant_lookup (args, "cell", "i", &cell))
            return NULL;
        return g_variant_new_int32 (dview_embedded_column_at (cmp->view, side, row, from, cell));
    }
    if (strcmp (method, "gutter") == 0)
        return g_variant_new_int32 (dview_embedded_gutter (cmp->view));
    if (strcmp (method, "marked") == 0)
    {
        char *text = dview_embedded_marked_text (cmp->view);
        GVariant *reply;

        if (text == NULL)
            return NULL;
        reply = g_variant_new_bytestring (text);
        g_free (text);
        return reply;
    }
    if (strcmp (method, "take") == 0)
    {
        int row, to, start = 0;
        GString *text;
        GVariant *bytes;

        if (!g_variant_lookup (args, "row", "i", &row) || !g_variant_lookup (args, "to", "i", &to))
            return NULL;
        text = dview_embedded_take (cmp->view, row, to, &start);
        if (text == NULL)
            return NULL;
        bytes =
            g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, text->str, text->len, sizeof (guint8));
        g_string_free (text, TRUE);
        return g_variant_new ("(@ayi)", bytes, start);
    }
    if (strcmp (method, "choose") == 0)
    {
        int row;
        gboolean right, add;

        if (!g_variant_lookup (args, "row", "i", &row)
            || !g_variant_lookup (args, "right", "b", &right)
            || !g_variant_lookup (args, "add", "b", &add)
            || !dview_embedded_choose (cmp->view, row, right, add))
            return NULL;
        return g_variant_new ("(ub)", cmp->view->a[DIFF_LEFT]->len, cmp->view->merged[DIFF_MERGED]);
    }
    if (strcmp (method, "position") == 0 && cmp->view->nfiles == 2)
    {
        const GArray *lines = cmp->view->a[DIFF_RIGHT];
        int line, row;

        if (g_variant_lookup (args, "line", "i", &line) && line > 0)
        {
            int last = -1;

            for (guint i = 0; i < lines->len; i++)
            {
                const int number = g_array_index (lines, DIFFLN, i).line;

                if (number >= line)
                    return g_variant_new_int32 ((int) i);
                if (number > 0)
                    last = (int) i;
            }
            return g_variant_new_int32 (last);
        }
        if (g_variant_lookup (args, "row", "i", &row) && row >= 0 && (guint) row < lines->len)
        {
            for (guint i = (guint) row; i < lines->len; i++)
            {
                line = g_array_index (lines, DIFFLN, i).line;
                if (line > 0)
                    return g_variant_new_int32 (line);
            }
            for (int i = row - 1; i >= 0; i--)
            {
                line = g_array_index (lines, DIFFLN, i).line;
                if (line > 0)
                    return g_variant_new_int32 (line);
            }
        }
        return g_variant_new_int32 (-1);
    }
    if (strcmp (method, "change") == 0)
    {
        const GArray *lines = cmp->view->a[DIFF_LEFT];
        gboolean forward;
        int top, row, step;

        if (cmp->view->nfiles != 2 || !g_variant_lookup (args, "top", "i", &top) || top < 0
            || (guint) top >= lines->len || !g_variant_lookup (args, "forward", "b", &forward))
            return NULL;
        step = forward ? 1 : -1;
        if (!forward)
            while (top >= 0 && g_array_index (lines, DIFFLN, top).ch != ' ')
                top--;
        for (row = top + step; row >= 0 && (guint) row < lines->len; row += step)
            if (g_array_index (lines, DIFFLN, row).ch != ' '
                && (row == 0 || g_array_index (lines, DIFFLN, row - 1).ch == ' '))
                return g_variant_new_int32 (row);
        return g_variant_new_int32 (-1);
    }
    if (strcmp (method, "conflict") == 0)
    {
        int row;
        gboolean forward;

        if (!g_variant_lookup (args, "row", "i", &row)
            || !g_variant_lookup (args, "forward", "b", &forward))
            return NULL;
        return g_variant_new_int32 (dview_embedded_conflict (cmp->view, row, forward));
    }
    if (strcmp (method, "saved") == 0)
    {
        cmp->view->merged[DIFF_MERGED] = FALSE;
        return g_variant_new_boolean (TRUE);
    }
    if (strcmp (method, "result") == 0)
    {
        char *text;
        gsize length;
        GVariant *bytes;
        guint conflicts = 0, i;

        if (cmp->view->nfiles != 3
            || !g_file_get_contents (cmp->view->merge_tmp, &text, &length, error))
            return NULL;
        bytes = g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, text, length, sizeof (guint8));
        g_free (text);
        for (i = 0; i < cmp->view->bchunks->len; i++)
        {
            const MERGE3_CHUNK *chunk = &g_array_index (cmp->view->bchunks, MERGE3_CHUNK, i);
            const MERGE3_CHOICE *choice = &g_array_index (cmp->view->choices, MERGE3_CHOICE, i);

            if (chunk->kind == MERGE3_CONFLICT && choice->nparts == 0 && !choice->by_hand)
                conflicts++;
        }
        return g_variant_new ("(@ayu)", bytes, conflicts);
    }
    if (strcmp (method, "find") == 0)
    {
        int top;
        gboolean prompt;

        if (!g_variant_lookup (args, "top", "i", &top)
            || !g_variant_lookup (args, "prompt", "b", &prompt))
            return NULL;
        cmp->view->skip_rows = top;
        if (prompt)
            dview_search_cmd (cmp->view);
        else
            dview_continue_search_cmd (cmp->view);
        return g_variant_new_int32 (cmp->view->skip_rows);
    }
    g_set_error (error, MC_SERVICE_ERROR, MC_SERVICE_ERROR_METHOD, "diffviewer: no method %s",
                 method);
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static void *
diffviewer_open (mc_editor_host_t *host, void *editor_dialog)
{
    diffviewer_t *plugin = g_new0 (diffviewer_t, 1);

    (void) editor_dialog;
    if (host->service_register == NULL
        || !host->service_register (host, DIFFVIEWER_SERVICE, diffviewer_call, plugin, NULL))
    {
        g_free (plugin);
        return NULL;
    }
    plugin->host = host;
    plugin->views = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, comparison_free);
    return plugin;
}

/* --------------------------------------------------------------------------------------------- */

static void
diffviewer_close (void *data)
{
    diffviewer_t *plugin = data;

    plugin->host->service_unregister (plugin->host, DIFFVIEWER_SERVICE);
    g_hash_table_unref (plugin->views);
    g_free (plugin);
}

/* --------------------------------------------------------------------------------------------- */

static const mc_editor_plugin_t diffviewer_plugin = {
    .api_version = MC_EDITOR_PLUGIN_API_VERSION,
    .name = DIFFVIEWER_SERVICE,
    .display_name = N_ ("Diff viewer"),
    .open = diffviewer_open,
    .close = diffviewer_close,
    .summary = N_ ("Side-by-side file comparison"),
};

const mc_editor_plugin_t *
mc_editor_plugin_register (void)
{
    return &diffviewer_plugin;
}
