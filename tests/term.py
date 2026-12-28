"""term.py - runs dcboard in a pseudo terminal and keeps what is on its screen."""
import fcntl, os, pty, re, select, signal, struct, subprocess, termios, time, unicodedata

NAMES = {"Up": "\x1b[A", "Down": "\x1b[B", "Right": "\x1b[C", "Left": "\x1b[D", "Enter": "\r", "Esc": "\x1b",
         "Space": " ", "BS": "\x7f", "S-Right": "\x1b[1;2C", "S-Left": "\x1b[1;2D", "S-Up": "\x1b[1;2A",
         "S-Down": "\x1b[1;2B", "C-r": "\x12", "C-u": "\x15", "Tab": "\t", "PgDn": "\x1b[6~", "PgUp": "\x1b[5~",
         "Home": "\x1b[H", "End": "\x1b[F"}
SEQ = re.compile(r"\x1b\[([?<>]?)([0-9;]*)([A-Za-z])")


class Term:
    def __init__(self, argv, env, w=100, h=30):
        self.w, self.h, self.x, self.y, self.sgr, self.rest = w, h, 0, 0, "0", b""
        self.wipe()
        self.modes = set()
        master, slave = pty.openpty()
        self.fd = master
        self.size(w, h)
        self.keep = slave  # so that the settings can be read after the program has ended
        self.before = termios.tcgetattr(slave)
        self.p = subprocess.Popen(argv, stdin=slave, stdout=slave, stderr=slave, env=env,
                                  preexec_fn=lambda: (os.setsid(), fcntl.ioctl(0, termios.TIOCSCTTY, 0)))
        self.wait()

    def size(self, w, h):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", h, w, 0, 0))

    def resize(self, w, h):
        self.w, self.h = w, h
        self.wipe()
        self.size(w, h)
        self.wait()

    def wipe(self):
        self.cell = [[(" ", "0")] * self.w for _ in range(self.h)]

    def wait(self, quiet=0.03, limit=10, must=True):
        """Until something came and then nothing more, or the program ended."""
        end, got = time.time() + limit, False
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], quiet)
            if r:
                try:
                    data = os.read(self.fd, 65536)
                except OSError:
                    return
                self.feed(data)
                got = True
            elif got or self.p.poll() is not None:
                return
        if must:
            raise SystemExit("FAILED: nothing came from the program\n" + self.text())

    def feed(self, data):
        s = (self.rest + data).decode("utf-8", "surrogateescape")
        self.rest = b""
        i = 0
        while i < len(s):
            if s[i] == "\x1b":
                m = SEQ.match(s, i)
                if not m:
                    self.rest = s[i:].encode("utf-8", "surrogateescape")
                    return
                self.escape(*m.groups())
                i = m.end()
                continue
            c = s[i]
            i += 1
            if 0xDC80 <= ord(c) <= 0xDCFF:  # a character that was cut
                self.rest = s[i - 1:].encode("utf-8", "surrogateescape")
                return
            if c == "\n":
                self.y = min(self.y + 1, self.h - 1)
            elif c == "\r":
                self.x = 0
            elif c >= " " and self.y < self.h and self.x < self.w:
                if unicodedata.combining(c):
                    if self.x:
                        t = self.cell[self.y][self.x - 1]
                        self.cell[self.y][self.x - 1] = (t[0] + c, t[1])
                    continue
                self.cell[self.y][self.x] = (c, self.sgr)
                self.x += 1
                if unicodedata.east_asian_width(c) in "WF" and self.x < self.w:
                    self.cell[self.y][self.x] = ("", self.sgr)
                    self.x += 1

    def escape(self, mark, par, end):
        if end == "H":
            v = [int(p or 1) for p in (par or "1;1").split(";")]
            self.y, self.x = v[0] - 1, v[1] - 1
        elif end == "J":
            self.wipe()
        elif end == "m":
            self.sgr = par or "0"
        elif mark and end in "hl":
            (self.modes.add if end == "h" else self.modes.discard)(par)

    def text(self):
        return "\n".join("".join(c[0] for c in row).rstrip() for row in self.cell)

    def key(self, *keys):
        """Names of NAMES, or text that is typed at once."""
        for k in keys:
            if self.p.poll() is not None:
                return self.text()
            if not k:
                continue
            os.write(self.fd, NAMES.get(k, k).encode())
            self.wait(0.09 if k == "Esc" else 0.03)
        return self.text()

    def find(self, what):
        for y, row in enumerate(self.text().split("\n")):
            if what in row:
                return row.index(what), y
        raise SystemExit(f"FAILED: {what} is not on the screen\n" + self.text())

    def mouse(self, button, x, y, up=False):
        return self.key(f"\x1b[<{button};{x + 1};{y + 1}{'m' if up else 'M'}")

    def click(self, what, times=1):
        x, y = self.find(what)
        for _ in range(times):
            os.write(self.fd, f"\x1b[<0;{x + 1};{y + 1}M\x1b[<0;{x + 1};{y + 1}m".encode())
        self.wait()
        return self.text()

    def drag(self, what, x, y):
        a, b = self.find(what)
        self.mouse(0, a, b)
        self.mouse(32, (a + x) // 2, (b + y) // 2)
        self.mouse(32, x, y)
        s = self.text()
        self.mouse(0, x, y, up=True)
        return s

    def until(self, what, limit=5):
        """Something that comes by itself."""
        end = time.time() + limit
        while what not in self.text() and time.time() < end:
            self.wait(limit=0.2, must=False)
        return self.text()

    def redrawn(self):
        """The screen when all of it is sent again."""
        self.wipe()
        self.p.send_signal(signal.SIGCONT)
        self.wait()
        return self.cell

    def end(self):
        try:
            return self.p.wait(10)
        except subprocess.TimeoutExpired:
            self.p.kill()
            return "it did not end"

    def close(self):
        if self.p.poll() is None:
            self.p.kill()
            self.p.wait()
        os.close(self.fd)
        os.close(self.keep)
