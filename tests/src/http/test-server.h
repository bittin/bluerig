/** \file test-server.h
 *  \brief Header: a server of HTTP for the tests of the http plugin, on 127.0.0.1
 *
 *  Its paths:
 *    /ok                    200 "hello"
 *    /missing               404
 *    /echo                  200, the request as it came
 *    /big                   200, 2000 bytes
 *    /large                 200, 1 MiB, byte i being i % 251
 *    /slow                  200 after the server ends, or 20 s
 *    /gzip                  200, Content-Encoding: gzip of 200000 zeros
 *    /nul                   200, a header with a zero and an ESC in its value
 *    /trailers              200 chunked, a trailer X-Trailer after the body
 *    /redirect/CODE?to=URL  CODE, Location: URL (as it is)
 *    /hop/N                 302 to /hop/N-1; /hop/0 is 200 "end"
 *    /slowhop/N             as /hop, each after 300 ms
 *    /loop                  302 to /loop
 *    /setcookie             200, Set-Cookie: sid=abc
 */

#ifndef TESTS_HTTP_TEST_SERVER_H
#define TESTS_HTTP_TEST_SERVER_H

#include <glib.h>

typedef struct
{
    int fd;
    int port;
    gint hits;  // atomic: the requests it has had
} test_server_t;

test_server_t *test_server_start (void);
/* The waiting answers go, and no other comes */
void test_server_stop_all (void);

/* A port nobody listens on */
int test_closed_port (void);

#endif
