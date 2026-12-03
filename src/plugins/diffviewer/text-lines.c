/*
   The lines of a file read whole, and the merge of their ranges.

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   Written by:
   Ilia Maslakov <il.smind@gmail.com>, 2026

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

/** \file text-lines.c
 *  \brief Source: the lines of a file read whole, and the merge of their ranges
 */

#include <config.h>

#include "text-lines.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

/*** file scope type declarations ****************************************************************/

/*** forward declarations (file scope functions) *************************************************/

/*** file scope variables ************************************************************************/

/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/*** public functions ****************************************************************************/
/* --------------------------------------------------------------------------------------------- */

void
text_lines_take (text_lines_t *t, char *data, gsize len)
{
    gsize i, pos;

    t->data = data;
    t->len = len;
    t->start = g_array_new (FALSE, FALSE, sizeof (gsize));
    pos = 0;
    for (i = 0; i < len; i++)
        if (data[i] == '\n')
        {
            g_array_append_val (t->start, pos);
            pos = i + 1;
        }
    if (pos < len)
        g_array_append_val (t->start, pos);
    g_array_append_val (t->start, len);
}

/* --------------------------------------------------------------------------------------------- */

gboolean
text_lines_load (text_lines_t *t, const char *filename)
{
    char *data;
    gsize len;

    t->data = NULL;
    t->start = NULL;
    if (!g_file_get_contents (filename, &data, &len, NULL))
        return FALSE;
    text_lines_take (t, data, len);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

void
text_lines_free (text_lines_t *t)
{
    g_free (t->data);
    t->data = NULL;
    if (t->start != NULL)
        g_array_free (t->start, TRUE);
    t->start = NULL;
}

/* --------------------------------------------------------------------------------------------- */

const char *
text_lines_range (const text_lines_t *t, int first, int count, gsize *len)
{
    gsize from, to;

    from = g_array_index (t->start, gsize, first);
    to = g_array_index (t->start, gsize, first + count);
    *len = to - from;
    return t->data + from;
}

/* --------------------------------------------------------------------------------------------- */

int
text_lines_count (const text_lines_t *t)
{
    return (int) t->start->len - 1;
}

/* --------------------------------------------------------------------------------------------- */

gboolean
text_lines_put (FILE *f, const text_lines_t *t, int first, int count)
{
    const char *p;
    gsize len;

    if (count <= 0)
        return TRUE;
    p = text_lines_range (t, first, count, &len);
    return fwrite (p, 1, len, f) == len;
}

/* --------------------------------------------------------------------------------------------- */

GString *
text_lines_join_parts (const text_lines_t *const *texts, const int *first, const int *count,
                       int nparts)
{
    GString *out = g_string_new (NULL);
    gboolean open_line = FALSE;  // the last line joined has no newline: a file's last one
    int i;

    for (i = 0; i < nparts; i++)
    {
        const char *p;
        gsize len;

        if (count[i] <= 0)
            continue;
        p = text_lines_range (texts[i], first[i], count[i], &len);
        if (len == 0)
            continue;
        if (open_line)
            g_string_append_c (out, '\n');
        g_string_append_len (out, p, (gssize) len);
        open_line = p[len - 1] != '\n';
    }
    return out;
}

/* --------------------------------------------------------------------------------------------- */

gboolean
text_lines_put_parts (FILE *f, const text_lines_t *const *texts, const int *first, const int *count,
                      int nparts)
{
    GString *out = text_lines_join_parts (texts, first, count, nparts);
    const gboolean ok = fwrite (out->str, 1, out->len, f) == out->len;

    g_string_free (out, TRUE);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */
