# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
import http.server, os, sys
D=sys.argv[1]
class H(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        n=int(self.headers['Content-Length']); data=self.rfile.read(n)
        name=os.path.basename(self.path) or 'up.bin'
        open(os.path.join(D,name),'wb').write(data)
        self.send_response(200); self.end_headers(); self.wfile.write(b'ok\n')
    def log_message(self,*a): pass
http.server.HTTPServer(('0.0.0.0',8766),H).serve_forever()
