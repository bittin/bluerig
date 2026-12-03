/*
   File difference viewer

   Copyright (C) 2007-2025
   Free Software Foundation, Inc.
   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   Written by:
   Daniel Borca <dborca@yahoo.com>, 2007
   Slava Zanko <slavazanko@gmail.com>, 2010, 2013
   Andrew Borodin <aborodin@vmail.ru>, 2010-2022
   Ilia Maslakov <il.smind@gmail.com>, 2010, 2026

   This file is part of the M-Commander
   a fork of GNU Midnight Commander.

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

#include <ctype.h>
#include <errno.h>
#include <stddef.h>  // ptrdiff_t
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "lib/global.h"
#include "lib/tty/tty.h"
#include "lib/tty/color.h"
#include "lib/tty/color-internal.h"  // FLAG_TRUECOLOR, tty_color_get_name_by_index()
#include "lib/tty/key.h"
#include "lib/skin.h"  // EDITOR_NORMAL_COLOR
#include "lib/util.h"
#include "lib/widget.h"
#include "lib/strutil.h"
#include "lib/charsets.h"
#include "lib/event.h"  // mc_event_raise()

#include "internal.h"
#include "text-lines.h"
#include "ydiff.h"
#include "src/util.h"

/*** global variables ****************************************************************************/

/*** file scope macro definitions ****************************************************************/

/* Keep mcdiff6's background colors for skins that predate the viewer. */
#define DIFFVIEWER_ADDED_COLOR       dview_skin_color ("added", "white", "green")
#define DIFFVIEWER_CHANGEDLINE_COLOR dview_skin_color ("changedline", "blue", "cyan")
#define DIFFVIEWER_CHANGEDNEW_COLOR  dview_skin_color ("changednew", "red", "cyan")
#define DIFFVIEWER_CHANGED_COLOR     dview_skin_color ("changed", "white", "cyan")
#define DIFFVIEWER_REMOVED_COLOR     dview_skin_color ("removed", "white", "red")
#define DIFFVIEWER_CONFLICT_COLOR    dview_skin_color ("conflict", "white", "red")
#define DIFFVIEWER_DIMFRAME_COLOR    dview_skin_color ("inactiveframe", "gray", NULL)
#define DIFFVIEWER_LINEMARK_COLOR    dview_skin_color ("linemark", "yellow", NULL)

static int
dview_skin_color (const char *name, const char *fg, const char *bg)
{
    if (mc_skin_color_is_set ("diffviewer", name))
        return mc_skin_color_get ("diffviewer", name);
    if (bg != NULL)
    {
        tty_color_pair_t pair = { (char *) fg, (char *) bg, NULL, 0 };

        return tty_try_alloc_color_pair (&pair, FALSE);
    }
    return mc_skin_color_on ("editor", "_default_", fg);
}

#define FILE_READ_BUF  4096
#define FILE_FLAG_TEMP (1 << 0)

#define ADD_CH         '+'
#define DEL_CH         '-'
#define CHG_CH         '*'
#define EQU_CH         ' '
#define CNF_CH         '!'

#define HDIFF_ENABLE   1
#define HDIFF_MINCTX   5
#define HDIFF_DEPTH    10

/* below this width a merge shows the middle and one side */
#define MERGE3_MIN_COLS 40

#define FILE_DIRTY(fs)                                                                             \
    do                                                                                             \
    {                                                                                              \
        (fs)->pos = 0;                                                                             \
        (fs)->len = 0;                                                                             \
    }                                                                                              \
    while (0)

/*** file scope type declarations ****************************************************************/

typedef struct
{
    const dview_syntax_t *ds;  // turns a run's color into a screen pair
    const syntax_run_t *runs;
    guint32 count;
    guint32 idx;
    guint32 upto;  // source byte at which the current run ends
} run_walk_t;

typedef struct
{
    int fg;
    int bg;
    gboolean mark;  // the changed-word mark had to go into an attribute
    int pair;
} compose_entry_t;

typedef enum
{
    FROM_LEFT_TO_RIGHT,
    FROM_RIGHT_TO_LEFT
} action_direction_t;

/*** forward declarations (file scope functions) *************************************************/

static int dview_frame_keep (int pair);
static int merge3_base_chunk_at (const WDiff *dview, int s, int e);

/*** file scope variables ************************************************************************/

/* How far a changed line, and a changed word inside it, have to sit from the
   ground; the same distances the skins were tuned to. */
#define LINE_DISTANCE      110.0
#define WORD_DISTANCE      185.0

#define COMPOSE_CACHE_SIZE 64

static compose_entry_t compose_cache[COMPOSE_CACHE_SIZE];
static int compose_cache_n = 0;

/* Temporary pairs taken for the frame being drawn: the composed ones and the few
   the states are moved to when the skin leaves the ground to the terminal. */
#define FRAME_PAIRS_MAX (COMPOSE_CACHE_SIZE + 8)

static int frame_pairs[FRAME_PAIRS_MAX];
static int frame_pairs_n = 0;

/* --------------------------------------------------------------------------------------------- */
/*** file scope functions ************************************************************************/
/* --------------------------------------------------------------------------------------------- */

