#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 csulaguy
"""tn755.py - run shell commands on the ThinkPad 755CX over telnet.

  tn755.py [--host H] [--user root] [--timeout S] 'command' ['command' ...]

Logs in as root, runs each command, prints its output and exit
status. Refuses every telnet option, so the session is a plain NVT.
"""
import argparse, os, re, socket, sys, time

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240


class Tn:
    def __init__(self, host, port=23, timeout=30):
        self.s = socket.create_connection((host, port), timeout=10)
        self.buf = b""
        self.timeout = timeout

    def _filter(self, data):
        out = bytearray()
        i = 0
        while i < len(data):
            b = data[i]
            if b != IAC:
                out.append(b); i += 1; continue
            if i + 1 >= len(data):
                break
            cmd = data[i + 1]
            if cmd in (DO, DONT, WILL, WONT) and i + 2 < len(data):
                opt = data[i + 2]
                if cmd == DO:
                    self.s.sendall(bytes([IAC, WONT, opt]))
                elif cmd == WILL:
                    self.s.sendall(bytes([IAC, DONT, opt]))
                i += 3
            elif cmd == SB:
                j = data.find(bytes([IAC, SE]), i)
                i = len(data) if j < 0 else j + 2
            elif cmd == IAC:
                out.append(IAC); i += 2
            else:
                i += 2
        return bytes(out)

    def read_until(self, pats, timeout=None):
        end = time.time() + (timeout or self.timeout)
        while True:
            txt = self.buf.decode("latin-1")
            for p in pats:
                m = re.search(p, txt)
                if m:
                    self.buf = self.buf[len(txt[:m.end()].encode("latin-1")):]
                    return p, txt[:m.end()]
            left = end - time.time()
            if left <= 0:
                raise TimeoutError("timeout; got so far:\n" + txt)
            self.s.settimeout(left)
            try:
                d = self.s.recv(4096)
            except socket.timeout:
                continue
            if not d:
                raise EOFError("connection closed; got:\n" + txt)
            self.buf += self._filter(d)

    def send(self, line):
        self.s.sendall(line.encode("latin-1") + b"\r\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default=os.environ.get("TP755_HOST", "tp755cx"))
    ap.add_argument("--user", default="root")
    ap.add_argument("--timeout", type=float, default=120)
    ap.add_argument("cmds", nargs="+")
    a = ap.parse_args()

    t = Tn(a.host, timeout=a.timeout)
    t.read_until([r"login: ?$"], 20)
    time.sleep(1.0)                      # let option negotiation settle
    t.send(a.user)
    pats = [r"[Pp]assword: ?$", r"[#$] ?$", r"[Ll]ogin incorrect"]
    for tries in range(6):
        try:
            p, txt = t.read_until(pats, 8)
            break
        except TimeoutError:
            t.s.sendall(b"\r\n")       # Enter got lost: send it again
    else:
        sys.exit("no response after username")
    if p.startswith("[Pp]"):
        t.send("")
        p, txt = t.read_until([r"[#$] ?$", r"[Ll]ogin incorrect"], 90)
    if "incorrect" in p:
        sys.exit("login refused:\n" + txt)
    # predictable prompt, no echo of control chars
    t.send("PS1='__P__ '; export TERM=dumb; stty -echo 2>/dev/null")
    t.read_until([r"__P__ $"], 20)
    rc = 0
    for c in a.cmds:
        t.send(c + "; echo \"__RC=$?__\"")
        _, out = t.read_until([r"__RC=(\d+)__\r?\n(.|\n)*?__P__ $"], a.timeout)
        m = re.search(r"__RC=(\d+)__", out)
        body = out[:m.start()].replace("\r", "")
        sys.stdout.write(body)
        rc = int(m.group(1))
        sys.stdout.write("[exit %d]\n" % rc)
        sys.stdout.flush()
    t.send("exit")
    sys.exit(rc)


if __name__ == "__main__":
    main()
