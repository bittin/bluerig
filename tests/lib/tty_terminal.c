/*
   lib/tty on a pseudo-terminal: what is asked of the terminal and what it answers, the modes of
   the mouse and of the keyboard turned on and off, the lines drawn, the size and its signal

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

#define TEST_SUITE_NAME "/lib/tty_terminal"

#include "tests/mctest.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <unistd.h>
#ifdef HAVE_PTY_H
#include <pty.h>
#endif
#ifdef HAVE_UTIL_H
#include <util.h>
#endif

#include "lib/global.h"
#include "lib/strutil.h"
#include "lib/util.h"
#include "lib/tty/tty.h"
#include "lib/tty/tty-slang.h"
#include "lib/tty/key.h"
#include "lib/tty/mouse.h"
#include "lib/tty/color.h"

/*** file scope variables ************************************************************************/

/* the pseudo-terminal: the side of the terminal and the side of the program */
static int master = -1, slave = -1;

/* what the program wrote to the terminal, read all the time by a thread */
static GThread *reader = NULL;
static gint reader_stop = 0;
static GMutex written_lock;
static GString *written = NULL;

/*** mocks ***************************************************************************************/

/* the one of lib/utilunix.c, which nothing else of this test brings in */
int
my_sigaction (int signum, const struct sigaction *act, struct sigaction *oldact)
{
    return sigaction (signum, act, oldact);
}

/* --------------------------------------------------------------------------------------------- */

/* the one of lib/widget, which draws the dialogs: here the screen only */
void mc_refresh (void);

void
mc_refresh (void)
{
    tty_refresh ();
}

/*** file scope functions ************************************************************************/

static gpointer
read_away (gpointer data)
{
    char buf[4096];

    (void) data;
    while (g_atomic_int_get (&reader_stop) == 0)
    {
        struct pollfd pfd = { master, POLLIN, 0 };

        if (poll (&pfd, 1, 10) > 0)
        {
            const ssize_t n = read (master, buf, sizeof (buf));

            if (n > 0)
            {
                g_mutex_lock (&written_lock);
                g_string_append_len (written, buf, n);
                g_mutex_unlock (&written_lock);
            }
            else if (n < 0 && errno != EAGAIN && errno != EINTR)
                break;
        }
    }
    return NULL;
}

/* --------------------------------------------------------------------------------------------- */

/* @text written to the terminal within a second */
static gboolean
was_written (const char *text)
{
    int i;

    for (i = 0; i < 100; i++)
    {
        gboolean found;

        g_mutex_lock (&written_lock);
        found = strstr (written->str, text) != NULL;
        g_mutex_unlock (&written_lock);
        if (found)
            return TRUE;
        g_usleep (10000);
    }
    return FALSE;
}

/* --------------------------------------------------------------------------------------------- */

/* nothing written for a while */
static gboolean
nothing_written (void)
{
    gboolean empty;

    g_usleep (50000);
    g_mutex_lock (&written_lock);
    empty = written->len == 0;
    g_mutex_unlock (&written_lock);
    return empty;
}

/* --------------------------------------------------------------------------------------------- */

static void
forget_written (void)
{
    g_usleep (20000);
    g_mutex_lock (&written_lock);
    g_string_truncate (written, 0);
    g_mutex_unlock (&written_lock);
}

/* --------------------------------------------------------------------------------------------- */

/* what the terminal answers or the user types */
static void
answer (const char *text)
{
    const size_t len = strlen (text);

    ck_assert_int_eq (write (master, text, len), (ssize_t) len);
    // in the input of the program before it reads
    g_usleep (20000);
}

/* --------------------------------------------------------------------------------------------- */