static inline int
TAB_SKIP (int ts, int pos)
{
    if (ts > 0 && ts < 9)
        return ts - pos % ts;
    else
        return 8 - pos % 8;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Fill buffer by spaces
 *
 * @param buf buffer
 * @param n number of spaces
 * @param zero_terminate add a nul after @n spaces
 */
static void
fill_by_space (char *buf, size_t n, gboolean zero_terminate)
{
    memset (buf, ' ', n);
    if (zero_terminate)
        buf[n] = '\0';
}

/* --------------------------------------------------------------------------------------------- */

/* buffered I/O ************************************************************* */

/**
 * Try to open a temporary file.
 * @note the name is not altered if this function fails
 *
 * @param[out] name address of a pointer to store the temporary name
 * @return file descriptor on success, negative on error
 */

static int
open_temp (void **name)
{
    int fd;
    char *diff_file_name = NULL;

    fd = mc_mkstemps (&diff_file_name, "mcdiff", NULL);
    if (fd == -1)
    {
        file_error_message (_ ("Cannot create temporary diff file"), NULL);
        return -1;
    }

    *name = diff_file_name;
    return fd;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Allocate file structure and associate file descriptor to it.
 *
 * @param fd file descriptor
 * @return file structure
 */

static FBUF *
dview_fdopen (int fd)
{
    FBUF *fs;

    if (fd < 0)
        return NULL;

    fs = g_try_malloc (sizeof (FBUF));
    if (fs == NULL)
        return NULL;

    fs->buf = g_try_malloc (FILE_READ_BUF);
    if (fs->buf == NULL)
    {
        g_free (fs);
        return NULL;
    }

    fs->fd = fd;
    FILE_DIRTY (fs);
    fs->flags = 0;
    fs->data = NULL;

    return fs;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Free file structure without closing the file.
 *
 * @param fs file structure
 * @return 0 on success, non-zero on error
 */

static int
dview_ffree (FBUF *fs)
{
    int rv = 0;

    if ((fs->flags & FILE_FLAG_TEMP) != 0)
    {
        rv = unlink (fs->data);
        g_free (fs->data);
    }
    g_free (fs->buf);
    g_free (fs);
    return rv;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Open a binary temporary file in R/W mode.
 * @note the file will be deleted when closed
 *
 * @return file structure
 */
static FBUF *
dview_ftemp (void)
{
    int fd;
    FBUF *fs;

    fs = dview_fdopen (0);
    if (fs == NULL)
        return NULL;

    fd = open_temp (&fs->data);
    if (fd < 0)
    {
        dview_ffree (fs);
        return NULL;
    }

    fs->fd = fd;
    fs->flags = FILE_FLAG_TEMP;
    return fs;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Open a binary file in specified mode.
 *
 * @param filename file name
 * @param flags open mode, a combination of O_RDONLY, O_WRONLY, O_RDWR
 *
 * @return file structure
 */

static FBUF *
dview_fopen (const char *filename, int flags)
{
    int fd;
    FBUF *fs;

    fs = dview_fdopen (0);
    if (fs == NULL)
        return NULL;

    fd = open (filename, flags);
    if (fd < 0)
    {
        dview_ffree (fs);
        return NULL;
    }

    fs->fd = fd;
    return fs;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Read a line of bytes from file until newline or EOF.
 * @note does not stop on null-byte
 * @note buf will not be null-terminated
 *
 * @param buf destination buffer
 * @param size size of buffer
 * @param fs file structure
 *
 * @return number of bytes read
 */

static size_t
dview_fgets (char *buf, size_t size, FBUF *fs)
{
    size_t j = 0;

    do
    {
        int i;
        gboolean stop = FALSE;

        for (i = fs->pos; j < size && i < fs->len && !stop; i++, j++)
        {
            buf[j] = fs->buf[i];
            if (buf[j] == '\n')
                stop = TRUE;
        }
        fs->pos = i;

        if (j == size || stop)
            break;

        fs->pos = 0;
        fs->len = read (fs->fd, fs->buf, FILE_READ_BUF);
    }
    while (fs->len > 0);

    return j;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Seek into file.
 * @note avoids thrashing read cache when possible
 *
 * @param fs file structure
 * @param off offset
 * @param whence seek directive: SEEK_SET, SEEK_CUR or SEEK_END
 *
 * @return position in file, starting from beginning
 */

static off_t
dview_fseek (FBUF *fs, off_t off, int whence)
{
    off_t rv;

    if (fs->len != 0 && whence != SEEK_END)
    {
        rv = lseek (fs->fd, 0, SEEK_CUR);
        if (rv != -1)
        {
            if (whence == SEEK_CUR)
            {
                whence = SEEK_SET;
                off += rv - fs->len + fs->pos;
            }
            if (off - rv >= -fs->len && off - rv <= 0)
            {
                fs->pos = fs->len + off - rv;
                return off;
            }
        }
    }

    rv = lseek (fs->fd, off, whence);
    if (rv != -1)
        FILE_DIRTY (fs);
    return rv;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Seek to the beginning of file, thrashing read cache.
 *
 * @param fs file structure
 *
 * @return 0 if success, non-zero on error
 */

static off_t
dview_freset (FBUF *fs)
{
    off_t rv;

    rv = lseek (fs->fd, 0, SEEK_SET);
    if (rv != -1)
        FILE_DIRTY (fs);
    return rv;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Write bytes to file.
 * @note thrashes read cache
 *
 * @param fs file structure
 * @param buf source buffer
 * @param size size of buffer
 *
 * @return number of written bytes, -1 on error
 */

static ssize_t
dview_fwrite (FBUF *fs, const char *buf, size_t size)
{
    ssize_t rv;

    rv = write (fs->fd, buf, size);
    if (rv >= 0)
        FILE_DIRTY (fs);
    return rv;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Truncate file to the current position.
 * @note thrashes read cache
 *
 * @param fs file structure
 *
 * @return current file size on success, negative on error
 */

static off_t
dview_ftrunc (FBUF *fs)
{
    off_t off;

    off = lseek (fs->fd, 0, SEEK_CUR);
    if (off != -1)
    {
        int rv;

        rv = ftruncate (fs->fd, off);
        if (rv != 0)
            off = -1;
        else
            FILE_DIRTY (fs);
    }
    return off;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Close file.
 * @note if this is temporary file, it is deleted
 *
 * @param fs file structure
 * @return 0 on success, non-zero on error
 */

static int
dview_fclose (FBUF *fs)
{
    int rv = -1;

    if (fs != NULL)
    {
        rv = close (fs->fd);
        dview_ffree (fs);
    }

    return rv;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Get one character (byte) from string at given position
 *
 * @param str string
 * @param pos byte position
 *
 * @return first 8-bit character of @string at position @pos
 */

static int
dview_get_byte (const char *str, const size_t pos)
{
    return (unsigned char) str[pos];
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Get utf-8 character from string at given position
 *
 * @param str string
 * @param pos character position
 * @param len character length in bytes
 *
 * @return first Unicode character of @string at position @pos
 */

static int
dview_get_utf (const char *str, const size_t pos, int *len)
{
    const char *s = str + pos;
    const gunichar uni = g_utf8_get_char_validated (s, -1);

    int c;

    if (uni != (gunichar) (-1) && uni != (gunichar) (-2))
    {
        const char *next_ch = g_utf8_next_char (s);

        c = uni;
        *len = next_ch - s;
    }
    else
    {
        c = (unsigned char) (*s);
        *len = 1;
    }

    return c;
}

/* --------------------------------------------------------------------------------------------- */

/* diff parse *************************************************************** */

/**
 * Read decimal number from string.
 *
 * @param[in,out] str string to parse
 * @param[out] n extracted number
 * @return 0 if success, otherwise non-zero
 */

/* --------------------------------------------------------------------------------------------- */

static gboolean
printer_for (char ch, DFUNC printer, void *ctx, FBUF *f, int *line, off_t *off)
{
    size_t sz;
    char buf[BUFSIZ];

    sz = dview_fgets (buf, sizeof (buf), f);
    if (sz == 0)
        return FALSE;

    (*line)++;
    printer (ctx, ch, *line, *off, sz, buf);
    *off += sz;

    while (buf[sz - 1] != '\n')
    {
        sz = dview_fgets (buf, sizeof (buf), f);
        if (sz == 0)
        {
            printer (ctx, 0, 0, 0, 1, "\n");
            break;
        }

        printer (ctx, 0, 0, 0, sz, buf);
        *off += sz;
    }

    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Reparse and display file according to diff statements.
 *
 * @param ord DIFF_LEFT if 1st file is displayed , DIFF_RIGHT if 2nd file is displayed.
 * @param filename file name to display
 * @param ops list of diff statements
 * @param printer printf-like function to be used for displaying
 * @param ctx printer context
 *
 * @return 0 if success, otherwise non-zero
 */

static int
dff_reparse (diff_place_t ord, const char *filename, const GArray *ops, DFUNC printer, void *ctx)
{
    size_t i;
    FBUF *f;
    int line = 0;
    off_t off = 0;
    const DIFFCMD *op;
    diff_place_t eff;
    int add_cmd, del_cmd;

    f = dview_fopen (filename, O_RDONLY);
    if (f == NULL)
        return -1;

    if (ord != DIFF_LEFT)
        ord = DIFF_RIGHT;
    eff = ord;

    if (ord != DIFF_LEFT)
    {
        add_cmd = 'd';
        del_cmd = 'a';
    }
    else
    {
        add_cmd = 'a';
        del_cmd = 'd';
    }
#define F1 a[eff][0]
#define F2 a[eff][1]
#define T1 a[ord ^ 1][0]
#define T2 a[ord ^ 1][1]
    for (i = 0; i < ops->len; i++)
    {
        int n;

        op = &g_array_index (ops, DIFFCMD, i);

        n = op->F1;
        if (op->cmd != add_cmd)
            n--;

        while (line < n && printer_for (EQU_CH, printer, ctx, f, &line, &off))
            ;

        if (line != n)
            goto err;

        if (op->cmd == add_cmd)
            for (n = op->T2 - op->T1 + 1; n != 0; n--)
                printer (ctx, DEL_CH, 0, 0, 1, "\n");

        if (op->cmd == del_cmd)
        {
            for (n = op->F2 - op->F1 + 1;
                 n != 0 && printer_for (ADD_CH, printer, ctx, f, &line, &off); n--)
                ;

            if (n != 0)
                goto err;
        }

        if (op->cmd == 'c')
        {
            for (n = op->F2 - op->F1 + 1;
                 n != 0 && printer_for (CHG_CH, printer, ctx, f, &line, &off); n--)
                ;

            if (n != 0)
                goto err;

            for (n = op->T2 - op->T1 - (op->F2 - op->F1); n > 0; n--)
                printer (ctx, CHG_CH, 0, 0, 1, "\n");
        }
    }
#undef T2
#undef T1
#undef F2
#undef F1

    while (printer_for (EQU_CH, printer, ctx, f, &line, &off))
        ;

    dview_fclose (f);
    return 0;

err:
    dview_fclose (f);
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

/* horizontal diff ********************************************************** */

/**
 * Longest common substring.
 *
 * @param s first string
 * @param m length of first string
 * @param t second string
 * @param n length of second string
 * @param ret list of offsets for longest common substrings inside each string
 * @param min minimum length of common substrings
 *
 * @return 0 if success, nonzero otherwise
 */

static int
lcsubstr (const char *s, int m, const char *t, int n, GArray *ret, int min)
{
    int i, j;
    int *Lprev, *Lcurr;
    int z = 0;

    if (m < min || n < min)
    {
        // XXX early culling
        return 0;
    }

    Lprev = g_try_new0 (int, n + 1);
    if (Lprev == NULL)
        return -1;

    Lcurr = g_try_new0 (int, n + 1);
    if (Lcurr == NULL)
    {
        g_free (Lprev);
        return -1;
    }

    for (i = 0; i < m; i++)
    {
        int *L;

        L = Lprev;
        Lprev = Lcurr;
        Lcurr = L;
#ifdef USE_MEMSET_IN_LCS
        memset (Lcurr, 0, (n + 1) * sizeof (*Lcurr));
#endif
        for (j = 0; j < n; j++)
        {
#ifndef USE_MEMSET_IN_LCS
            Lcurr[j + 1] = 0;
#endif
            if (s[i] == t[j])
            {
                int v;

                v = Lprev[j] + 1;
                Lcurr[j + 1] = v;
                if (z < v)
                {
                    z = v;
                    g_array_set_size (ret, 0);
                }
                if (z == v && z >= min)
                {
                    int off0, off1;
                    size_t k;

                    off0 = i - z + 1;
                    off1 = j - z + 1;

                    for (k = 0; k < ret->len; k++)
                    {
                        PAIR *p = (PAIR *) g_array_index (ret, PAIR, k);
                        if ((*p)[0] == off0 || (*p)[1] >= off1)
                            break;
                    }
                    if (k == ret->len)
                    {
                        PAIR p2;

                        p2[0] = off0;
                        p2[1] = off1;
                        g_array_append_val (ret, p2);
                    }
                }
            }
        }
    }

    g_free (Lcurr);
    g_free (Lprev);
    return z;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Scan recursively for common substrings and build ranges.
 *
 * @param s first string
 * @param t second string
 * @param bracket current limits for both of the strings
 * @param min minimum length of common substrings
 * @param hdiff list of horizontal diff ranges to fill
 * @param depth recursion depth
 *
 * @return 0 if success, nonzero otherwise
 */

static gboolean
hdiff_multi (const char *s, const char *t, const BRACKET bracket, int min, GArray *hdiff,
             unsigned int depth)
{
    BRACKET p;

    if (depth-- != 0)
    {
        GArray *ret;
        BRACKET b;
        int len;
        gboolean ok = TRUE;

        ret = g_array_new (FALSE, TRUE, sizeof (PAIR));

        len = lcsubstr (s + bracket[DIFF_LEFT].off, bracket[DIFF_LEFT].len,
                        t + bracket[DIFF_RIGHT].off, bracket[DIFF_RIGHT].len, ret, min);
        if (ret->len != 0)
        {
            size_t k = 0;
            const PAIR *data = (const PAIR *) &g_array_index (ret, PAIR, 0);
            const PAIR *data2;

            b[DIFF_LEFT].off = bracket[DIFF_LEFT].off;
            b[DIFF_LEFT].len = (*data)[0];
            b[DIFF_RIGHT].off = bracket[DIFF_RIGHT].off;
            b[DIFF_RIGHT].len = (*data)[1];
            ok = hdiff_multi (s, t, b, min, hdiff, depth);

            for (k = 0; ok && k < ret->len - 1; k++)
            {
                data = (const PAIR *) &g_array_index (ret, PAIR, k);
                data2 = (const PAIR *) &g_array_index (ret, PAIR, k + 1);
                b[DIFF_LEFT].off = bracket[DIFF_LEFT].off + (*data)[0] + len;
                b[DIFF_LEFT].len = (*data2)[0] - (*data)[0] - len;
                b[DIFF_RIGHT].off = bracket[DIFF_RIGHT].off + (*data)[1] + len;
                b[DIFF_RIGHT].len = (*data2)[1] - (*data)[1] - len;
                ok = hdiff_multi (s, t, b, min, hdiff, depth);
            }

            if (ok)
            {
                data = (const PAIR *) &g_array_index (ret, PAIR, k);
                b[DIFF_LEFT].off = bracket[DIFF_LEFT].off + (*data)[0] + len;
                b[DIFF_LEFT].len = bracket[DIFF_LEFT].len - (*data)[0] - len;
                b[DIFF_RIGHT].off = bracket[DIFF_RIGHT].off + (*data)[1] + len;
                b[DIFF_RIGHT].len = bracket[DIFF_RIGHT].len - (*data)[1] - len;
                ok = hdiff_multi (s, t, b, min, hdiff, depth);
            }

            g_array_free (ret, TRUE);
            return ok;
        }

        // nothing in common: the whole bracket is one difference, recorded below
        g_array_free (ret, TRUE);
    }

    p[DIFF_LEFT].off = bracket[DIFF_LEFT].off;
    p[DIFF_LEFT].len = bracket[DIFF_LEFT].len;
    p[DIFF_RIGHT].off = bracket[DIFF_RIGHT].off;
    p[DIFF_RIGHT].len = bracket[DIFF_RIGHT].len;
    g_array_append_val (hdiff, p);

    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Build list of horizontal diff ranges.
 *
 * @param s first string
 * @param m length of first string
 * @param t second string
 * @param n length of second string
 * @param min minimum length of common substrings
 * @param hdiff list of horizontal diff ranges to fill
 * @param depth recursion depth
 *
 * @return 0 if success, nonzero otherwise
 */

static gboolean
hdiff_scan (const char *s, int m, const char *t, int n, int min, GArray *hdiff, unsigned int depth)
{
    int i;
    BRACKET b;

    // dumbscan (single horizontal diff) -- does not compress whitespace
    for (i = 0; i < m && i < n && s[i] == t[i]; i++)
        ;
    for (; m > i && n > i && s[m - 1] == t[n - 1]; m--, n--)
        ;

    b[DIFF_LEFT].off = i;
    b[DIFF_LEFT].len = m - i;
    b[DIFF_RIGHT].off = i;
    b[DIFF_RIGHT].len = n - i;

    // smartscan (multiple horizontal diff)
    return hdiff_multi (s, t, b, min, hdiff, depth);
}

/* --------------------------------------------------------------------------------------------- */

/* read line **************************************************************** */

/**
 * Check if character is inside horizontal diff limits.
 *
 * @param k rank of character inside line
 * @param hdiff horizontal diff structure
 * @param ord DIFF_LEFT if reading from first file, DIFF_RIGHT if reading from 2nd file
 *
 * @return TRUE if inside hdiff limits, FALSE otherwise
 */

static gboolean
is_inside (int k, GArray *hdiff, diff_place_t ord)
{
    size_t i;
    BRACKET *b;

    for (i = 0; i < hdiff->len; i++)
    {
        int start, end;

        b = &g_array_index (hdiff, BRACKET, i);
        start = (*b)[ord].off;
        end = start + (*b)[ord].len;
        if (k >= start && k < end)
            return TRUE;
    }
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * How far apart two colors look, squared; weighted so that it roughly follows
 * the eye.
 *
 * Not the luminance ratio: two backgrounds are told apart by their color, and a
 * dark red on black is plain to see though it is barely brighter.
 */

/* --------------------------------------------------------------------------------------------- */

/**
 * Name a computed color so that the terminal at hand can actually show it.
 *
 * Where there is no true color, the 6x6x6 cube is all there is; a tinted color
 * must not be rounded onto the gray ramp, which is often the nearest by distance
 * and would throw the hue away.
 */

/* --------------------------------------------------------------------------------------------- */

/**
 * A shade of the given hue sitting the target distance away from the ground.
 *
 * Walks out from the ground and stops at the first shade that is different
 * enough, so it never goes further than it must: the text drawn on top has to
 * stay legible.
 *
 * @param ground color to walk away from
 * @param hue_rgb color whose hue the result keeps
 * @param target perceptual distance to reach
 * @param out where the result is stored
 */

/* --------------------------------------------------------------------------------------------- */

/* Keep the original color pair until terminal background probing is available. */

static int
dview_pair_on_terminal_ground (int pair, double target)
{
    (void) target;
    return pair;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Walks a line's syntax runs in step with the source bytes being converted.
 * Source bytes are visited in increasing order, so one cursor is enough.
 */

static void
run_walk_init (run_walk_t *w, const WDiff *dview, diff_place_t ord, const DIFFLN *p)
{
    w->ds = dview->syntax_src[ord];
    w->runs = NULL;
    w->count = 0;
    w->idx = 0;
    w->upto = 0;

    if (!dview->syntax || dview->syntax_runs[ord] == NULL || w->ds == NULL || p == NULL
        || p->run_count == 0)
        return;

    w->runs = &g_array_index (dview->syntax_runs[ord], syntax_run_t, p->run_first);
    w->count = p->run_count;
    w->upto = w->runs[0].len;
}

/* --------------------------------------------------------------------------------------------- */
/** Color of source byte @k, or -1 when the line carries no syntax. */

static int
run_walk_color (run_walk_t *w, int k)
{
    if (w->runs == NULL)
        return -1;

    while (w->idx + 1 < w->count && (guint32) k >= w->upto)
    {
        w->idx++;
        w->upto += w->runs[w->idx].len;
    }

    return dview_syntax_color (w->ds, w->runs[w->idx].color);
}

/* --------------------------------------------------------------------------------------------- */
/**
 * Hold a temporary pair for as long as the frame is on the screen.
 */

static int
dview_frame_keep (int pair)
{
    if (pair >= 0 && frame_pairs_n < FRAME_PAIRS_MAX)
        frame_pairs[frame_pairs_n++] = pair;

    return pair;
}

/* --------------------------------------------------------------------------------------------- */
/**
 * Give back what the previous frame took.
 *
 * Only ever called before anything of the next frame is drawn: the screen keeps
 * pair numbers rather than colors, and a released number is free to be handed out
 * again, which would repaint what is still on it.
 */

static void
dview_frame_colors_drop (void)
{
    while (frame_pairs_n > 0)
        tty_color_release_temp (frame_pairs[--frame_pairs_n]);

    compose_cache_n = 0;
}

/* --------------------------------------------------------------------------------------------- */
/**
 * Pair drawing one pair's text on another pair's background.
 *
 * Composing scans the color pair table, too expensive to do per character, so
 * remember what this frame has asked for already.  The cache is dropped once a
 * frame, which also keeps it honest across a skin change.
 *
 * @param fg_pair pair the text color comes from
 * @param bg_pair pair the background comes from
 * @param mark whether the changed-word mark has to go into an attribute
 * @return index of the pair to draw with
 */

static int
dview_compose (int fg_pair, int bg_pair, gboolean mark)
{
    int i;

    if (fg_pair < 0)
        return bg_pair;

    for (i = 0; i < compose_cache_n; i++)
        if (compose_cache[i].fg == fg_pair && compose_cache[i].bg == bg_pair
            && compose_cache[i].mark == mark)
            return compose_cache[i].pair;

    /* More colors than one frame was meant to hold: the background alone still
       tells the state, and nothing is taken that could not be given back. */
    if (compose_cache_n == COMPOSE_CACHE_SIZE || frame_pairs_n == FRAME_PAIRS_MAX)
        return bg_pair;

    i = tty_color_pair_compose (fg_pair, bg_pair, mark ? "underline" : NULL, TRUE);
    if (i < 0)
        return bg_pair;

    dview_frame_keep (i);
    compose_cache[compose_cache_n].fg = fg_pair;
    compose_cache[compose_cache_n].bg = bg_pair;
    compose_cache[compose_cache_n].mark = mark;
    compose_cache[compose_cache_n].pair = i;
    compose_cache_n++;

    return i;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Can the body of a line carry the state of the line at all?
 *
 * It cannot when the skin paints a changed line on the same background as an
 * unchanged one: with the foreground given over to the syntax, a changed line
 * would look untouched.  The marker column then has to carry the state, whether
 * the user asked for it or not.
 */

/**
 * Does this skin give a changed word a background of its own?
 *
 * When it does not, and about half of the shipped skins do not because they tell
 * the word apart by its foreground, the syntax colors would swallow the distinction,
 * so it has to be carried by an attribute instead.
 */

static gboolean
dview_state_needs_gutter (const int *states, size_t n)
{
    int normal = -1;
    size_t i;

    if (!tty_color_pair_rgb (CORE_NORMAL_COLOR, NULL, &normal))
        return TRUE;

    for (i = 0; i < n; i++)
    {
        int bg = -1;

        if (!tty_color_pair_rgb (states[i], NULL, &bg) || bg == normal)
            return TRUE;
    }

    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
dview_word_needs_mark (int word_pair, int line_pair)
{
    int a = -1, b = -1;

    if (!tty_color_pair_rgb (word_pair, NULL, &a) || !tty_color_pair_rgb (line_pair, NULL, &b))
        return TRUE;

    return a == b;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Copy 'src' to 'dst' expanding tabs.
 * @note The procedure returns when all bytes are consumed from 'src'
 *
 * @param dst destination buffer
 * @param src source buffer
 * @param srcsize size of src buffer
 * @param base virtual base of this string, needed to calculate tabs
 * @param ts tab size
 *
 * @return new virtual base
 */

static int
cvt_cpy (char *dst, const char *src, size_t srcsize, int base, int ts)
{
    int i;

    for (i = 0; srcsize != 0; i++, src++, dst++, srcsize--)
    {
        *dst = *src;
        if (*src == '\t')
        {
            int j;

            j = TAB_SKIP (ts, i + base);
            i += j - 1;
            fill_by_space (dst, j, FALSE);
            dst += j - 1;
        }
    }
    return i + base;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Copy 'src' to 'dst' expanding tabs.
 *
 * @param dst destination buffer
 * @param dstsize size of dst buffer
 * @param[in,out] _src source buffer
 * @param srcsize size of src buffer
 * @param base virtual base of this string, needed to calculate tabs
 * @param ts tab size
 *
 * @return new virtual base
 *
 * @note The procedure returns when all bytes are consumed from 'src'
 *       or 'dstsize' bytes are written to 'dst'
 * @note Upon return, 'src' points to the first unwritten character in source
 */

static int
cvt_ncpy (char *dst, int dstsize, const char **_src, size_t srcsize, int base, int ts)
{
    int i;
    const char *src = *_src;

    for (i = 0; i < dstsize && srcsize != 0; i++, src++, dst++, srcsize--)
    {
        *dst = *src;
        if (*src == '\t')
        {
            int j;

            j = TAB_SKIP (ts, i + base);
            if (j > dstsize - i)
                j = dstsize - i;
            i += j - 1;
            fill_by_space (dst, j, FALSE);
            dst += j - 1;
        }
    }
    *_src = src;
    return i + base;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Read line from memory, converting tabs to spaces and padding with spaces.
 *
 * @param src buffer to read from
 * @param srcsize size of src buffer
 * @param dst buffer to read to
 * @param dstsize size of dst buffer, excluding trailing null
 * @param skip number of characters to skip
 * @param ts tab size
 * @param show_cr show trailing carriage return as ^M
 *
 * @return negative on error, otherwise number of bytes except padding
 */

static int
cvt_mget (const char *src, size_t srcsize, char *dst, int dstsize, int skip, int ts,
          gboolean show_cr, run_walk_t *w, int *scol)
{
    int sz = 0;

    if (src != NULL)
    {
        int i, k;
        char *tmp = dst;
        const int base = 0;

        for (i = 0, k = 0; dstsize != 0 && srcsize != 0 && *src != '\n'; i++, k++, src++, srcsize--)
        {
            if (*src == '\t')
            {
                int j;

                j = TAB_SKIP (ts, i + base);
                i += j - 1;
                while (j-- > 0)
                {
                    if (skip > 0)
                        skip--;
                    else if (dstsize != 0)
                    {
                        dstsize--;
                        if (scol != NULL)
                            *scol++ = run_walk_color (w, k);
                        *dst++ = ' ';
                    }
                }
            }
            else if (src[0] == '\r' && (srcsize == 1 || src[1] == '\n'))
            {
                if (skip == 0 && show_cr)
                {
                    if (dstsize > 1)
                    {
                        dstsize -= 2;
                        if (scol != NULL)
                        {
                            *scol++ = run_walk_color (w, k);
                            *scol++ = run_walk_color (w, k);
                        }
                        *dst++ = '^';
                        *dst++ = 'M';
                    }
                    else
                    {
                        dstsize--;
                        if (scol != NULL)
                            *scol++ = run_walk_color (w, k);
                        *dst++ = '.';
                    }
                }
                break;
            }
            else if (skip > 0)
            {
                int ch_length = 1;

                (void) dview_get_utf (src, 0, &ch_length);
                if (ch_length > 1)
                    skip += ch_length - 1;

                skip--;
            }
            else
            {
                dstsize--;
                if (scol != NULL)
                    *scol++ = run_walk_color (w, k);
                *dst++ = *src;
            }
        }
        sz = dst - tmp;
    }

    fill_by_space (dst, dstsize, TRUE);

    return sz;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Read line from memory and build attribute array.
 *
 * @param src buffer to read from
 * @param srcsize size of src buffer
 * @param dst buffer to read to
 * @param dstsize size of dst buffer, excluding trailing null
 * @param skip number of characters to skip
 * @param ts tab size
 * @param show_cr show trailing carriage return as ^M
 * @param hdiff horizontal diff structure
 * @param ord DIFF_LEFT if reading from first file, DIFF_RIGHT if reading from 2nd file
 * @param att buffer of attributes
 *
 * @return negative on error, otherwise number of bytes except padding
 */

static int
cvt_mgeta (const char *src, size_t srcsize, char *dst, int dstsize, int skip, int ts,
           gboolean show_cr, GArray *hdiff, diff_place_t ord, char *att, run_walk_t *w, int *scol)
{
    int sz = 0;

    if (src != NULL)
    {
        int i, k;
        char *tmp = dst;
        const int base = 0;

        for (i = 0, k = 0; dstsize != 0 && srcsize != 0 && *src != '\n'; i++, k++, src++, srcsize--)
        {
            if (*src == '\t')
            {
                int j;

                j = TAB_SKIP (ts, i + base);
                i += j - 1;
                while (j-- > 0)
                {
                    if (skip != 0)
                        skip--;
                    else if (dstsize != 0)
                    {
                        dstsize--;
                        if (scol != NULL)
                            *scol++ = run_walk_color (w, k);
                        *att++ = is_inside (k, hdiff, ord);
                        *dst++ = ' ';
                    }
                }
            }
            else if (src[0] == '\r' && (srcsize == 1 || src[1] == '\n'))
            {
                if (skip == 0 && show_cr)
                {
                    if (dstsize > 1)
                    {
                        dstsize -= 2;
                        if (scol != NULL)
                        {
                            *scol++ = run_walk_color (w, k);
                            *scol++ = run_walk_color (w, k);
                        }
                        *att++ = is_inside (k, hdiff, ord);
                        *dst++ = '^';
                        *att++ = is_inside (k, hdiff, ord);
                        *dst++ = 'M';
                    }
                    else
                    {
                        dstsize--;
                        if (scol != NULL)
                            *scol++ = run_walk_color (w, k);
                        *att++ = is_inside (k, hdiff, ord);
                        *dst++ = '.';
                    }
                }
                break;
            }
            else if (skip != 0)
            {
                int ch_length = 1;

                (void) dview_get_utf (src, 0, &ch_length);
                if (ch_length > 1)
                    skip += ch_length - 1;

                skip--;
            }
            else
            {
                dstsize--;
                if (scol != NULL)
                    *scol++ = run_walk_color (w, k);
                *att++ = is_inside (k, hdiff, ord);
                *dst++ = *src;
            }
        }
        sz = dst - tmp;
    }

    memset (att, '\0', dstsize);
    fill_by_space (dst, dstsize, TRUE);

    return sz;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Read line from file, converting tabs to spaces and padding with spaces.
 *
 * @param f file stream to read from
 * @param off offset of line inside file
 * @param dst buffer to read to
 * @param dstsize size of dst buffer, excluding trailing null
 * @param skip number of characters to skip
 * @param ts tab size
 * @param show_cr show trailing carriage return as ^M
 *
 * @return negative on error, otherwise number of bytes except padding
 */

static int
cvt_fget (FBUF *f, off_t off, char *dst, size_t dstsize, int skip, int ts, gboolean show_cr)
{
    int base = 0;
    int old_base = base;
    size_t amount = dstsize;
    size_t useful, offset;
    size_t i;
    size_t sz;
    int lastch = '\0';
    const char *q = NULL;
    char tmp[BUFSIZ];  // XXX capacity must be >= MAX{dstsize + 1, amount}
    char cvt[BUFSIZ];  // XXX capacity must be >= MAX_TAB_WIDTH * amount

    if (sizeof (tmp) < amount || sizeof (tmp) <= dstsize || sizeof (cvt) < 8 * amount)
    {
        // abnormal, but avoid buffer overflow
        fill_by_space (dst, dstsize, TRUE);
        return 0;
    }

    dview_fseek (f, off, SEEK_SET);

    while (skip > base)
    {
        old_base = base;
        sz = dview_fgets (tmp, amount, f);
        if (sz == 0)
            break;

        base = cvt_cpy (cvt, tmp, sz, old_base, ts);
        if (cvt[base - old_base - 1] == '\n')
        {
            q = &cvt[base - old_base - 1];
            base = old_base + q - cvt + 1;
            break;
        }
    }

    if (base < skip)
    {
        fill_by_space (dst, dstsize, TRUE);
        return 0;
    }

    useful = base - skip;
    offset = skip - old_base;

    if (useful <= dstsize)
    {
        if (useful != 0)
            memmove (dst, cvt + offset, useful);

        if (q == NULL)
        {
            sz = dview_fgets (tmp, dstsize - useful + 1, f);
            if (sz != 0)
            {
                const char *ptr = tmp;

                useful += cvt_ncpy (dst + useful, dstsize - useful, &ptr, sz, base, ts) - base;
                if (ptr < tmp + sz)
                    lastch = *ptr;
            }
        }
        sz = useful;
    }
    else
    {
        memmove (dst, cvt + offset, dstsize);
        sz = dstsize;
        lastch = cvt[offset + dstsize];
    }

    dst[sz] = lastch;
    for (i = 0; i < sz && dst[i] != '\n'; i++)
        if (dst[i] == '\r' && dst[i + 1] == '\n')
        {
            if (show_cr)
            {
                if (i + 1 < dstsize)
                {
                    dst[i++] = '^';
                    dst[i++] = 'M';
                }
                else
                    dst[i++] = '*';
            }
            break;
        }

    fill_by_space (dst, dstsize, TRUE);

    return sz;
}

/* --------------------------------------------------------------------------------------------- */
/* diff printers et al ****************************************************** */

static void
cc_free_elt (gpointer elt)
{
    DIFFLN *p = (DIFFLN *) elt;

    if (p != NULL)
        g_free (p->p);
}

/* --------------------------------------------------------------------------------------------- */

static int
printer (void *ctx, int ch, int line, off_t off, size_t sz, const char *str)
{
    GArray *a = ((PRINTER_CTX *) ctx)->a;
    DSRC dsrc = ((PRINTER_CTX *) ctx)->dsrc;

    if (ch != 0)
    {
        DIFFLN p;

        p.p = NULL;
        p.ch = ch;
        p.line = line;
        p.u.off = off;
        p.run_first = 0;
        p.run_count = 0;
        if (((PRINTER_CTX *) ctx)->line_off != NULL)
            g_array_append_val (((PRINTER_CTX *) ctx)->line_off, off);
        if (dsrc == DATA_SRC_MEM && line != 0)
        {
            if (sz != 0 && str[sz - 1] == '\n')
                sz--;
            if (sz > 0)
                p.p = g_strndup (str, sz);
            p.u.len = sz;
        }
        g_array_append_val (a, p);
    }
    else if (dsrc == DATA_SRC_MEM)
    {
        DIFFLN *p;

        p = &g_array_index (a, DIFFLN, a->len - 1);
        if (sz != 0 && str[sz - 1] == '\n')
            sz--;
        if (sz != 0)
        {
            size_t new_size;
            char *q;

            new_size = p->u.len + sz;
            q = g_realloc (p->p, new_size);
            memcpy (q + p->u.len, str, sz);
            p->p = q;
        }
        p->u.len += sz;
    }
    if (dsrc == DATA_SRC_TMP && (line != 0 || ch == 0))
    {
        FBUF *f = ((PRINTER_CTX *) ctx)->f;
        dview_fwrite (f, str, sz);
    }
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Color one side of the diff in a single forward pass over the file.
 *
 * Done once here rather than per frame: the scanner is cheap going forward and
 * expensive jumping back, and drawing jumps wherever the user scrolls.  Each line
 * keeps a slice of the runs array; drawing is then a lookup.
 */

static void
dview_build_syntax_runs (WDiff *dview, diff_place_t ord, const GArray *line_off)
{
    dview_syntax_t *ds;
    GArray *runs;
    guint i;

    if (dview->syntax_runs[ord] != NULL)
    {
        g_array_free (dview->syntax_runs[ord], TRUE);
        dview->syntax_runs[ord] = NULL;
    }
    dview_syntax_close (dview->syntax_src[ord]);
    dview->syntax_src[ord] = NULL;

    /* in the other data source modes the line text lives in a temporary file, and
       the offsets collected here do not describe it */
    if (!dview->syntax || dview->dsrc != DATA_SRC_MEM || line_off == NULL)
        return;

    ds = dview_syntax_open (dview->file[ord], dview->syntax_name[ord]);
    if (ds == NULL)
        return;
    dview->syntax_src[ord] = ds;

    runs = g_array_new (FALSE, FALSE, sizeof (syntax_run_t));

    for (i = 0; i < dview->a[ord]->len; i++)
    {
        DIFFLN *p;
        off_t start;

        p = &g_array_index (dview->a[ord], DIFFLN, i);
        p->run_first = runs->len;
        p->run_count = 0;

        // a filler line on this side has no text of its own
        if (p->line == 0 || p->p == NULL || i >= line_off->len)
            continue;

        start = g_array_index (line_off, off_t, i);
        dview_syntax_runs (ds, start, start + (off_t) p->u.len, runs);
        p->run_count = runs->len - p->run_first;
    }

    // the source text is freed; the palette stays for drawing
    dview_syntax_release_source (ds);
    dview->syntax_runs[ord] = runs;
}

/* --------------------------------------------------------------------------------------------- */
/* merge of three files ***************************************************** */

/* --------------------------------------------------------------------------------------------- */

typedef struct
{
    const text_lines_t *left;
    const text_lines_t *right;
} merge3_pair_t;

static gboolean
merge3_same (void *ctx, int left_start, int left_count, int right_start, int right_count)
{
    const merge3_pair_t *pair = (const merge3_pair_t *) ctx;
    const char *l, *r;
    gsize ll, rl;

    l = text_lines_range (pair->left, left_start, left_count, &ll);
    r = text_lines_range (pair->right, right_start, right_count, &rl);
    return ll == rl && memcmp (l, r, ll) == 0;
}

/* --------------------------------------------------------------------------------------------- */

/* Line up the left and right files against @middle into @chunks */
static gboolean
merge3_align (const diff_options_t *opt, const char *left, const char *middle, const char *right,
              GArray *chunks)
{
    GArray *ops_l, *ops_r;
    text_lines_t tl, tr;
    merge3_pair_t pair = { &tl, &tr };
    gboolean ok = FALSE;

    ops_l = g_array_new (FALSE, FALSE, sizeof (DIFFCMD));
    ops_r = g_array_new (FALSE, FALSE, sizeof (DIFFCMD));
    tl.data = tr.data = NULL;
    tl.start = tr.start = NULL;

    g_array_set_size (chunks, 0);
    if (dview_compare_files (opt, left, middle, ops_l) >= 0
        && dview_compare_files (opt, right, middle, ops_r) >= 0 && text_lines_load (&tl, left)
        && text_lines_load (&tr, right))
    {
        dview_align3 (ops_l, ops_r, merge3_same, &pair, chunks);
        ok = TRUE;
    }

    text_lines_free (&tl);
    text_lines_free (&tr);
    g_array_free (ops_l, TRUE);
    g_array_free (ops_r, TRUE);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */

/* The lines the middle column has for a chunk of the base */

/* --------------------------------------------------------------------------------------------- */

/* The start of the merge: the sides against the base, and the middle made of the base with
   every chunk one side changed taken from that side, both sides when they agree.  A conflict
   keeps the lines of the base. */

/* --------------------------------------------------------------------------------------------- */

static gboolean
merge3_put_chunk (FILE *f, const text_lines_t *tl, const text_lines_t *tb, const text_lines_t *tr,
                  const MERGE3_CHUNK *c, const MERGE3_CHOICE *ch, int *count)
{
    const text_lines_t *texts[2];
    int first[2], counts[2];
    int i;

    *count = 0;
    if (ch->nparts == 0)
    {
        *count = c->count[DIFF_MERGED];
        return text_lines_put (f, tb, c->start[DIFF_MERGED], c->count[DIFF_MERGED]);
    }
    for (i = 0; i < ch->nparts; i++)
    {
        const diff_place_t side = ch->part[i];

        texts[i] = side == DIFF_LEFT ? tl : tr;
        first[i] = c->start[side];
        counts[i] = c->count[side];
        *count += c->count[side];
    }
    return text_lines_put_parts (f, texts, first, counts, ch->nparts);
}

static gboolean
merge3_build (WDiff *dview)
{
    text_lines_t tl, tb, tr;
    FILE *f = NULL;
    gboolean ok = FALSE;
    diff_options_t exact;

    tl.data = tb.data = tr.data = NULL;
    tl.start = tb.start = tr.start = NULL;

    /* the chunks of the merge are the lines that changed, by any byte: the options of the
       comparison are for what the view shows, and may change while the merge goes on */
    memset (&exact, 0, sizeof (exact));
    if (merge3_align (&exact, dview->file[DIFF_LEFT], dview->merge_base, dview->file[DIFF_RIGHT],
                      dview->bchunks)
        && text_lines_load (&tl, dview->file[DIFF_LEFT]) && text_lines_load (&tb, dview->merge_base)
        && text_lines_load (&tr, dview->file[DIFF_RIGHT])
        && (f = fopen (dview->merge_tmp, "w")) != NULL)
    {
        int done = 0, mid = 0;
        guint i;

        ok = TRUE;
        g_array_set_size (dview->choices, dview->bchunks->len);
        for (i = 0; ok && i < dview->bchunks->len; i++)
        {
            const MERGE3_CHUNK *c = &g_array_index (dview->bchunks, MERGE3_CHUNK, i);
            MERGE3_CHOICE *ch = &g_array_index (dview->choices, MERGE3_CHOICE, i);
            const int gap = c->start[DIFF_MERGED] - done;

            memset (ch, 0, sizeof (*ch));
            if (c->kind == MERGE3_RIGHT)
                ch->part[ch->nparts++] = DIFF_RIGHT;
            else if (c->kind != MERGE3_CONFLICT)
                ch->part[ch->nparts++] = DIFF_LEFT;

            ok = text_lines_put (f, &tb, done, gap);
            mid += gap;
            ch->mid_start = mid;
            ok = ok && merge3_put_chunk (f, &tl, &tb, &tr, c, ch, &ch->mid_count);
            mid += ch->mid_count;
            done = c->start[DIFF_MERGED] + c->count[DIFF_MERGED];
        }
        ok = ok && text_lines_put (f, &tb, done, text_lines_count (&tb) - done);
    }

    if (f != NULL && fclose (f) != 0)
        ok = FALSE;
    text_lines_free (&tl);
    text_lines_free (&tb);
    text_lines_free (&tr);
    return ok;
}

static int
merge3_ch (merge3_kind_t kind, diff_place_t ord)
{
    switch (kind)
    {
    case MERGE3_CONFLICT:
        return CNF_CH;
    case MERGE3_LEFT:
        return ord == DIFF_RIGHT ? EQU_CH : CHG_CH;
    case MERGE3_RIGHT:
        return ord == DIFF_LEFT ? EQU_CH : CHG_CH;
    default:
        return CHG_CH;
    }
}

/* --------------------------------------------------------------------------------------------- */

/* dff_reparse() for a merge: the rows of one column by the chunks */
static int
dff_reparse3 (diff_place_t ord, const char *filename, const GArray *chunks, DFUNC print, void *ctx)
{
    FBUF *f;
    int line = 0;
    off_t off = 0;
    guint i;

    f = dview_fopen (filename, O_RDONLY);
    if (f == NULL)
        return -1;

    for (i = 0; i < chunks->len; i++)
    {
        const MERGE3_CHUNK *c = &g_array_index (chunks, MERGE3_CHUNK, i);
        int ch = merge3_ch (c->kind, ord);
        int n;

        while (line < c->start[ord] && printer_for (EQU_CH, print, ctx, f, &line, &off))
            ;
        if (line != c->start[ord])
            goto err;

        for (n = 0; n < c->count[ord]; n++)
            if (!printer_for (ch, print, ctx, f, &line, &off))
                goto err;
        for (; n < c->rows; n++)
            print (ctx, ch, 0, 0, 1, "\n");
    }

    while (printer_for (EQU_CH, print, ctx, f, &line, &off))
        ;

    dview_fclose (f);
    return 0;

err:
    dview_fclose (f);
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

static int
redo_diff3 (WDiff *dview)
{
    static const diff_place_t ords[] = { DIFF_LEFT, DIFF_MERGED, DIFF_RIGHT };
    PRINTER_CTX ctx;
    int rv = 0;
    guint i;

    if (!merge3_align (&dview->opt, dview->file[DIFF_LEFT], dview->file[DIFF_MERGED],
                       dview->file[DIFF_RIGHT], dview->chunks))
        return -1;

    /* a conflict the user resolved, by taking a side or by editing it, is a change now */
    dview->nconflicts = 0;
    for (i = 0; i < dview->chunks->len; i++)
    {
        MERGE3_CHUNK *c = &g_array_index (dview->chunks, MERGE3_CHUNK, i);

        if (c->kind != MERGE3_CONFLICT)
            continue;
        if (dview->choices != NULL)
        {
            const int idx = merge3_base_chunk_at (dview, c->start[DIFF_MERGED],
                                                  c->start[DIFF_MERGED] + c->count[DIFF_MERGED]);

            if (idx >= 0)
            {
                const MERGE3_CHOICE *ch = &g_array_index (dview->choices, MERGE3_CHOICE, idx);

                if (ch->nparts > 0 || ch->by_hand)
                {
                    c->kind = MERGE3_SAME;
                    continue;
                }
            }
        }
        dview->nconflicts++;
    }

    ctx.dsrc = dview->dsrc;
    ctx.f = NULL;
    ctx.line_off = g_array_new (FALSE, FALSE, sizeof (off_t));

    for (i = 0; i < G_N_ELEMENTS (ords) && rv == 0; i++)
    {
        g_array_set_size (ctx.line_off, 0);
        ctx.a = dview->a[ords[i]];
        rv = dff_reparse3 (ords[i], dview->file[ords[i]], dview->chunks, printer, &ctx);
        if (rv == 0)
            dview_build_syntax_runs (dview, ords[i], ctx.line_off);
    }

    g_array_free (ctx.line_off, TRUE);

    if (rv != 0 || dview->a[DIFF_LEFT]->len != dview->a[DIFF_MERGED]->len
        || dview->a[DIFF_RIGHT]->len != dview->a[DIFF_MERGED]->len)
        return -1;

    return (int) dview->chunks->len;
}

/* --------------------------------------------------------------------------------------------- */

static int
redo_diff (WDiff *dview)
{
    FBUF *const *f = dview->f;
    PRINTER_CTX ctx;
    GArray *ops;
    int ndiff;
    int rv = 0;

    if (dview->nfiles == 3)
        return redo_diff3 (dview);

    if (dview->dsrc != DATA_SRC_MEM)
    {
        dview_freset (f[DIFF_LEFT]);
        dview_freset (f[DIFF_RIGHT]);
    }

    ops = g_array_new (FALSE, FALSE, sizeof (DIFFCMD));
    ndiff = dview_compare_files (&dview->opt, dview->file[DIFF_LEFT], dview->file[DIFF_RIGHT], ops);
    if (ndiff < 0)
    {
        if (ops != NULL)
            g_array_free (ops, TRUE);
        return -1;
    }

    ctx.dsrc = dview->dsrc;
    ctx.line_off = g_array_new (FALSE, FALSE, sizeof (off_t));

    ctx.a = dview->a[DIFF_LEFT];
    ctx.f = f[DIFF_LEFT];
    rv |= dff_reparse (DIFF_LEFT, dview->file[DIFF_LEFT], ops, printer, &ctx);
    if (rv == 0)
        dview_build_syntax_runs (dview, DIFF_LEFT, ctx.line_off);

    g_array_set_size (ctx.line_off, 0);
    ctx.a = dview->a[DIFF_RIGHT];
    ctx.f = f[DIFF_RIGHT];
    rv |= dff_reparse (DIFF_RIGHT, dview->file[DIFF_RIGHT], ops, printer, &ctx);
    if (rv == 0)
        dview_build_syntax_runs (dview, DIFF_RIGHT, ctx.line_off);

    g_array_free (ctx.line_off, TRUE);

    if (ops != NULL)
        g_array_free (ops, TRUE);

    if (rv != 0 || dview->a[DIFF_LEFT]->len != dview->a[DIFF_RIGHT]->len)
        return -1;

    if (dview->dsrc == DATA_SRC_TMP)
    {
        dview_ftrunc (f[DIFF_LEFT]);
        dview_ftrunc (f[DIFF_RIGHT]);
    }

    if (dview->dsrc == DATA_SRC_MEM && HDIFF_ENABLE)
    {
        size_t i;

        dview->hdiff = g_ptr_array_new ();

        for (i = 0; i < dview->a[DIFF_LEFT]->len; i++)
        {
            GArray *h = NULL;
            const DIFFLN *p;
            const DIFFLN *q;

            p = &g_array_index (dview->a[DIFF_LEFT], DIFFLN, i);
            q = &g_array_index (dview->a[DIFF_RIGHT], DIFFLN, i);
            if (p->line != 0 && q->line != 0 && p->ch == CHG_CH)
            {
                gboolean runresult;

                h = g_array_new (FALSE, FALSE, sizeof (BRACKET));

                runresult =
                    hdiff_scan (p->p, p->u.len, q->p, q->u.len, HDIFF_MINCTX, h, HDIFF_DEPTH);
                if (!runresult)
                {
                    g_array_free (h, TRUE);
                    h = NULL;
                }
            }

            g_ptr_array_add (dview->hdiff, h);
        }
    }
    return ndiff;
}

/* --------------------------------------------------------------------------------------------- */

static void
destroy_hdiff (WDiff *dview)
{
    if (dview->hdiff != NULL)
    {
        int i;
        int len;

        len = dview->a[DIFF_LEFT]->len;

        for (i = 0; i < len; i++)
        {
            GArray *h;

            h = (GArray *) g_ptr_array_index (dview->hdiff, i);
            if (h != NULL)
                g_array_free (h, TRUE);
        }
        g_ptr_array_free (dview->hdiff, TRUE);
        dview->hdiff = NULL;
    }

    mc_search_free (dview->search.handle);
    dview->search.handle = NULL;
    MC_PTR_FREE (dview->search.last_string);
}

/* --------------------------------------------------------------------------------------------- */
/* stuff ******************************************************************** */

static int
get_digits (unsigned int n)
{
    int d = 1;

    while ((n /= 10) != 0)
        d++;
    return d;
}

/* --------------------------------------------------------------------------------------------- */

static int
get_line_numbers (const GArray *a, size_t pos, int *linenum, int *lineofs)
{
    const DIFFLN *p;

    *linenum = 0;
    *lineofs = 0;

    if (a->len != 0)
    {
        if (pos >= a->len)
            pos = a->len - 1;

        p = &g_array_index (a, DIFFLN, pos);

        if (p->line == 0)
        {
            int n;

            for (n = pos; n > 0; n--)
            {
                p--;
                if (p->line != 0)
                    break;
            }
            *lineofs = pos - n + 1;
        }

        *linenum = p->line;
    }
    return 0;
}

/* --------------------------------------------------------------------------------------------- */

static int
calc_nwidth (const WDiff *dview)
{
    int top = 0;
    int ord;

    for (ord = 0; ord < dview->nfiles; ord++)
    {
        int l, o;

        get_line_numbers (dview->a[ord], dview->a[ord]->len - 1, &l, &o);
        top = MAX (top, l);
    }
    return get_digits (top);
}

/* --------------------------------------------------------------------------------------------- */

/**
 * Find start and end lines of the current hunk.
 *
 * @param dview WDiff widget
 * @return boolean and
 * start_line1 first line of current hunk (file[0])
 * end_line1 last line of current hunk (file[0])
 * start_line1 first line of current hunk (file[0])
 * end_line1 last line of current hunk (file[0])
 */

/* --------------------------------------------------------------------------------------------- */
/**
 * Remove hunk from file.
 *
 * @param dview           WDiff widget
 * @param merge_file      file stream for writing data
 * @param from1           first line of hunk
 * @param to1             last line of hunk
 * @param merge_direction in what direction files should be merged
 */

/* --------------------------------------------------------------------------------------------- */
/**
 * Add hunk to file.
 *
 * @param dview           WDiff widget
 * @param merge_file      file stream for writing data
 * @param from1           first line of source hunk
 * @param from2           first line of destination hunk
 * @param to1             last line of source hunk
 * @param merge_direction in what direction files should be merged
 */

/* --------------------------------------------------------------------------------------------- */
/**
 * Replace hunk in file.
 *
 * @param dview           WDiff widget
 * @param merge_file      file stream for writing data
 * @param from1           first line of source hunk
 * @param to1             last line of source hunk
 * @param from2           first line of destination hunk
 * @param to2             last line of destination hunk
 * @param merge_direction in what direction files should be merged
 */

/* --------------------------------------------------------------------------------------------- */
/**
 * Merge hunk.
 *
 * @param dview           WDiff widget
 * @param merge_direction in what direction files should be merged
 */

/* --------------------------------------------------------------------------------------------- */

/* The chunk at the top row of the view, or else the first one that starts on the screen */

/* --------------------------------------------------------------------------------------------- */

/* The chunk of the base that has lines in @s .. @e of the middle file, or -1 */
static int
merge3_base_chunk_at (const WDiff *dview, int s, int e)
{
    guint i;

    for (i = 0; i < dview->choices->len; i++)
    {
        const MERGE3_CHOICE *ch = &g_array_index (dview->choices, MERGE3_CHOICE, i);
        const int cs = ch->mid_start;
        const int ce = ch->mid_start + ch->mid_count;

        if ((s < ce && cs < e) || (s == e && cs <= s && s <= ce)
            || (cs == ce && s <= cs && cs <= e))
            return (int) i;
    }
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

static const MERGE3_CHUNK *
merge3_current_chunk (const WDiff *dview)
{
    guint i;

    for (i = 0; i < dview->chunks->len; i++)
    {
        const MERGE3_CHUNK *c = &g_array_index (dview->chunks, MERGE3_CHUNK, i);

        if (c->first_row + c->rows <= dview->skip_rows)
            continue;
        if (c->first_row <= dview->skip_rows || c->first_row < dview->skip_rows + dview->height - 2)
            return c;
        break;
    }
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

static int
merge3_find_chunk (const WDiff *dview, gboolean forward, gboolean conflicts_only)
{
    guint i;

    for (i = 0; i < dview->chunks->len; i++)
    {
        const MERGE3_CHUNK *c;

        c = &g_array_index (dview->chunks, MERGE3_CHUNK, forward ? i : dview->chunks->len - 1 - i);
        if (conflicts_only && c->kind != MERGE3_CONFLICT)
            continue;
        if (forward ? c->first_row > dview->skip_rows : c->first_row < dview->skip_rows)
            return c->first_row;
    }
    return dview->skip_rows;
}

/* --------------------------------------------------------------------------------------------- */

static int
merge3_base_chunk_of_line (const WDiff *dview, int line)
{
    guint i;

    for (i = 0; i < dview->choices->len; i++)
    {
        const MERGE3_CHOICE *ch = &g_array_index (dview->choices, MERGE3_CHOICE, i);

        if (ch->mid_start <= line && line < ch->mid_start + ch->mid_count)
            return (int) i;
    }
    return -1;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
merge3_splice (WDiff *dview, guint idx)
{
    text_lines_t tl, tb, tr, tm;
    FILE *f = NULL;
    char *next_file = NULL;
    int fd = -1, new_count = 0;
    gboolean ok = FALSE;
    MERGE3_CHOICE *ch = &g_array_index (dview->choices, MERGE3_CHOICE, idx);
    const MERGE3_CHUNK *c = &g_array_index (dview->bchunks, MERGE3_CHUNK, idx);
    const int old_count = ch->mid_count;

    tl.data = tb.data = tr.data = tm.data = NULL;
    tl.start = tb.start = tr.start = tm.start = NULL;

    if (text_lines_load (&tl, dview->file[DIFF_LEFT]) && text_lines_load (&tb, dview->merge_base)
        && text_lines_load (&tr, dview->file[DIFF_RIGHT])
        && text_lines_load (&tm, dview->file[DIFF_MERGED])
        && ch->mid_start + old_count <= text_lines_count (&tm)
        && (fd = mc_mkstemps (&next_file, dview->merge_tmp, NULL)) >= 0
        && (f = fdopen (fd, "w")) != NULL)
    {
        const int end = ch->mid_start + old_count;

        ok = text_lines_put (f, &tm, 0, ch->mid_start);
        ok = ok && merge3_put_chunk (f, &tl, &tb, &tr, c, ch, &new_count);
        ok = ok && text_lines_put (f, &tm, end, text_lines_count (&tm) - end);
    }

    if (f != NULL)
        ok = fclose (f) == 0 && ok;
    else if (fd >= 0)
        close (fd);
    if (ok)
        ok = rename (next_file, dview->merge_tmp) == 0;
    if (ok)
    {
        guint i;

        ch->mid_count = new_count;
        for (i = idx + 1; i < dview->choices->len; i++)
            g_array_index (dview->choices, MERGE3_CHOICE, i).mid_start += new_count - old_count;
    }
    if (next_file != NULL)
    {
        unlink (next_file);
        g_free (next_file);
    }
    if (!ok)
        file_error_message (_ ("Cannot write the merge result\n%s"), dview->file[DIFF_MERGED]);

    text_lines_free (&tl);
    text_lines_free (&tb);
    text_lines_free (&tr);
    text_lines_free (&tm);
    return ok;
}

/* --------------------------------------------------------------------------------------------- */

static gboolean
merge3_toggle (WDiff *dview, diff_place_t side, gboolean add)
{
    const MERGE3_CHUNK *c;
    MERGE3_CHOICE *ch, previous;
    int idx, i, n;

    c = merge3_current_chunk (dview);
    if (c == NULL)
        return FALSE;

    /* a chunk on the screen may cover more than one chunk of the base: the one with the line
       the user is at wins, else the first */
    idx = -1;
    if (c->first_row <= dview->skip_rows && dview->skip_rows < c->first_row + c->rows)
    {
        const int line = g_array_index (dview->a[DIFF_MERGED], DIFFLN, dview->skip_rows).line;

        if (line != 0)
            idx = merge3_base_chunk_of_line (dview, line - 1);
    }
    if (idx < 0)
        idx = merge3_base_chunk_at (dview, c->start[DIFF_MERGED],
                                    c->start[DIFF_MERGED] + c->count[DIFF_MERGED]);
    if (idx < 0)
        return FALSE;

    ch = &g_array_index (dview->choices, MERGE3_CHOICE, idx);
    previous = *ch;
    for (i = 0; i < ch->nparts && ch->part[i] != side; i++)
        ;
    if (add == (i < ch->nparts) && !ch->by_hand)
        return FALSE;

    if (add && i == ch->nparts)
        ch->part[ch->nparts++] = side;
    else if (!add && i < ch->nparts)
    {
        for (n = i; n + 1 < ch->nparts; n++)
            ch->part[n] = ch->part[n + 1];
        ch->nparts--;
    }
    ch->by_hand = FALSE;

    if (!merge3_splice (dview, (guint) idx))
    {
        *ch = previous;
        return FALSE;
    }
    dview->merged[DIFF_MERGED] = TRUE;
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */

/* view routines and callbacks ********************************************** */

static void
dview_compute_split (WDiff *dview, int i)
{
    dview->bias += i;
    if (dview->bias < 2 - dview->half1)
        dview->bias = 2 - dview->half1;
    if (dview->bias > dview->half2 - 2)
        dview->bias = dview->half2 - 2;
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_compute_areas (WDiff *dview)
{
    Widget *w = WIDGET (dview);

    dview->height = w->rect.lines - (dview->nfiles == 3 && !dview->embedded ? 1 : 0);
    dview->half1 = w->rect.cols / 2;
    dview->half2 = w->rect.cols - dview->half1;

    dview_compute_split (dview, 0);
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_free_syntax_runs (WDiff *dview)
{
    diff_place_t ord;

    for (ord = DIFF_LEFT; ord < DIFF_COUNT; ord++)
    {
        if (dview->syntax_runs[ord] != NULL)
        {
            g_array_free (dview->syntax_runs[ord], TRUE);
            dview->syntax_runs[ord] = NULL;
        }
        dview_syntax_close (dview->syntax_src[ord]);
        dview->syntax_src[ord] = NULL;
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_set_codeset (WDiff *dview)
{
    const char *encoding_id = NULL;

    dview->utf8 = TRUE;
    encoding_id = get_codepage_id (mc_global.source_codepage >= 0 ? mc_global.source_codepage
                                                                  : mc_global.display_codepage);
    if (encoding_id != NULL)
    {
        GIConv conv;

        conv = str_crt_conv_from (encoding_id);
        if (conv != INVALID_CONV)
        {
            if (dview->converter != str_cnv_from_term)
                str_close_conv (dview->converter);
            dview->converter = conv;
        }
        dview->utf8 = (gboolean) str_isutf8 (encoding_id);
    }
}

/* --------------------------------------------------------------------------------------------- */

static void
diff_options_load (diff_options_t *opt)
{
    opt->quality = mc_config_get_int (mc_global.main_config, "DiffView", "diff_quality", 0);
    opt->strip_trailing_cr =
        mc_config_get_bool (mc_global.main_config, "DiffView", "diff_ignore_tws", FALSE);
    opt->ignore_all_space =
        mc_config_get_bool (mc_global.main_config, "DiffView", "diff_ignore_all_space", FALSE);
    opt->ignore_space_change =
        mc_config_get_bool (mc_global.main_config, "DiffView", "diff_ignore_space_change", FALSE);
    opt->ignore_tab_expansion =
        mc_config_get_bool (mc_global.main_config, "DiffView", "diff_tab_expansion", FALSE);
    opt->ignore_case =
        mc_config_get_bool (mc_global.main_config, "DiffView", "diff_ignore_case", FALSE);
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_load_options (WDiff *dview)
{
    gboolean show_numbers;
    int tab_size;

    dview->display_symbols =
        mc_config_get_bool (mc_global.main_config, "DiffView", "show_symbols", FALSE);
    dview->syntax = mc_config_get_bool (mc_global.main_config, "DiffView", "syntax", TRUE);
    show_numbers = mc_config_get_bool (mc_global.main_config, "DiffView", "show_numbers", FALSE);
    if (show_numbers)
        dview->display_numbers = 1;
    tab_size = mc_config_get_int (mc_global.main_config, "DiffView", "tab_size", 8);
    if (tab_size > 0 && tab_size < 9)
        dview->tab_size = tab_size;
    else
        dview->tab_size = 8;

    diff_options_load (&dview->opt);
    dview->opt_changed = FALSE;

    dview->new_frame = TRUE;
}

/* --------------------------------------------------------------------------------------------- */

static int
dview_init (WDiff *dview, const char *file1, const char *file2, const char *label1,
            const char *label2, DSRC dsrc)
{
    FBUF *f[DIFF_COUNT];

    f[DIFF_LEFT] = NULL;
    f[DIFF_RIGHT] = NULL;

    if (dsrc == DATA_SRC_TMP)
    {
        f[DIFF_LEFT] = dview_ftemp ();
        if (f[DIFF_LEFT] == NULL)
            return -1;

        f[DIFF_RIGHT] = dview_ftemp ();
        if (f[DIFF_RIGHT] == NULL)
        {
            dview_fclose (f[DIFF_LEFT]);
            return -1;
        }
    }
    else if (dsrc == DATA_SRC_ORG)
    {
        f[DIFF_LEFT] = dview_fopen (file1, O_RDONLY);
        if (f[DIFF_LEFT] == NULL)
            return -1;

        f[DIFF_RIGHT] = dview_fopen (file2, O_RDONLY);
        if (f[DIFF_RIGHT] == NULL)
        {
            dview_fclose (f[DIFF_LEFT]);
            return -1;
        }
    }

    dview->view_quit = FALSE;
    dview->nfiles = 2;

    dview->bias = 0;
    dview->new_frame = TRUE;
    dview->skip_rows = 0;
    dview->skip_cols = 0;
    dview->display_symbols = FALSE;
    dview->display_numbers = 0;
    dview->show_cr = TRUE;
    dview->tab_size = 8;
    dview->ord = DIFF_LEFT;
    dview->active = DIFF_RIGHT;
    dview->full = FALSE;

    dview->search.handle = NULL;
    dview->search.last_string = NULL;
    dview->search.last_found_line = -1;
    dview->search.last_accessed_num_line = -1;

    dview_load_options (dview);

    dview->file[DIFF_LEFT] = file1;
    dview->file[DIFF_RIGHT] = file2;
    dview->label[DIFF_LEFT] = g_strdup (label1);
    dview->label[DIFF_RIGHT] = g_strdup (label2);
    dview->f[DIFF_LEFT] = f[0];
    dview->f[DIFF_RIGHT] = f[1];
    dview->merged[DIFF_LEFT] = FALSE;
    dview->merged[DIFF_RIGHT] = FALSE;
    dview->hdiff = NULL;
    dview->syntax_runs[DIFF_LEFT] = NULL;
    dview->syntax_runs[DIFF_RIGHT] = NULL;
    dview->syntax_src[DIFF_LEFT] = NULL;
    dview->syntax_src[DIFF_RIGHT] = NULL;
    dview->dsrc = dsrc;
    dview->converter = str_cnv_from_term;
    dview_set_codeset (dview);
    dview->a[DIFF_LEFT] = g_array_new (FALSE, FALSE, sizeof (DIFFLN));
    g_array_set_clear_func (dview->a[DIFF_LEFT], cc_free_elt);
    dview->a[DIFF_RIGHT] = g_array_new (FALSE, FALSE, sizeof (DIFFLN));
    g_array_set_clear_func (dview->a[DIFF_RIGHT], cc_free_elt);

    return 0;
}

/* --------------------------------------------------------------------------------------------- */

/* Take away what makes @dview a merge; the view is one of two files then */
static void
merge3_free (WDiff *dview)
{
    if (dview->a[DIFF_MERGED] != NULL)
    {
        g_array_free (dview->a[DIFF_MERGED], TRUE);
        dview->a[DIFF_MERGED] = NULL;
    }
    MC_PTR_FREE (dview->label[DIFF_MERGED]);
    MC_PTR_FREE (dview->syntax_name[DIFF_MERGED]);
    if (dview->chunks != NULL)
        g_array_free (dview->chunks, TRUE);
    dview->chunks = NULL;
    if (dview->bchunks != NULL)
        g_array_free (dview->bchunks, TRUE);
    dview->bchunks = NULL;
    if (dview->choices != NULL)
        g_array_free (dview->choices, TRUE);
    dview->choices = NULL;
    MC_PTR_FREE (dview->merge_base_label);
    MC_PTR_FREE (dview->merge_base);
    if (dview->merge_tmp != NULL)
        unlink (dview->merge_tmp);
    MC_PTR_FREE (dview->merge_tmp);
    MC_PTR_FREE (dview->merge_out);
    dview->file[DIFF_MERGED] = NULL;
    dview->merged[DIFF_MERGED] = FALSE;
    dview->nfiles = 2;
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_fini (WDiff *dview)
{
    if (dview->dsrc != DATA_SRC_MEM)
    {
        dview_fclose (dview->f[DIFF_RIGHT]);
        dview_fclose (dview->f[DIFF_LEFT]);
    }

    if (dview->converter != str_cnv_from_term)
        str_close_conv (dview->converter);

    destroy_hdiff (dview);
    dview_free_syntax_runs (dview);
    if (dview->a[DIFF_LEFT] != NULL)
    {
        g_array_free (dview->a[DIFF_LEFT], TRUE);
        dview->a[DIFF_LEFT] = NULL;
    }
    if (dview->a[DIFF_RIGHT] != NULL)
    {
        g_array_free (dview->a[DIFF_RIGHT], TRUE);
        dview->a[DIFF_RIGHT] = NULL;
    }
    g_free (dview->label[DIFF_LEFT]);
    g_free (dview->label[DIFF_RIGHT]);
    g_free (dview->syntax_name[DIFF_LEFT]);
    g_free (dview->syntax_name[DIFF_RIGHT]);
    merge3_free (dview);
}

/* --------------------------------------------------------------------------------------------- */

/* Whether the column of state symbols shows: asked for, or needed in syntax mode when the
   skin gives some state of a line the background of the normal text. */
static gboolean
dview_shows_symbols (const WDiff *dview)
{
    int states[4];
    size_t n = 0;

    if (dview->display_symbols || !tty_use_colors () || mc_global.tty.disable_colors)
        return TRUE;
    if (!dview->syntax)
        return FALSE;

    states[n++] = dview_pair_on_terminal_ground (DIFFVIEWER_ADDED_COLOR, LINE_DISTANCE);
    states[n++] = dview_pair_on_terminal_ground (DIFFVIEWER_REMOVED_COLOR, LINE_DISTANCE);
    states[n++] = dview_pair_on_terminal_ground (DIFFVIEWER_CHANGEDLINE_COLOR, LINE_DISTANCE);
    if (dview->nfiles == 3)
        states[n++] = dview_pair_on_terminal_ground (DIFFVIEWER_CONFLICT_COLOR, LINE_DISTANCE);

    return dview_state_needs_gutter (states, n);
}

/* --------------------------------------------------------------------------------------------- */

/* Syntax and word attributes are byte-indexed, but the pane is measured in cells.  The characters
   [@mark_from, @mark_to) of @text are marked, in the colors of the editor's mark */
static void
dview_draw_text (const WDiff *dview, int y, int x, int width, const char *text, const int *syntax,
                 int background, const char *attributes, int changed_background, gboolean emphasize,
                 int mark_from, int mark_to)
{
    int column = 0, unit = 0;

    tty_gotoyx (y, x);
    for (size_t byte = 0; text[byte] != '\0';)
    {
        int len = 1;
        int ch = dview->utf8 ? dview_get_utf (text, byte, &len) : dview_get_byte (text, byte);
        const gboolean changed = attributes != NULL && attributes[byte] != 0;
        int cells = 1;

        if (dview->utf8 && !g_unichar_isprint (ch))
            ch = '.';
        if (mc_global.utf8_display)
        {
            if (!dview->utf8)
                ch = convert_from_8bit_to_utf_c ((unsigned char) ch, dview->converter);
            cells = g_unichar_iszerowidth (ch) ? 0 : (g_unichar_iswide (ch) ? 2 : 1);
        }
        else if (dview->utf8)
            ch = convert_from_utf_to_current_c (ch, dview->converter);
        else
            ch = convert_to_display_c (ch);

        if (column + cells > width)
            break;
        if (column != 0 || cells != 0)
        {
            if (unit >= mark_from && unit < mark_to)
                tty_setcolor (EDITOR_MARKED_COLOR);
            else
                tty_setcolor (dview_compose (
                    syntax[byte], changed ? changed_background : background, changed && emphasize));
            tty_print_anychar (ch);
        }
        column += cells;
        unit++;
        byte += len;
    }
    if (column < width)
    {
        tty_setcolor (background);
        tty_draw_hline (y, x + column, ' ', width - column);
    }
}

/* --------------------------------------------------------------------------------------------- */
/* The column of line @p where the character at column @col starts, its byte in @byte; past the
   end, or with @col < 0, the width of the line and its length without the newline.  Columns are
   those of the drawing: a character one, a tab up to its stop */

static int
dview_line_column (const WDiff *dview, const DIFFLN *p, int col, gsize *byte)
{
    const int ts = dview->tab_size > 0 && dview->tab_size < 9 ? dview->tab_size : 8;
    const char *s = p->p;
    const gsize len = s != NULL ? p->u.len : 0;
    gsize b = 0;
    int u = 0, i = 0;

    while (b < len && s[b] != '\n' && !(s[b] == '\r' && (b + 1 == len || s[b + 1] == '\n')))
    {
        int units = 1, bytes = 1;

        if (s[b] == '\t')
            units = TAB_SKIP (ts, i);
        else if (dview->utf8)
            (void) dview_get_utf (s, b, &bytes);
        // the stops of the tabs as cvt_mget () counts them: by bytes
        i += s[b] == '\t' ? units : bytes;
        if (col >= 0 && col < u + units)
            break;
        u += units;
        b += (gsize) bytes;
    }
    if (byte != NULL)
        *byte = b;
    return u;
}

/* --------------------------------------------------------------------------------------------- */
/* The cells of the screen the character at byte @b of @s takes, as dview_draw_text () draws it */

static int
dview_char_cells (const WDiff *dview, const char *s, gsize b)
{
    int len = 1;
    int ch = dview->utf8 ? dview_get_utf (s, b, &len) : dview_get_byte (s, b);

    if (!mc_global.utf8_display)
        return 1;
    if (dview->utf8 && !g_unichar_isprint (ch))
        ch = '.';
    else if (!dview->utf8)
        ch = convert_from_8bit_to_utf_c ((unsigned char) ch, dview->converter);
    return g_unichar_iszerowidth (ch) ? 0 : (g_unichar_iswide (ch) ? 2 : 1);
}

/* --------------------------------------------------------------------------------------------- */
/* The cells of each column of line @p, one int each, into @cells; a tab is a column of one cell
   up to its stop */

static void
dview_line_cells (const WDiff *dview, const DIFFLN *p, GArray *cells)
{
    const int ts = dview->tab_size > 0 && dview->tab_size < 9 ? dview->tab_size : 8;
    const char *s = p->p;
    const gsize len = s != NULL ? p->u.len : 0;
    gsize b = 0;
    int i = 0;

    g_array_set_size (cells, 0);
    while (b < len && s[b] != '\n' && !(s[b] == '\r' && (b + 1 == len || s[b + 1] == '\n')))
    {
        int bytes = 1;

        if (s[b] == '\t')
        {
            const int units = TAB_SKIP (ts, i);
            const int one = 1;

            for (int k = 0; k < units; k++)
                g_array_append_val (cells, one);
            i += units;
        }
        else
        {
            const int c = dview_char_cells (dview, s, b);

            if (dview->utf8)
                (void) dview_get_utf (s, b, &bytes);
            g_array_append_val (cells, c);
            i += bytes;
        }
        b += (gsize) bytes;
    }
}

/* --------------------------------------------------------------------------------------------- */
/* The cells of the row @row of the side @side, one per column when it has no line there */

static GArray *
dview_row_cells (const WDiff *dview, int side, int row)
{
    GArray *cells = g_array_new (FALSE, FALSE, sizeof (int));

    if (dview->nfiles == 2 && side >= DIFF_LEFT && side <= DIFF_RIGHT && row >= 0
        && (guint) row < dview->a[side]->len)
    {
        const DIFFLN *p = &g_array_index (dview->a[side], DIFFLN, row);

        if (p->line != 0)
            dview_line_cells (dview, p, cells);
    }
    return cells;
}

/* --------------------------------------------------------------------------------------------- */
/* The columns [@from, @to) of the row @row of the side @ord that are marked; FALSE when none */

static gboolean
dview_row_mark_columns (const WDiff *dview, diff_place_t ord, size_t row, int *from, int *to)
{
    const gboolean forward = dview->mark_from < dview->mark_to
        || (dview->mark_from == dview->mark_to && dview->mark_from_col <= dview->mark_to_col);
    const int r1 = forward ? dview->mark_from : dview->mark_to;
    const int c1 = forward ? dview->mark_from_col : dview->mark_to_col;
    const int r2 = forward ? dview->mark_to : dview->mark_from;
    const int c2 = forward ? dview->mark_to_col : dview->mark_from_col;

    if (!dview->marked || (int) ord != dview->mark_side || (int) row < r1 || (int) row > r2)
        return FALSE;
    *from = (int) row == r1 ? c1 : 0;
    *to = (int) row == r2 ? c2 : G_MAXINT;
    return *from < *to;
}

/* --------------------------------------------------------------------------------------------- */

static int
dview_display_file (const WDiff *dview, diff_place_t ord, int r, int c, int height, int width)
{
    size_t i, k;
    int j;
    char buf[BUFSIZ];
    FBUF *f = dview->f[ord];
    int skip = dview->skip_cols;
    gboolean display_symbols = dview_shows_symbols (dview);
    int display_numbers = dview->display_numbers;
    gboolean show_cr = dview->show_cr;
    int tab_size = 8;
    const DIFFLN *p;
    int nwidth = display_numbers;
    int xwidth, text_bytes;
    int scol[BUFSIZ];
    int line_color;
    int sz;
    gboolean mark_line = FALSE;
    gboolean row_marked;
    int mark_from, mark_to;
    const int c_added = dview_pair_on_terminal_ground (DIFFVIEWER_ADDED_COLOR, LINE_DISTANCE);
    const int c_removed = dview_pair_on_terminal_ground (DIFFVIEWER_REMOVED_COLOR, LINE_DISTANCE);
    const int c_changed = dview_pair_on_terminal_ground (DIFFVIEWER_CHANGED_COLOR, LINE_DISTANCE);
    const int c_chgline =
        dview_pair_on_terminal_ground (DIFFVIEWER_CHANGEDLINE_COLOR, LINE_DISTANCE);
    const int c_chgnew = dview_pair_on_terminal_ground (DIFFVIEWER_CHANGEDNEW_COLOR, WORD_DISTANCE);
    const int c_conflict = dview_pair_on_terminal_ground (DIFFVIEWER_CONFLICT_COLOR, LINE_DISTANCE);
    run_walk_t w;
    const gboolean word_mark = dview->syntax && dview_word_needs_mark (c_chgnew, c_chgline);

    xwidth = display_numbers;
    if (display_symbols)
        xwidth++;
    if (dview->tab_size > 0 && dview->tab_size < 9)
        tab_size = dview->tab_size;

    if (xwidth != 0)
    {
        if (xwidth > width && display_symbols)
        {
            xwidth--;
            display_symbols = FALSE;
        }
        if (xwidth > width && display_numbers != 0)
        {
            xwidth = width;
            display_numbers = width;
        }

        xwidth++;
        c += xwidth;
        width -= xwidth;
        if (width < 0)
            width = 0;
    }

    if ((int) sizeof (buf) <= width || (int) sizeof (buf) <= nwidth)
    {
        // abnormal, but avoid buffer overflow
        return -1;
    }

    text_bytes = dview->utf8 ? MIN (width * 4, (int) sizeof (buf) - 1) : width;
    for (i = dview->skip_rows, j = 0; i < dview->a[ord]->len && j < height; j++, i++)
    {
        int ch;
        p = (DIFFLN *) &g_array_index (dview->a[ord], DIFFLN, i);
        ch = p->ch;
        row_marked = dview_row_mark_columns (dview, ord, i, &mark_from, &mark_to);
        // on the screen: from the first column shown
        if (row_marked)
        {
            mark_from = MAX (mark_from - skip, 0);
            if (mark_to != G_MAXINT)
                mark_to -= skip;
        }
        else
            mark_from = mark_to = -1;
        line_color = CORE_NORMAL_COLOR;
        if (display_symbols)
        {
            /* In syntax mode the body of the line carries the syntax colors, so the
               state of the line is shown here instead: the marker column keeps the
               skin's own diff pair, which stays readable whatever the skin does. */
            int gutter = CORE_NORMAL_COLOR;

            if (dview->syntax)
                switch (ch)
                {
                case ADD_CH:
                    gutter = c_added;
                    break;
                case DEL_CH:
                    gutter = c_removed;
                    break;
                case CHG_CH:
                    gutter = c_chgline;
                    break;
                case CNF_CH:
                    gutter = c_conflict;
                    break;
                default:
                    break;
                }

            tty_setcolor (gutter);
            tty_gotoyx (r + j, c - 2);
            tty_print_char (ch);
        }
        tty_setcolor (line_color);
        if (p->line != 0)
        {
            if (display_numbers != 0)
            {
                tty_gotoyx (r + j, c - xwidth);
                g_snprintf (buf, display_numbers + 1, "%*d", nwidth, p->line);
                tty_print_string (str_fit_to_term (buf, nwidth, J_LEFT_FIT));
            }
            if (ch == ADD_CH)
                line_color = c_added;
            if (ch == CHG_CH)
                line_color = c_chgline;
            if (ch == CNF_CH)
                line_color = c_conflict;
            tty_setcolor (line_color);
            if (f == NULL)
            {
                if (i == (size_t) dview->search.last_found_line)
                {
                    line_color = EDITOR_MARKED_COLOR;
                    tty_setcolor (line_color);
                }
                else if (dview->hdiff != NULL && g_ptr_array_index (dview->hdiff, i) != NULL)
                {
                    char att[BUFSIZ];

                    memset (scol, -1, sizeof (scol));
                    run_walk_init (&w, dview, ord, p);
                    sz = cvt_mgeta (p->p, p->u.len, buf, text_bytes, skip, tab_size, show_cr,
                                    g_ptr_array_index (dview->hdiff, i), ord, att, &w, scol);

                    // no word marks where most of the line has changed: its background
                    // already shows it
                    mark_line = FALSE;
                    if (word_mark)
                    {
                        int t, marked = 0, total = 0;

                        for (t = 0; t < sz && t < width; t++, total++)
                            if (att[t] != 0)
                                marked++;
                        mark_line = marked != 0 && marked * 2 < total;
                    }

                    dview_draw_text (dview, r + j, c, width, buf, scol, c_chgline, att, c_chgnew,
                                     mark_line, mark_from, mark_to);
                    continue;
                }

                /* a merge has no changed words to show, the whole line is the change */
                if (ch == CHG_CH && dview->nfiles == 2)
                {
                    line_color = c_chgnew;
                    tty_setcolor (line_color);
                }

                memset (scol, -1, sizeof (scol));
                run_walk_init (&w, dview, ord, p);
                cvt_mget (p->p, p->u.len, buf, text_bytes, skip, tab_size, show_cr, &w, scol);
            }
            else
            {
                memset (scol, -1, sizeof (scol));
                cvt_fget (f, p->u.off, buf, width, skip, tab_size, show_cr);
            }
        }
        else
        {
            if (display_numbers != 0)
            {
                tty_gotoyx (r + j, c - xwidth);
                fill_by_space (buf, display_numbers, TRUE);
                tty_print_string (buf);
            }
            if (ch == DEL_CH)
                line_color = c_removed;
            if (ch == CHG_CH)
                line_color = c_changed;
            if (ch == CNF_CH)
                line_color = c_conflict;
            mark_from = mark_to = -1;
            tty_setcolor (line_color);
            memset (scol, -1, sizeof (scol));
            fill_by_space (buf, width, TRUE);
        }
        dview_draw_text (dview, r + j, c, width, buf, scol, line_color, NULL, 0, FALSE, mark_from,
                         mark_to);
    }

    tty_setcolor (CORE_NORMAL_COLOR);
    k = width;
    if (width < xwidth - 1)
        k = xwidth - 1;
    fill_by_space (buf, k, TRUE);
    for (; j < height; j++)
    {
        if (xwidth != 0)
        {
            tty_gotoyx (r + j, c - xwidth);
            tty_print_string (str_fit_to_term (buf, xwidth - 1, J_LEFT_FIT));
        }
        tty_gotoyx (r + j, c);
        tty_print_string (str_fit_to_term (buf, width, J_LEFT_FIT));
    }

    return 0;
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_status (const WDiff *dview, diff_place_t ord, int width, int y, int c)
{
    /* the frame below has the name of the file; this line has where the view stands */
    int linenum, lineofs;
    const char *what;
    int count;
    char buf[BUF_MEDIUM];

    get_line_numbers (dview->a[ord], dview->skip_rows, &linenum, &lineofs);

    if (ord == DIFF_LEFT)
    {
        what = "Col";
        count = dview->skip_cols;
    }
    else if (ord == DIFF_MERGED)
    {
        what = "Cnf";
        count = dview->nconflicts;
    }
    else
    {
        what = "Dif";
        count = dview->ndiff;
    }

    g_snprintf (buf, sizeof (buf), "%s Line %d+%d  %s %d", dview->merged[ord] ? "*" : " ", linenum,
                lineofs, what, count);

    tty_setcolor (dview->focused && ord == (dview->nfiles == 3 ? DIFF_MERGED : dview->active)
                      ? EDITOR_MARKED_COLOR
                      : STATUSBAR_COLOR);
    tty_gotoyx (y, c);
    tty_print_string (str_fit_to_term (buf, width, J_LEFT_FIT));
}

/* --------------------------------------------------------------------------------------------- */

/* A path after @prefix on line @y of a frame, centered and clear of the separator at @xwidth */
static void
dview_frame_title (int y, int x, int width, int xwidth, const char *prefix, const char *file)
{
    char *text;
    int room, tx;

    room = width - xwidth - 6;
    if (prefix != NULL)
        room -= str_term_width1 (prefix) + 1;
    if (file == NULL || (room < 3 && (prefix == NULL || room < -1)))
        return;

    // the path gives way, the prefix stays whole, alone when the path does not fit
    if (prefix == NULL)
        text = g_strdup (str_term_trim (file, room));
    else if (room < 3)
        text = g_strdup (prefix);
    else
        text = g_strconcat (prefix, " ", str_term_trim (file, room), (char *) NULL);
    tx = MAX (x + xwidth + 1, x + (width - str_term_width1 (text) - 2) / 2);
    tty_gotoyx (y, tx);
    tty_printf (" %s ", text);
    g_free (text);
}

/* --------------------------------------------------------------------------------------------- */

/* The mark of the line the keys act on, on the left line of the frame at @y, @x */
static void
dview_mark_line (int y, int x)
{
    tty_setcolor (DIFFVIEWER_LINEMARK_COLOR);
    tty_gotoyx (y + 1, x);
    tty_print_char (mc_tty_frm[MC_TTY_FRM_DLEFTMIDDLE]);
}

/* --------------------------------------------------------------------------------------------- */

static void
dview_update (WDiff *dview)
{
    const WRect *area = &WIDGET (dview)->rect;
    const int width = area->cols;
    int height = dview->height;
    /* a file in a box: the status line above it, the frame from row y, h rows */
    struct
    {
        diff_place_t ord;
        int x, y, w, h;
    } panes[DIFF_COUNT];
    int npanes = 0;
    int last;
    int i;

    last = dview->a[DIFF_LEFT]->len - 1;

    if (dview->skip_rows > last)
        dview->skip_rows = dview->search.last_accessed_num_line = last;
    if (dview->skip_rows < 0)
        dview->skip_rows = dview->search.last_accessed_num_line = 0;
    if (dview->skip_cols < 0)
        dview->skip_cols = 0;

    if (height < 2)
        return;

    /* Composed pairs live for the frame only, so a skin change cannot leave stale
       indices behind, and the pairs go back to the terminal when the frame does.
       All columns are drawn below, and they share what they compose. */
    dview_frame_colors_drop ();

    // use an actual length of dview->a
    if (dview->display_numbers != 0 && !dview->embedded)
        dview->display_numbers = calc_nwidth (dview);

#define PANE(o, px, py, pw, ph)                                                                    \
    do                                                                                             \
    {                                                                                              \
        panes[npanes].ord = (o);                                                                   \
        panes[npanes].x = area->x + (px);                                                          \
        panes[npanes].y = area->y + (py);                                                          \
        panes[npanes].w = (pw);                                                                    \
        panes[npanes++].h = (ph);                                                                  \
    }                                                                                              \
    while (FALSE)

    if (dview->nfiles == 3)
    {
        // the status line over each frame; embedded, the title of the result has the count
        const int sy = dview->embedded ? 0 : 1;

        if (dview->full)
            PANE (DIFF_MERGED, 0, sy, width, height);
        else if (width >= MERGE3_MIN_COLS || height < 9)
        {
            PANE (DIFF_LEFT, 0, sy, width / 3, height);
            PANE (DIFF_MERGED, width / 3, sy, width / 3, height);
            PANE (DIFF_RIGHT, 2 * (width / 3), sy, width - 2 * (width / 3), height);
        }
        else
        {
            /* a narrow screen: the two sides above, the result below them */
            const int top = (height - sy) / 2;

            PANE (DIFF_LEFT, 0, sy, width / 2, top);
            PANE (DIFF_RIGHT, width / 2, sy, width - width / 2, top);
            PANE (DIFF_MERGED, 0, top + 2 * sy, width, height - sy - top);
        }
    }
    else if (dview->full)
        // one file on the whole screen: the active one, which F4 edits
        PANE (dview->active, 0, 0, width, height);
    else
    {
        PANE (dview->ord, 0, 0, dview->half1 + dview->bias, height);
        PANE (dview->ord == DIFF_LEFT ? DIFF_RIGHT : DIFF_LEFT, dview->half1 + dview->bias, 0,
              dview->half2 - dview->bias, height);
    }

#undef PANE

    if (dview->new_frame)
    {
        int xwidth;

        xwidth = dview->display_numbers;
        if (dview_shows_symbols (dview))
            xwidth++;
        if (xwidth != 0)
            xwidth++;

        for (i = 0; i < npanes; i++)
        {
            const int x = panes[i].x, y = panes[i].y, w = panes[i].w;
            const int bottom = y + panes[i].h - 1;
            /* in a merge only the result has the double frame; the sides are for reading.  Of
               two files the active one has it, and the other one is grey */
            const gboolean single = !dview->focused
                || panes[i].ord != (dview->nfiles == 3 ? DIFF_MERGED : dview->active);

            tty_setcolor (!single                  ? EDITOR_FRAME_ACTIVE_COLOR
                              : dview->nfiles == 2 ? DIFFVIEWER_DIMFRAME_COLOR
                                                   : CORE_FRAME_COLOR);
            if (w > 1)
                tty_draw_box (y, x, panes[i].h, w, single);

            if (xwidth != 0 && xwidth < w - 1)
            {
                tty_gotoyx (y, x + xwidth);
                tty_print_char (mc_tty_frm[single ? MC_TTY_FRM_TOPMIDDLE : MC_TTY_FRM_DTOPMIDDLE]);
                tty_gotoyx (bottom, x + xwidth);
                tty_print_char (
                    mc_tty_frm[single ? MC_TTY_FRM_BOTTOMMIDDLE : MC_TTY_FRM_DBOTTOMMIDDLE]);
                tty_draw_vline (y + 1, x + xwidth, mc_tty_frm[MC_TTY_FRM_VERT], panes[i].h - 2);
            }

            // the name of the file on the top line, as a panel has it; the middle of a merge
            // is the result, and its base goes on the bottom line
            if (dview->nfiles == 3 && panes[i].ord == DIFF_MERGED && dview->embedded)
            {
                // no status line: what is left to do is in the title, a star when unsaved
                char *count = dview->nconflicts == 0
                    ? g_strdup (_ ("no conflicts"))
                    : g_strdup_printf (ngettext ("%d conflict", "%d conflicts", dview->nconflicts),
                                       dview->nconflicts);

                dview_frame_title (y, x, w, xwidth,
                                   dview->merged[DIFF_MERGED] ? _ ("* Result:") : _ ("Result:"),
                                   count);
                g_free (count);
                dview_frame_title (bottom, x, w, xwidth, _ ("Base:"),
                                   dview->merge_base_label != NULL ? dview->merge_base_label
                                                                   : dview->merge_base);
            }
            else if (dview->nfiles == 3 && panes[i].ord == DIFF_MERGED)
            {
                dview_frame_title (y, x, w, xwidth, _ ("Result:"), dview->label[DIFF_MERGED]);
                dview_frame_title (bottom, x, w, xwidth, _ ("Base:"),
                                   dview->merge_base_label != NULL ? dview->merge_base_label
                                                                   : dview->merge_base);
            }
            else
            {
                // The editor draws its window controls at the end of the comparison title.
                const int title_width = y == area->y && x + w == area->x + width ? w - 11 : w;

                dview_frame_title (y, x, title_width, xwidth, NULL, dview->label[panes[i].ord]);
            }
        }
        dview->new_frame = FALSE;
    }

    for (i = 0; i < npanes; i++)
        if (panes[i].w > 2 && panes[i].h > 2)
        {
            if (dview->nfiles == 3 && !dview->embedded)
                dview_status (dview, panes[i].ord, panes[i].w, panes[i].y - 1, panes[i].x);
            dview_display_file (dview, panes[i].ord, panes[i].y + 1, panes[i].x + 1, panes[i].h - 2,
                                panes[i].w - 2);
        }

    // Mark the result line that the merge keys act on.
    if (dview->nfiles == 3 && dview->focused)
        for (i = 0; i < npanes; i++)
            if (panes[i].ord == DIFF_MERGED && panes[i].w > 2 && panes[i].h > 3)
                dview_mark_line (panes[i].y, panes[i].x);
}

/* --------------------------------------------------------------------------------------------- */

static int
merge3_init (WDiff *dview, const char *base, const char *label)
{
    const char *suffix;
    int fd;

    suffix = strrchr (x_basename (base), '.');
    fd = mc_mkstemps (&dview->merge_tmp, "mcmerge", suffix);
    if (fd < 0)
        return -1;
    close (fd);
    dview->nfiles = 3;
    dview->file[DIFF_MERGED] = dview->merge_tmp;
    dview->label[DIFF_MERGED] = g_strdup (label);
    dview->syntax_name[DIFF_MERGED] = g_strdup (label);
    dview->chunks = g_array_new (FALSE, FALSE, sizeof (MERGE3_CHUNK));
    dview->a[DIFF_MERGED] = g_array_new (FALSE, FALSE, sizeof (DIFFLN));
    g_array_set_clear_func (dview->a[DIFF_MERGED], cc_free_elt);

    dview->merge_base = g_strdup (base);
    dview->merge_base_label = g_strdup (_ ("Common ancestor"));
    dview->bchunks = g_array_new (FALSE, FALSE, sizeof (MERGE3_CHUNK));
    dview->choices = g_array_new (FALSE, TRUE, sizeof (MERGE3_CHOICE));
    if (!merge3_build (dview))
        return -1;

    return 0;
}

WDiff *
dview_embedded_new (const char *left, const char *right, const char *left_label,
                    const char *right_label, const char *base, const char *result_label,
                    const char *left_name, const char *right_name)
{
    WDiff *dview = g_new0 (WDiff, 1);

    dview->embedded = TRUE;
    if (dview_init (dview, left, right, left_label, right_label, DATA_SRC_MEM) < 0)
    {
        g_free (dview);
        return NULL;
    }
    dview->syntax_name[DIFF_LEFT] = g_strdup (left_name);
    dview->syntax_name[DIFF_RIGHT] = g_strdup (right_name);
    dview->read_only[DIFF_LEFT] = TRUE;
    dview->read_only[DIFF_RIGHT] = TRUE;
    // the number of each line in front of it, four columns whatever the length of the files
    dview->display_numbers = DIFFVIEWER_NUMBERS;
    if (base != NULL && merge3_init (dview, base, result_label) < 0)
    {
        dview_embedded_free (dview);
        return NULL;
    }
    dview->ndiff = redo_diff (dview);
    if (dview->ndiff < 0)
    {
        dview_embedded_free (dview);
        return NULL;
    }
    return dview;
}

/* --------------------------------------------------------------------------------------------- */

void
dview_embedded_free (WDiff *dview)
{
    g_free (dview->search.last_string);
    mc_search_free (dview->search.handle);
    dview_frame_colors_drop ();
    dview_fini (dview);
    g_free (dview);
}

/* --------------------------------------------------------------------------------------------- */

void
dview_embedded_draw (WDiff *dview, const WRect *area, int top, int offset, gboolean focused)
{
    WIDGET (dview)->rect = *area;
    dview->focused = focused;
    dview_compute_areas (dview);
    dview->skip_rows = top;
    dview->skip_cols = offset;
    dview->new_frame = TRUE;
    dview_update (dview);
}

/* --------------------------------------------------------------------------------------------- */
/* Mark the side @side of two files from the column @from_col of the row @from to the column
   @to_col of the row @to, that one left out; a side < 0 marks nothing */

gboolean
dview_embedded_mark (WDiff *dview, int side, int from, int from_col, int to, int to_col)
{
    const int last = (int) dview->a[DIFF_LEFT]->len - 1;

    if (side < 0)
    {
        dview->marked = FALSE;
        return TRUE;
    }
    if (dview->nfiles != 2 || side > DIFF_RIGHT || last < 0)
        return FALSE;
    dview->marked = TRUE;
    dview->mark_side = side;
    dview->mark_from = CLAMP (from, 0, last);
    dview->mark_from_col = MAX (from_col, 0);
    dview->mark_to = CLAMP (to, 0, last);
    dview->mark_to_col = MAX (to_col, 0);
    return TRUE;
}

/* --------------------------------------------------------------------------------------------- */
/* The text marked, a newline between two lines; the rows that are lines of the other side only
   are none of them.  NULL when nothing is marked */

char *
dview_embedded_marked_text (const WDiff *dview)
{
    GString *text;
    gboolean first = TRUE;
    int row;

    if (!dview->marked)
        return NULL;
    text = g_string_new (NULL);
    for (row = MIN (dview->mark_from, dview->mark_to);
         row <= MAX (dview->mark_from, dview->mark_to); row++)
    {
        const DIFFLN *p = &g_array_index (dview->a[dview->mark_side], DIFFLN, row);
        int from, to;
        gsize b1, b2;

        if (p->line == 0)
            continue;
        if (!first)
            g_string_append_c (text, '\n');
        first = FALSE;
        if (!dview_row_mark_columns (dview, (diff_place_t) dview->mark_side, (size_t) row, &from,
                                     &to))
            continue;
        (void) dview_line_column (dview, p, from, &b1);
        (void) dview_line_column (dview, p, to == G_MAXINT ? -1 : to, &b2);
        if (b2 > b1)
            g_string_append_len (text, (const char *) p->p + b1, (gssize) (b2 - b1));
    }
    return g_string_free (text, FALSE);
}

/* --------------------------------------------------------------------------------------------- */
/* The columns of the row @row of the side @side: 0 for a row that is a line of the other side
   only, -1 when there is no such row */

int
dview_embedded_width (const WDiff *dview, int side, int row)
{
    const DIFFLN *p;

    if (dview->nfiles != 2 || side < DIFF_LEFT || side > DIFF_RIGHT || row < 0
        || (guint) row >= dview->a[side]->len)
        return -1;
    p = &g_array_index (dview->a[side], DIFFLN, row);
    return p->line == 0 ? 0 : dview_line_column (dview, p, -1, NULL);
}

/* --------------------------------------------------------------------------------------------- */
/* The lines of the side @ord in the rows [@from, @to): the first one counted from 0 and how many;
   a side with none of them gives where they would go, after its lines above */

static void
dview_rows_lines (const WDiff *dview, int ord, int from, int to, int *first, int *count)
{
    const GArray *a = dview->a[ord];
    int row;

    *first = -1;
    *count = 0;
    for (row = from; row < to; row++)
    {
        const int line = g_array_index (a, DIFFLN, row).line;

        if (line == 0)
            continue;
        if (*first < 0)
            *first = line - 1;
        (*count)++;
    }
    if (*first >= 0)
        return;
    *first = 0;
    for (row = from - 1; row >= 0; row--)
    {
        const int line = g_array_index (a, DIFFLN, row).line;

        if (line != 0)
        {
            *first = line;
            break;
        }
    }
}

/* --------------------------------------------------------------------------------------------- */

GString *
dview_embedded_take (const WDiff *dview, int row, int to, int *start)
{
    const GArray *a;
    text_lines_t lines[2];
    const text_lines_t *parts[3];
    int from, end, first[DIFF_COUNT], count[DIFF_COUNT], part_first[3], part_count[3];
    const int other = to == DIFF_LEFT ? DIFF_RIGHT : DIFF_LEFT;
    GString *text = NULL;

    if (dview->nfiles != 2 || (to != DIFF_LEFT && to != DIFF_RIGHT))
        return NULL;
    a = dview->a[DIFF_LEFT];
    if (row < 0 || (guint) row >= a->len || g_array_index (a, DIFFLN, row).ch == ' ')
        return NULL;
    for (from = row; from > 0 && g_array_index (a, DIFFLN, from - 1).ch != ' '; from--)
        ;
    for (end = row + 1; (guint) end < a->len && g_array_index (a, DIFFLN, end).ch != ' '; end++)
        ;
    dview_rows_lines (dview, DIFF_LEFT, from, end, &first[DIFF_LEFT], &count[DIFF_LEFT]);
    dview_rows_lines (dview, DIFF_RIGHT, from, end, &first[DIFF_RIGHT], &count[DIFF_RIGHT]);

    lines[DIFF_LEFT].data = lines[DIFF_RIGHT].data = NULL;
    lines[DIFF_LEFT].start = lines[DIFF_RIGHT].start = NULL;
    if (text_lines_load (&lines[DIFF_LEFT], dview->file[DIFF_LEFT])
        && text_lines_load (&lines[DIFF_RIGHT], dview->file[DIFF_RIGHT])
        && first[to] + count[to] <= text_lines_count (&lines[to])
        && first[other] + count[other] <= text_lines_count (&lines[other]))
    {
        // the side @to with the lines of the change put in from the other side
        parts[0] = parts[2] = &lines[to];
        parts[1] = &lines[other];
        part_first[0] = 0;
        part_count[0] = first[to];
        part_first[1] = first[other];
        part_count[1] = count[other];
        part_first[2] = first[to] + count[to];
        part_count[2] = text_lines_count (&lines[to]) - part_first[2];
        text = text_lines_join_parts (parts, part_first, part_count, 3);
        if (start != NULL)
            *start = from;
    }
    text_lines_free (&lines[DIFF_LEFT]);
    text_lines_free (&lines[DIFF_RIGHT]);
    return text;
}

/* --------------------------------------------------------------------------------------------- */

int
dview_embedded_cells (const WDiff *dview, int side, int row, int from, int to)
{
    GArray *cells = dview_row_cells (dview, side, row);
    int n = 0, k;

    for (k = MAX (from, 0); k < to; k++)
        n += (guint) k < cells->len ? g_array_index (cells, int, k) : 1;
    g_array_free (cells, TRUE);
    return n;
}

/* --------------------------------------------------------------------------------------------- */

int
dview_embedded_column_at (const WDiff *dview, int side, int row, int from, int cell)
{
    GArray *cells = dview_row_cells (dview, side, row);
    int k, n = 0;

    for (k = MAX (from, 0); (guint) k < cells->len; k++)
    {
        const int c = g_array_index (cells, int, k);

        if (n + c > cell)
            break;
        n += c;
    }
    // past the end of the line a column is a cell
    if ((guint) k >= cells->len)
        k += MAX (0, cell - n);
    g_array_free (cells, TRUE);
    return k;
}

/* --------------------------------------------------------------------------------------------- */

int
dview_embedded_gutter (const WDiff *dview)
{
    return dview->display_numbers + (dview_shows_symbols (dview) ? 1 : 0) + 1;
}

/* --------------------------------------------------------------------------------------------- */

gboolean
dview_embedded_choose (WDiff *dview, int row, gboolean right, gboolean add)
{
    int ord;

    if (dview->nfiles != 3)
        return FALSE;
    dview->skip_rows = row;
    if (!merge3_toggle (dview, right ? DIFF_RIGHT : DIFF_LEFT, add))
        return TRUE;
    destroy_hdiff (dview);
    dview_free_syntax_runs (dview);
    for (ord = 0; ord < dview->nfiles; ord++)
        g_array_set_size (dview->a[ord], 0);
    dview->ndiff = redo_diff (dview);
    return dview->ndiff >= 0;
}

/* --------------------------------------------------------------------------------------------- */

int
dview_embedded_conflict (WDiff *dview, int row, gboolean forward)
{
    if (dview->nfiles != 3)
        return row;
    dview->skip_rows = row;
    return merge3_find_chunk (dview, forward, TRUE);
}
