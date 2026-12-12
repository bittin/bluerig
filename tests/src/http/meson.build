# The checks of a request and the thread of libcurl, against a server of the test on 127.0.0.1;
# without libcurl only the checks run
test('http_worker', executable('http_worker', 'http_worker.c', 'test-server.c',
                               '../../../lib/glibcompat.c',
                               '../../../src/plugins/http/http-body.c',
                               '../../../src/plugins/http/http-curl.c',
                               '../../../src/plugins/http/http-redirect.c',
                               '../../../src/plugins/http/http-request.c',
                               '../../../src/plugins/http/http-worker.c',
                               dependencies: [glib_dep, screen_deps, dependency('gio-2.0'),
                                             dependency('threads')]),
     suite: 'src/http')
# the plugin loads only when the program gives it every function it calls
if module_symbols_sh.found()
  test('module_symbols_http', module_symbols_sh, args: [bluerig, http_module], suite: 'src/http')
endif
# the service as a script calls it: sessions, results, signals, the room for requests
test('http_service', executable('http_service', 'http_service.c', 'test-server.c',
                                '../../../lib/glibcompat.c',
                                '../../../src/plugins/http/http-body.c',
                                '../../../src/plugins/http/http-curl.c',
                                '../../../src/plugins/http/http-file.c',
                                '../../../src/plugins/http/http-plugin.c',
                                '../../../src/plugins/http/http-redirect.c',
                                '../../../src/plugins/http/http-request.c',
                                '../../../src/plugins/http/http-worker.c',
                                dependencies: [glib_dep, screen_deps, dependency('gio-2.0'),
                                              dependency('threads')]),
     suite: 'src/http')