/* the next key, waited for */
static int
next_key (void)
{
    Gpm_Event ev = { 0 };

    ev.x = -1;
    return tty_get_event (&ev, FALSE, TRUE);
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    struct winsize size = { 0 };

    size.ws_row = 24;
    size.ws_col = 80;
    ck_assert_int_eq (openpty (&master, &slave, NULL, NULL, &size), 0);
    (void) fcntl (master, F_SETFL, fcntl (master, F_GETFL) | O_NONBLOCK);
    // the program reads and writes the terminal on its standard input and output
    ck_assert_int_eq (dup2 (slave, STDIN_FILENO), STDIN_FILENO);
    ck_assert_int_eq (dup2 (slave, STDOUT_FILENO), STDOUT_FILENO);
    written = g_string_new ("");
    g_atomic_int_set (&reader_stop, 0);
    reader = g_thread_new ("terminal", read_away, NULL);

    setenv ("TERM", "xterm", 1);
    unsetenv ("COLORTERM");
    unsetenv ("BLUERIG_KITTY_KEYBOARD");
    unsetenv ("BLUERIG_WIN32_INPUT");
    setenv ("LINES", "24", 1);
    setenv ("COLUMNS", "80", 1);
    str_init_strings ("UTF-8");
    mc_global.tty.xterm_flag = TRUE;
    mc_global.tty.disable_x11 = TRUE;
    mc_global.utf8_display = TRUE;
    mc_global.tty.color_terminal_string = (char *) "";
    SLang_TT_Read_FD = STDIN_FILENO;
    SLang_TT_Write_FD = STDOUT_FILENO;
    init_key ();
    tty_init (TRUE, TRUE);
    forget_written ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    tty_shutdown ();
    done_key ();
    g_atomic_int_set (&reader_stop, 1);
    g_thread_join (reader);
    reader = NULL;
    g_string_free (written, TRUE);
    written = NULL;
    close (slave);
    close (master);
    master = slave = -1;
    str_uninit_strings ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the terminal asked of the kitty keyboard, of the Win32 input mode and of DA1; it knows both,
   and a key typed among the answers is the user's */
START_TEST (test_probe_both)
{
    answer ("\033[?1u"
            "\033[?9001;2$y"
            "x"
            "\033[?62;22c");
    tty_probe_terminal ();
    ck_assert (was_written ("\033[?u\033[?9001$p\033[c"));
    ck_assert (tty_has_kitty_keyboard ());
    ck_assert (tty_has_win32_input ());
    ck_assert_int_eq (next_key (), 'x');

    // the Win32 input mode goes first, with the focus reports the keybar wants
    keybar_modifiers = TRUE;
    forget_written ();
    enable_kitty_keyboard ();
    ck_assert (was_written ("\033[?9001h\033[?1004h"));
    // once is enough
    forget_written ();
    enable_kitty_keyboard ();
    ck_assert (nothing_written ());

    // off: what the terminal still sends meanwhile is dropped
    answer ("late");
    disable_kitty_keyboard ();
    ck_assert (was_written ("\033[?1004l\033[?9001l"));
    answer ("y");
    ck_assert_int_eq (next_key (), 'y');
    keybar_modifiers = FALSE;
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the kitty keyboard alone: the Win32 mode is permanently off; its flags, more of them wanted,
   and off */
START_TEST (test_probe_kitty)
{
    answer ("\033[?0u"
            "\033[?9001;4$y"
            "\033[?62c");
    tty_probe_terminal ();
    ck_assert (tty_has_kitty_keyboard ());
    ck_assert (!tty_has_win32_input ());
    ck_assert (!tty_has_sixel ());

    forget_written ();
    enable_kitty_keyboard ();
    ck_assert (was_written ("\033[>"));
    forget_written ();
    tty_kitty_keyboard_want (2 | 8 | 16);
    ck_assert (was_written ("\033[="));
    forget_written ();
    // the same again: nothing to tell
    tty_kitty_keyboard_want (2 | 8 | 16);
    ck_assert (nothing_written ());
    disable_kitty_keyboard ();
    ck_assert (was_written ("\033[<u"));
    forget_written ();
    // off already
    disable_kitty_keyboard ();
    ck_assert (nothing_written ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* answers that tell nothing: a mode state without its 'y', an unknown private sequence, another
   CSI; only DA1 counts. A terminal that knows neither keeps the keyboard as it was */
START_TEST (test_probe_neither)
{
    answer ("\033[?9001;1$z"
            "\033[?7x"
            "\033[5n"
            "\033[?62c");
    tty_probe_terminal ();
    ck_assert (!tty_has_kitty_keyboard ());
    ck_assert (!tty_has_win32_input ());
    forget_written ();
    enable_kitty_keyboard ();
    ck_assert (nothing_written ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* in tmux, or with both turned off, nothing is asked; with one turned off, only the other */
START_TEST (test_probe_not_asked)
{
    setenv ("TERM", "tmux-256color", 1);
    tty_probe_terminal ();
    ck_assert (nothing_written ());

    setenv ("TERM", "xterm", 1);
    setenv ("BLUERIG_KITTY_KEYBOARD", "0", 1);
    setenv ("BLUERIG_WIN32_INPUT", "0", 1);
    tty_probe_terminal ();
    ck_assert (nothing_written ());

    setenv ("BLUERIG_WIN32_INPUT", "1", 1);
    answer ("\033[?62c");
    tty_probe_terminal ();
    ck_assert (was_written ("\033[?9001$p\033[c"));
    ck_assert (strstr (written->str, "\033[?u") == NULL);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a terminal that answers nothing: given up after a second */
START_TEST (test_probe_silent)
{
    const gint64 start = g_get_monotonic_time ();

    tty_probe_terminal ();
    ck_assert (!tty_has_kitty_keyboard ());
    ck_assert_int_ge (g_get_monotonic_time () - start, G_USEC_PER_SEC / 2);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the mouse of xterm turned on and off, by its two kinds of tracking; once is enough */
START_TEST (test_mouse_modes)
{
    ck_assert_int_eq (use_mouse_p, MOUSE_XTERM_BUTTON_EVENT_TRACKING);
    init_mouse ();
    ck_assert (was_written ("\033[?1001s\033[?1002;1006h"));
    forget_written ();
    enable_mouse ();
    ck_assert (nothing_written ());
    disable_mouse ();
    ck_assert (was_written ("\033[?1006;1002l\033[?1001r"));
    forget_written ();
    disable_mouse ();
    ck_assert (nothing_written ());

    use_mouse_p = MOUSE_XTERM_NORMAL_TRACKING;
    enable_mouse ();
    ck_assert (was_written ("\033[?1001s\033[?1000;1006h"));
    disable_mouse ();
    ck_assert (was_written ("\033[?1006;1000l\033[?1001r"));

    // a click read from the terminal, the pointer of the last one shown
    enable_mouse ();
    answer ("\033[<0;3;4M");
    {
        Gpm_Event ev = { 0 };

        ev.x = 1;
        ev.y = 1;
        ck_assert_int_eq (tty_get_event (&ev, FALSE, TRUE), EV_MOUSE);
        ck_assert_int_eq (ev.x, 3);
        ck_assert_int_eq (ev.y, 4);
    }
    disable_mouse ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keypad of the application and the numeric one */
START_TEST (test_keypad_modes)
{
    application_keypad_mode ();
    ck_assert (was_written ("\033="));
    numeric_keypad_mode ();
    ck_assert (was_written ("\033>"));
    enable_bracketed_paste ();
    ck_assert (was_written ("\033[?2004h"));
    disable_bracketed_paste ();
    ck_assert (was_written ("\033[?2004l"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the character at @row, @col of what was drawn */
static SLwchar_Type
drawn (int row, int col)
{
    SLsmg_Char_Type cell;

    SLsmg_gotorc (row, col);
    ck_assert_int_ge (SLsmg_char_at (&cell), 0);
    return cell.wchars[0];
}

/* --------------------------------------------------------------------------------------------- */

/* lines of a character cut at the edges, and none outside; lines of the frame; characters any
   and unprintable */
START_TEST (test_draw_lines)
{
    tty_draw_hline (2, -3, 'h', 5);
    ck_assert_int_eq (drawn (2, 0), 'h');
    ck_assert_int_eq (drawn (2, 1), 'h');
    ck_assert_int_ne (drawn (2, 2), 'h');
    tty_draw_hline (3, -5, 'h', 5);
    ck_assert_int_ne (drawn (3, 0), 'h');
    tty_draw_hline (-1, 0, 'h', 5);
    tty_draw_hline (LINES, 0, 'h', 5);

    tty_draw_vline (-2, 4, 'v', 4);
    ck_assert_int_eq (drawn (0, 4), 'v');
    ck_assert_int_eq (drawn (1, 4), 'v');
    ck_assert_int_ne (drawn (2, 4), 'v');
    tty_draw_vline (-4, 5, 'v', 4);
    ck_assert_int_ne (drawn (0, 5), 'v');
    tty_draw_vline (0, -1, 'v', 4);
    tty_draw_vline (0, COLS, 'v', 4);

    tty_draw_hline (5, 0, MC_ACS_HLINE, 3);
    tty_draw_vline (6, 0, MC_ACS_VLINE, 3);
    tty_draw_vline (6, 2, 0x2502, 3);
    tty_draw_box (10, 10, 4, 6, TRUE);
    tty_draw_box (10, 20, 4, 6, FALSE);
    // a box too small to be one
    tty_draw_box (10, 30, 1, 1, TRUE);

    SLsmg_gotorc (15, 0);
    tty_print_anychar (0x4E2D);
    tty_print_anychar (0x01);
    ck_assert_int_eq (drawn (15, 0), 0x4E2D);
    ck_assert_int_eq (drawn (15, 2), '.');

    // the characters of the frame without UTF-8: the ones of the terminal
    mc_global.utf8_display = FALSE;
    SLsmg_gotorc (16, 0);
    tty_print_char (MC_ACS_HLINE);
    tty_print_char (MC_ACS_VLINE);
    tty_print_char (MC_ACS_ULCORNER);
    tty_print_char (MC_ACS_URCORNER);
    tty_print_char (MC_ACS_LLCORNER);
    tty_print_char (MC_ACS_LRCORNER);
    tty_print_char (MC_ACS_LTEE);
    tty_print_char (MC_ACS_RTEE);
    tty_print_char (MC_ACS_TTEE);
    tty_print_char (MC_ACS_BTEE);
    tty_print_char (MC_ACS_PLUS);
    tty_print_char ('z');
    ck_assert_int_eq (drawn (16, 11), 'z');
    mc_global.utf8_display = TRUE;

    tty_touch_screen ();
    tty_touch_area (0, 0, 5, 5);
    tty_refresh ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

static int painted = 0;

/* a painter that refreshes again: not run again from inside */
static void
painter (void *data)
{
    (void) data;
    painted++;
    tty_refresh ();
}

/* --------------------------------------------------------------------------------------------- */

/* the painters run after a refresh, each once; removed, they do not */
START_TEST (test_painters)
{
    tty_painter_add (painter, &painted);
    tty_refresh ();
    ck_assert_int_eq (painted, 1);
    tty_painter_remove (painter, NULL);
    tty_painter_remove (painter, &painted);
    tty_refresh ();
    ck_assert_int_eq (painted, 1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the size of the terminal given to another one; the signal of a new size, once for many; Ctrl-C
   caught when it is wanted */
START_TEST (test_size_and_signals)
{
    int other_master, other_slave;
    struct winsize size = { 0 };

    ck_assert_int_eq (openpty (&other_master, &other_slave, NULL, NULL, NULL), 0);
    ck_assert_int_eq (tty_resize (other_slave), 0);
    ck_assert_int_eq (ioctl (other_slave, TIOCGWINSZ, &size), 0);
    ck_assert_int_eq (size.ws_row, 24);
    ck_assert_int_eq (size.ws_col, 80);
    close (other_slave);
    close (other_master);
    ck_assert_int_eq (tty_resize (-1), -1);

    ck_assert (!tty_got_winch ());
    ck_assert (!tty_flush_winch ());
    raise (SIGWINCH);
    raise (SIGWINCH);
    ck_assert (tty_got_winch ());
    ck_assert (tty_flush_winch ());
    ck_assert (!tty_got_winch ());

    tty_enable_interrupt_key ();
    ck_assert (!tty_got_interrupt ());
    raise (SIGINT);
    ck_assert (tty_got_interrupt ());
    ck_assert (!tty_got_interrupt ());
    tty_disable_interrupt_key ();
    raise (SIGINT);
    ck_assert (!tty_got_interrupt ());

    tty_noecho ();
    (void) tty_baudrate ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the raw bytes, past what the terminal takes at once */
START_TEST (test_raw_write)
{
    char big[8192];

    memset (big, 'r', sizeof (big));
    tty_raw_write (big, sizeof (big));
    ck_assert (was_written ("rrrrrrrr"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* colors on for a terminal named in the list of the color terminals; 256 colors on a terminal of
   8 only when it has true colors, which COLORTERM tells */
START_TEST (test_colors)
{
    GError *error = NULL;

    SLtt_Use_Ansi_Colors = 0;
    mc_global.tty.color_terminal_string = (char *) " vt100, xterm,linux";
    tty_init_colors (FALSE, FALSE);
    ck_assert (tty_use_colors ());
    tty_colors_done ();

    unsetenv ("COLORTERM");
    ck_assert (!tty_use_256colors (&error));
    ck_assert_ptr_nonnull (error);
    g_clear_error (&error);
    ck_assert (!tty_use_truecolors (&error));
    ck_assert_ptr_nonnull (error);
    g_clear_error (&error);

    setenv ("COLORTERM", "truecolor", 1);
    ck_assert (tty_use_truecolors (&error));
    ck_assert (tty_use_256colors (&error));
    ck_assert_ptr_null (error);
    setenv ("COLORTERM", "24bit", 1);
    ck_assert (tty_use_truecolors (NULL));
    unsetenv ("COLORTERM");
    mc_global.tty.color_terminal_string = (char *) "";
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);

    tcase_add_test (tc_core, test_probe_both);
    tcase_add_test (tc_core, test_probe_kitty);
    tcase_add_test (tc_core, test_probe_neither);
    tcase_add_test (tc_core, test_probe_not_asked);
    tcase_add_test (tc_core, test_probe_silent);
    tcase_add_test (tc_core, test_mouse_modes);
    tcase_add_test (tc_core, test_keypad_modes);
    tcase_add_test (tc_core, test_draw_lines);
    tcase_add_test (tc_core, test_painters);
    tcase_add_test (tc_core, test_size_and_signals);
    tcase_add_test (tc_core, test_raw_write);
    tcase_add_test (tc_core, test_colors);

    return mctest_run_all (tc_core);
}

/* --------------------------------------------------------------------------------------------- */
