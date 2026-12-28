import { mkstemp, popen } from 'fs';

return {
    connect: function() {
        if (!ctx.authsession || ctx.authuser != 'root') {
            http.status(403, 'Forbidden');
            return;
        }

        // The embedded uhttpd handler receives the request in LuCI, outside the process environment.
        let request = mkstemp();
        if (!request) {
            http.status(503, 'Service Unavailable');
            return;
        }
        request.write(sprintf('%J', {
            sid: ctx.authsession,
            host: http.getenv('HTTP_HOST'),
            secure: http.getenv('HTTPS') == 'on',
            addr: http.getenv('SERVER_ADDR'),
            peer: http.getenv('REMOTE_ADDR')
        }));
        request.seek(0);
        let child = popen(sprintf('/usr/bin/python3 -I /usr/libexec/e5-remote.pyz < /proc/self/fd/%d',
                                  request.fileno()), 'r');
        let result = child?.read('line');
        request.close();
        if (!child || child.close() != 0 || !result) {
            http.status(503, 'Service Unavailable');
            return;
        }
        http.header('Cache-Control', 'no-store');
        http.prepare_content('application/json');
        http.write(result);
    }
};
