#!/usr/bin/env python3
"""ui.py BIN keys|times|look|today|first|random SEED|crash 0-2 - the screen. dcboard runs in a pseudo terminal."""
import glob, os, random, shutil, subprocess, sys, tempfile, termios, time
sys.path.insert(0, os.path.dirname(__file__))
from term import Term

BIN, MODE = os.path.realpath(sys.argv[1]), sys.argv[2]
T = tempfile.mkdtemp()
D = T + "/b"
ENV = {k: v for k, v in os.environ.items() if k in ("PATH", "ASAN_OPTIONS")}
ENV.update(HOME=T + "/home", LC_ALL="C.UTF-8", TERM="xterm-256color", DCBOARD_DIR=D, TZ="EET-2EEST,M3.5.0/3,M10.5.0/4",
           EDITOR="true")
T0 = 1766480400  # Tue 23.12.2025 11:00
ENV["DCB_SENSE"] = T + "/sense"


def at(secs, key=None, awake=None, boot="b1", btime=-1000):
    """The time of day, the last key, and how long the machine has been awake, all from T0."""
    with open(T + "/new", "w") as f:
        f.write(f"{T0 + secs} {5000 + (secs if awake is None else awake)} {T0 + (secs if key is None else key)} "
                f"{T0 + btime} {boot}\n")
    os.rename(T + "/new", T + "/sense")


at(0)
n = bad = 0


def ok(what, yes, more=""):
    global n, bad
    n += 1
    if not yes:
        bad += 1
        print("FAILED:", what)
        if more != "":
            print("    " + str(more).replace("\n", "\n    "))
    return yes


def has(what, want, text):
    return ok(what, want in text, f"wanted: {want}\n{text}")


def sh(*a, **env):
    p = subprocess.run([BIN, *a], env={**ENV, **env}, capture_output=True, text=True)
    return p.stdout + p.stderr


def times():
    return sh("report", "--year", "--csv")


def make():
    at(0)
    shutil.rmtree(D, ignore_errors=True)
    shutil.rmtree(T + "/home", ignore_errors=True)
    os.makedirs(D)
    os.makedirs(T + "/home/.config/dcboard")
    with open(T + "/home/.config/dcboard/config", "w") as g:
        g.write("auto_clock = yes\n")  # a move and the clock in one step
    sh("project", "AB", "Things")
    for i in range(1, 5):
        sh("add", f"task {i}", "-p", "AB")
    with open(D + "/projects/AB/AB-1.md", "a") as f:
        f.write("\n## Notes\n\n- [ ] first\n- [x] second\n")


def files():
    r = {}
    for p in glob.glob(D + "/projects/*/*.md"):
        with open(p, "rb") as f:
            r[os.path.basename(p)] = f.read()
    return r


def f(i):
    return files()[f"AB-{i}.md"].decode()


def by_hand():
    """Without the setting a move does not start the clock, but it stops it."""
    make()
    os.remove(T + "/home/.config/dcboard/config")
    t = Term([BIN, "AB"], ENV)
    s = t.key("L")
    ok("a move alone", "AB-1 → In progress" in s and "●" not in s, s)
    ok("no clock", sh("status") == "" and "status: doing" in f(1), sh("status"))
    has("Space starts it", "● AB-1 0:00", t.key("Space").split("\n")[0])
    t.key("L")
    ok("it stops when the card leaves", sh("status") == "" and "status: review" in f(1), sh("status"))
    t.key("u")
    has("undo: it runs again", "AB-1 0:00", sh("status"))
    t.key("q")
    t.close()


def keys():
    by_hand()
    make()
    start = files()
    t = Term([BIN, "AB"], ENV)
    s = t.text()
    has("the columns", "Backlog 4", s)
    has("a checklist", "1/2", s)
    ok("the terminal is taken", "1049" in t.modes and "25" not in t.modes, t.modes)

    has("a card to the right", "AB-1 → In progress   ● AB-1", t.key("L"))
    ok("in the file", "status: doing" in f(1), f(1))
    has("the clock", "● AB-1 0:00", t.text().split("\n")[0])
    has("undo", "Undone: AB-1 → In progress", t.key("u"))
    ok("the same bytes", files() == start)
    ok("no clock after undo", sh("status") == "", sh("status"))
    has("redo", "Redone", t.key("C-r"))
    has("the clock again", "AB-1 0:00", sh("status"))
    has("the clock stops", "The clock of AB-1 stopped", t.key("Space"))
    ok("it did", sh("status") == "")
    t.key("u")
    has("undo of a stop: it runs again", "AB-1 0:00", sh("status"))
    t.key("u")
    has("nothing more", "nothing to undo", t.key("u"))
    ok("the same bytes again", files() == start)

    order = lambda: [c for c in t.text().split() if c.startswith(("AB-", "▌AB-"))]
    t.key("J")
    ok("down", order()[:2] == ["AB-2", "▌AB-1"], order())
    t.key("S-Down", "S-Down", "S-Down")
    ok("to the last", order()[-1] == "▌AB-1", order())
    t.key("K", "S-Up", "K")
    ok("up again", order()[0] == "▌AB-1", order())
    has("nothing above", "Backlog", t.key("K"))

    t.key("p", "Home", "Enter")
    ok("priority", "priority: urgent" in f(1), f(1))
    t.key("d", "30.12.", "Enter")
    ok("due", "due: 2025-12-30" in f(1), f(1))
    has("a bad date can be put right", "nope is not a date", t.key("d", "C-u", "nope", "Enter"))
    t.key("C-u", "Enter")
    ok("no due date", "2025-12-30" not in f(1), f(1))
    t.key("g", "3h", "Enter", "#", "ui, bug", "Enter")
    ok("estimate and tags", "estimate: 3h" in f(1) and "tags: [ui, bug]" in f(1), f(1))
    has("a tag that breaks the file", "cannot be a tag", t.key("#", "C-u", "a:b]", "Enter"))
    t.key("Esc")
    has("time afterwards", "1:15 to AB-1", t.key("a", "9:00-10:15 a note", "Enter"))
    has("in the report", "1:15", sh("show", "AB-1"))
    has("twice", "recorded already", t.key("a", "9:30-10:00", "Enter"))

    has("the task", "Notes", t.key("Enter"))
    has("its time", "a note", t.text())
    t.key(*["Down"] * 6, "Enter")
    ok("ticked", "- [x] first" in f(1), f(1))
    t.key("Down", "Enter")
    ok("cleared", "- [ ] second" in f(1), f(1))
    t.key("Home", "Enter", "C-u", 'Ä "new": title', "Enter")
    has("a title that needs quotes", 'Ä "new": title', sh("list"))
    t.key("Esc")

    has("a new one", "AB-5 is new", t.key("n", "ålesund 日本", "Enter"))
    has("it is here", "ålesund 日本", t.text())
    has("to the trash", "AB-5 to the trash", t.key("x"))
    ok("it is in the trash", os.path.exists(D + "/projects/AB/trash/AB-5.md") and "AB-5.md" not in files())
    has("back", "AB-5", t.key("u"))
    ok("it is back", "AB-5.md" in files())
    t.key("u")
    ok("undo of a new one", "AB-5.md" not in files())
    has("a new one after that has another number", "AB-6 is new", t.key("n", "six", "Enter"))

    # somebody else
    t.key("p", "Home", "Enter")
    with open(D + "/projects/AB/AB-6.md", "a") as g:
        g.write("theirs\n")
    has("not over the work of others", "AB-6 has been changed since", t.key("u"))
    ok("theirs is there", "theirs" in f(6) and "urgent" in f(6), f(6))
    sh("add", "from the shell", "-p", "AB")
    has("read again", "from the", t.key("r"))
    os.remove(D + "/projects/AB/AB-6.md")
    has("gone meanwhile", "AB-6 is not there any more", t.key("L"))

    # the editor
    ed = T + "/ed"
    with open(ed, "w") as g:
        g.write('#!/bin/sh\necho "edited" >>"$1"\n')
    os.chmod(ed, 0o755)
    t.key("q")
    ok("it ends", t.end() == 0)
    ok("the terminal is as it was", termios.tcgetattr(t.keep) == t.before and "1049" not in t.modes, t.modes)
    t.close()
    t = Term([BIN, "AB-2"], {**ENV, "EDITOR": ed})
    has("a task from the command line", "Title      task 2", t.text())
    t.key("e")
    t.wait(0.3, 0.5, must=False)
    has("the editor", "AB-2: text", t.text())
    has("its text", "edited", t.text())
    t.key("u")
    ok("undo of the text", "edited" not in f(2))
    t.key("Esc")
    has("too small", "needs 60 x 16", (t.resize(50, 10), t.text())[1])
    t.resize(62, 16)
    has("a narrow one", "Backlog", t.text())
    t.key("t", "Down", "Down", "Enter")
    conf = "".join(open(p).read() for p in glob.glob(T + "/home/.config/*/*") if os.path.isfile(p))
    has("the theme is saved", "midnight", conf)
    t.p.terminate()
    ok("SIGTERM", t.end() == 0)
    ok("the terminal after it", termios.tcgetattr(t.keep) == t.before)
    t.close()
    ok("an unknown name", "there is no command" in sh("nothing"), sh("nothing"))
    p = subprocess.run([BIN, "AB"], env=ENV, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    ok("a project without a terminal", "Backlog" in p.stdout and "\x1b[?1049h" not in p.stdout, p.stdout + p.stderr)
    has("check", "", sh("check"))


def views():
    make()
    sh("log", "AB-1", "mon", "9:00-10:10")
    sh("log", "AB-2", "mon", "10:30-11:00", "a note")
    sh("log", "AB-1", "today", "8:00-8:45")
    sh("log", "AB-3", "1.12.", "8-10")
    start = times()
    t = Term([BIN, "AB"], ENV)
    s = t.key("3")
    has("the week", "Week 52, 22–28 December 2025", s)
    has("its total", "2:25", s.split("\n")[2])
    row = next(x for x in s.split("\n") if "AB-1" in x)
    ok("a row", row.split()[-3:-1] == ["0:45", "1:55"] or row.split()[-4:-1] == ["1:10", "0:45", "1:55"], row)
    has("the week before", "15–21 December", t.key("["))
    has("no time there", "No time in this week", t.text())
    t.key("]", "Home")
    has("the day", "Mon 22 December 2025", t.key("Left", "Enter"))
    ok("its entries", "09:00-10:10" in t.text() and "a note" in t.text() and "08:00-08:45" not in t.text(), t.text())
    t.key("Home", "Enter", "C-u", "mon 9:00-9:50 shorter", "Enter")
    has("changed", "0:50", t.text().split("\n")[4])
    has("in the log", "AB-1,\"task 1\"", times())
    has("the note", "shorter", times())
    has("it cannot be in the future", "has not been yet", t.key("Enter", "C-u", "9:00-15:00", "Enter"))
    t.key("Esc")
    has("over another", "recorded already", t.key("Enter", "C-u", "mon 9:00-10:40", "Enter"))
    has("to another task", "The entry is of AB-4", t.key("o", "ab-4", "Enter"))
    has("by a word", "The entry is of AB-3", t.key("o", "task 3", "Enter"))
    has("which one", "Which task?", t.key("o", "task", "Enter"))
    t.key("Esc")
    has("dropped", "was dropped", t.key("x"))
    ok("it is gone", "10:40" not in t.text(), t.text())
    has("added on that day", "0:30 to AB-2", t.key("a", "13-13:30 more", "Enter"))
    has("it is seen", "13:00-13:30", t.text())
    for _ in range(9):
        t.key("u")
    ok("undo of all", times() == start, times())
    has("back to the week", "Week 52", t.key("Esc"))
    t.key("Esc")

    s = t.key("4")
    has("the report", "by task", s)
    has("a bar", "━", s)
    has("by day", "by day", t.key("b", "b"))
    has("a day opens", "Mon 22 December", t.key("Home", "Enter"))
    has("the month", "1–31 December 2025", t.key("4", "w"))
    has("its total", "4:25", t.text().split("\n")[2])
    has("the month before", "1–30 November 2025", t.key("["))
    has("the year", "1 January – 31 December 2025", t.key("w"))
    has("two dates", "1–7 December 2025", t.key("f", "1.12. 7.12.", "Enter"))
    has("their time", "2:00", t.text().split("\n")[2])
    has("a bad date", "that is not a day", t.key("f", "nope", "Enter"))
    t.key("Esc", "w", "b", "b", "b")
    has("a task opens", "Title", t.key("Home", "Enter"))
    t.key(*["Down"] * 8)
    has("which has entries", "09:00-10:10", t.text())
    t.key("x")
    has("an entry of the task is dropped, not the task", "was dropped", t.text())
    ok("the task is there", "AB-1.md" in files())
    t.key("u")
    ok("undone", times() == start, times())
    for w, h in ((60, 16), (75, 20), (140, 50)):
        t.resize(w, h)
        for k in "1234":
            s = t.key(k)
            ok(f"{w}x{h}, view {k}", "AB-1" in s and all(len(x) <= w for x in s.split("\n")), s)
        t.key("3", "Enter", "1")
    t.key("q")
    ok("it ends", t.end() == 0)
    t.close()


def today_view():
    make()
    sh("project", "HO", "Home")
    with open(D + "/projects/HO/project") as g:
        old = g.read()
    with open(D + "/projects/HO/project", "w") as g:
        g.write(old.replace("backlog doing review done", "idea making ready").replace("title.doing = In progress\n", "")
                .replace("clock = doing", "clock = making").replace("done = done", "done = ready"))
    t = Term([BIN, "AB"], ENV)
    has("nothing to do", "Nothing is due", t.key("5"))
    has("back to the board", "Backlog 4", t.key("Esc"))
    sh("add", "late one", "-p", "AB", "--due", "2025-12-20")                              # AB-5
    sh("add", "later one", "-p", "HO", "--due", "2025-12-01")                             # HO-1
    sh("add", "for today", "-p", "HO", "--due", "today")                                  # HO-2
    sh("add", "urgent today", "-p", "AB", "--due", "today", "--priority", "urgent")       # AB-6
    sh("add", "tomorrow", "-p", "AB", "--due", "tomorrow")                                # AB-7
    sh("add", "finished", "-p", "AB", "-c", "done", "--due", "2025-12-01")                # AB-8
    sh("add", "making it", "-p", "HO", "-c", "making")                                    # HO-3
    sh("log", "AB-5", "today", "8:00-8:45")
    sh("log", "AB-5", "yesterday", "8:00-9:00")
    sh("log", "AB-3", "today", "9:00-9:30")
    sh("start", "AB-4")
    t.key("r")
    s = t.key("5")
    rows_ = lambda: [x.lstrip("\u258c ").split()[0] for x in t.text().split("\n")[4:-1] if x.strip()]
    want = ["Late", "HO-1", "AB-5", "Due", "AB-6", "HO-2", "In", "AB-4", "HO-3", "Done", "AB-8"]
    ok("the parts and their order", rows_() == want, s)
    ok("the day and its time", "Tue 23 December 2025" in s and s.split("\n")[2].endswith("1:15"), s)
    has("of all projects", "All 2 projects", s.split("\n")[0])
    row = next(x for x in s.split("\n") if "AB-5" in x)
    ok("the time of today, and all of it", row.split()[-2:] == ["1:45", "0:45"], row)
    has("the first is chosen or the same as before", "\u258c", s)
    t.key("Home")
    has("a task of another project", "HO-1 \u2192 Making", t.key("L"))
    ok("by its own columns", "status: making" in files()["HO-1.md"].decode(), files()["HO-1.md"])
    has("it is still here", "\u258cHO-1", t.text())
    has("undo", "Undone", t.key("u"))
    has("a new date", "HO-1", t.key("d", "C-u", "+3d", "Enter"))
    ok("it is not of today any more", "HO-1" not in rows_() and rows_()[:2] == ["Late", "AB-5"], t.text())
    has("open", "Title      late one", t.key("Home", "Enter"))
    ok("and back", "Late" in t.key("Esc"), t.text())
    has("done with it", "AB-5 \u2192 Done", t.key("L", "L", "L"))
    ok("it is in the last part", rows_()[0] == "Due" and "AB-5" in rows_()[rows_().index("Done"):], t.text())
    t.key("Home")
    has("the end", "\u258cAB-8", t.key("End"))
    has("a click chooses", "\u258cAB-6", t.click("AB-6"))
    has("a double click opens", "Title      urgent today", t.click("AB-6", 2))
    t.key("Esc")
    has("a project opens the board", "Home", t.key("P", "End", "Up", "Enter").split("\n")[0])
    has("the tab", "Due today", t.click("5 Today"))
    has("the week after it is this week", "December 2025", t.key("3"))
    t.key("5")
    for w, h in ((60, 16), (75, 16), (84, 20), (137, 40)):
        t.resize(w, h)
        ok(f"in {w} x {h}", "Due today" in t.key("Home") and "5 Today" in t.text() and "\u258c" in t.text(), t.text())
        t.key("End")
        ok(f"in {w} x {h} the last one", "\u258cAB-8" in t.text() or "\u258cAB-5" in t.text(), t.text())
        ok(f"in {w} x {h} the same when all is sent again", t.cell == t.redrawn(), t.text())
    t.close()
    # after midnight
    at(86400)
    t = Term([BIN], ENV)
    s = t.key("5")
    ok("tomorrow", "Wed 24" in s and "AB-7" in s and "Done today" not in s and s.index("AB-6") < s.index("Due today"), s)
    t.close()


def first():
    """There is no board: a name is asked for."""
    at(0)
    home = T + "/home"
    env = {k: v for k, v in ENV.items() if k != "DCBOARD_DIR"}
    b = home + "/.local/share/dcboard"

    def fresh():
        shutil.rmtree(home, ignore_errors=True)
        shutil.rmtree(D, ignore_errors=True)
        os.makedirs(home)

    fresh()
    t = Term([BIN], env)
    has("it tells", "There are no boards yet", t.text())
    has("where", "Kept in ~/.local/share/dcboard", t.text())
    has("not without a name", "the name is empty", t.key("Enter"))
    has("a key from the name", "Its tasks will be GARDEN-1 GARDEN-2", t.key("The garden"))
    t.key("Esc")
    ok("Esc quits", t.end() == 0)
    ok("nothing is made", not os.path.exists(b), os.listdir(home))
    t.close()

    t = Term([BIN], env)
    t.key("The garden", "Enter")
    has("the short name", "Short name   GARDEN", t.text())
    has("back", "What is the name", t.key("Esc"))
    has("the name is there still", "Name         The garden", t.text())
    has("a bad key", "beginning with a letter", t.key("Enter", "C-u", "4x", "Enter"))
    has("one that is too long", "beginning with a letter", t.key("C-u", "abcdefghijk", "Enter"))
    ok("nothing is made yet", not os.path.exists(b), os.listdir(home))
    for w, h in ((60, 16), (40, 10), (100, 30)):
        t.resize(w, h)
        has(f"in {w} x {h}", "needs 60" if w < 60 else "Kept in", t.text())
    s = t.key("C-u", "plot", "Enter")
    ok("it is made and open", s.startswith(" PLOT  The garden") and "Backlog 0" in s, s)
    has("the basics are told", "PLOT is ready. The basics:", s)
    has("and where there is more", "help: all keys", s)
    t.resize(60, 16)
    ok("it fits in a small window", "is ready" in t.text() and "Enter close" in t.text(), t.text())
    t.resize(100, 30)
    s = t.key("x")
    ok("any key closes it and does nothing else", "The basics" not in s and "PLOT is new; n makes its first task" in s, s)
    has("a task", "PLOT-1 is new", t.key("n", "seeds", "Enter"))
    has("the clock", "PLOT-1 0:00", t.key("Space"))
    t.key("q")
    ok("it ends", t.end() == 0)
    t.close()
    t = Term([BIN], env)
    ok("the next start is the board", "PLOT-1" in t.text() and "The basics" not in t.text(), t.text())
    t.close()

    for how, want in (("n", "New in SHED, Backlog:"), ("?", "Everywhere"), ("m", "New task in this column"),
                      ("Esc", "SHED is new"), ("Enter", "SHED is new"), ("q", "SHED is new"),
                      ("click help: all", "Everywhere"), ("click make a task", "New in SHED"), ("click 4 Report", "SHED is new")):
        fresh()
        t = Term([BIN], env)
        t.key("Shed", "Enter", "Enter")
        s = t.click(how[6:]) if how.startswith("click ") else t.key(how)
        ok("the window: " + how, want in s and "The basics" not in s and t.p.poll() is None, s)
        t.close()

    for name, key in (("Kotity\u00f6t 2026", "KOTITYOT"), ("\u65e5\u672c", "TASK"), ("a b", "TASK"), ("3D prints", "PRINTS"),
                      ("Extraordinarily", "EXTRAORDIN"), ("C # 1 = 2", "TASK")):
        fresh()
        t = Term([BIN], env)
        s = t.key(name, "Enter", "Enter").split("\n")[0]
        ok("name " + name, s.startswith(f" {key}  {name}"), s)
        t.close()

    # a folder that was named: it is used if it is there
    fresh()
    p = subprocess.run(["script", "-qec", BIN, "/dev/null"], env=ENV, capture_output=True, text=True, stdin=subprocess.DEVNULL)
    ok("a named folder is not made", p.returncode == 3 and "No such file" in p.stdout and not os.path.exists(D), p)
    os.makedirs(D)
    t = Term([BIN], ENV)
    has("an empty one", "Kept in " + D[:20], t.text())
    has("gets a board", "HOME is new", t.key("home", "Enter", "Enter"))
    ok("there", os.path.exists(D + "/projects/HOME/project"))
    t.close()

    # it cannot be written
    fresh()
    with open(home + "/.local", "w"):
        pass
    t = Term([BIN], env)
    ok("a file in the way is told", "ot a directory" in t.text() or "ot a directory" in t.key("x y garden", "Enter", "Enter"), t.text())
    t.close()


def look():
    make()
    sh("add", "done long ago", "-p", "AB", "-c", "done")
    p = D + "/projects/AB/AB-5.md"
    with open(p) as g:
        old = g.read()
    with open(p, "w") as g:
        g.write(old.replace("done: 2025-12-23", "done: 2025-10-01"))
    ok("it is old", "done: 2025-10-01" in f(5), f(5))
    sh("add", "Ärsyttävä bugi", "-p", "AB", "--tag", "ui", "--priority", "urgent", "--due", "today", "--estimate", "2h")
    sh("project", "HO", "Home")
    sh("add", "a thing at home", "-p", "HO")
    start = files()
    t = Term([BIN, "AB"], ENV)
    lines = lambda: t.text().split("\n")
    shown = lambda: [x.lstrip("▌ ").split()[0] for x in lines()[4:-1] if x.lstrip("▌ ").startswith(("AB-", "HO-"))]

    # the list
    s = t.key("2")
    has("the list", "6 tasks by column", s)
    has("also what is done long ago", "done long ago", s)
    ok("in the order of the board, done last", shown() == ["AB-1", "AB-2", "AB-3", "AB-4", "AB-6", "AB-5"], shown())
    row = next(x for x in lines() if "AB-6" in x)
    ok("its columns", all(x in row for x in ("▲▲", "Backlog", "today", "0:00/2:00")), row)
    has("by due date", "by due date", t.key("o"))
    ok("what has a date is first", shown()[0] == "AB-6", shown())
    has("by priority", "by priority", t.key("o"))
    ok("urgent is first", shown()[0] == "AB-6", shown())
    sh("log", "AB-3", "mon", "9-11")
    t.key("o", "r")
    ok("by time", shown()[0] == "AB-3", shown())
    t.key("o")
    ok("by number", shown() == [f"AB-{i}" for i in range(1, 7)], shown())
    t.key("o", "Home", "Down")
    has("a card moves here too", "AB-2 → In progress", t.key("L"))
    ok("and it is still the chosen one", any("▌AB-2" in x for x in lines()), t.text())
    t.key("u")
    has("a task opens", "Title      task 2", t.key("Enter"))
    has("and closes to the list", "tasks by column", t.key("Esc"))
    has("Esc goes to the board", "Backlog 5", t.key("Esc"))
    ok("the same card", "▌AB-2" in t.text(), t.text())

    # finding
    has("while it is typed", "1 found", t.key("/", "ärsy"))
    ok("others are not seen", "AB-1" not in t.text() and "AB-6" in t.text(), t.text())
    has("no case, Enter keeps it", "/ÄRSY  1 found", t.key("C-u", "ÄRSY", "Enter"))
    has("in the list too", "1 task by", t.key("2"))
    has("Esc shows all", "6 tasks by", t.key("Esc"))
    has("in the text of a file", "1 found", t.key("/", "- [x] sec", "Enter"))
    ok("that is AB-1", shown() == ["AB-1"], shown())
    for q, want in (("#ui", ["AB-6"]), ("!high", ["AB-6"]), ("due:today", ["AB-6"]), ("@done", ["AB-5"]), ("-task -bugi", ["AB-5"]),
                    ("zz", []), ("!hi", [f"AB-{i}" for i in (1, 2, 3, 4, 6, 5)]), ("task 3", ["AB-3"])):
        t.key("/", "C-u", q, "Enter")
        ok(f"filter {q}", shown() == want, (shown(), t.text()))
    t.key("/", "C-u", "zz", "Enter")
    has("nothing is said so", "Nothing found", t.text())
    has("a new task is not hidden by it", "AB-7 is new", t.key("n", "fresh", "Enter"))
    has("it is there", "▌AB-7", t.text())
    t.key("u", "Esc")
    has("Esc while typing", "Backlog 5", t.key("1", "/", "zz", "Esc"))
    ok("shows all again", "found" not in t.text() and "AB-4" in t.text(), t.text())
    has("from the week it is the list", "1 task by", t.key("3", "/", "#ui", "Enter"))
    t.key("Esc", "Esc")

    # help and a new project
    has("help", "Everywhere", t.key("?"))
    has("its end", "dcboard check", t.key("End"))
    ok("keys do nothing there", "Everywhere" in t.key("x", "L", "Home") and files() == start, t.text())
    has("and back", "Backlog", t.key("Esc"))
    has("F1", "Everywhere", t.key("\x1bOP"))
    t.key("q")
    has("a bad project", "a project is 2-10", t.key("P", "End", "Enter", "x-y", "Enter"))
    has("a new project", "GARDEN is new", t.key("P", "End", "Enter", "garden The garden", "Enter"))
    has("it is open", "The garden", lines()[0])
    has("and works", "GARDEN-1 is new", t.key("n", "seeds", "Enter"))
    t.key("P", "Home", "Down", "Enter")
    has("the first again", "Things", lines()[0])

    # the mouse
    ok("it is on", "1002" in t.modes or "1002;1006" in " ".join(t.modes), t.modes)
    t.click("AB-3")
    has("a click chooses", "▌AB-3", t.text())
    has("a double click opens", "Title      task 3", t.click("AB-3", 2))
    has("a field", "Enter", t.click("Priority"))
    has("Esc of the last line", "Backlog", t.click("Esc back"))
    has("a tab", "tasks by", t.click("2 List"))
    has("a row", "▌AB-4", t.click("AB-4"))
    t.click("1 Board")
    has("the menu", "What to do", t.click("m menu"))
    t.key("End")
    has("a row of it", "Everywhere", t.click("?  F1"))
    t.key("Esc")
    t.click("m menu")
    ok("beside it", "What to do" not in t.mouse(0, 0, 25) and t.mouse(0, 0, 25, up=True), t.text())
    x, y = t.find("In progress")
    s = t.drag("AB-1", x, y + 5)
    has("it is told where", "AB-1 → In progress", s)
    ok("and drawn", "━━━" in "".join(s.split("\n")[3:]), s)
    ok("a card is dragged to a column", "status: doing" in f(1), f(1))
    has("the clock follows", "AB-1", sh("status"))
    t.key("u")
    ok("one undo", files() == {**start, **{k: v for k, v in files().items() if k not in start}}, f(1))
    x, y = t.find("AB-4")
    t.drag("AB-1", x, y + 1)
    order = lambda: [c.lstrip("▌") for c in t.text().split() if c.lstrip("▌").startswith("AB-") and c[-1].isdigit()][:5]
    ok("to a place in the column", order() == ["AB-2", "AB-3", "AB-4", "AB-1", "AB-6"], order())
    x, y = t.find("AB-2")
    t.drag("AB-1", x, y)
    ok("before the first", order() == ["AB-1", "AB-2", "AB-3", "AB-4", "AB-6"], order())
    t.key("u", "u")
    ok("undone", f(1).encode() == start["AB-1.md"], f(1))
    t.drag("AB-1", 5, 0)
    ok("nowhere: it stays", f(1).encode() == start["AB-1.md"], f(1))
    x, y = t.find("AB-1")
    t.mouse(0, x, y)
    t.mouse(32, x + 30, y)
    t.key("Esc")
    t.mouse(0, x + 30, y, up=True)
    ok("Esc lets go", f(1).encode() == start["AB-1.md"], f(1))
    t.key("Home")
    t.mouse(65, 5, 6)
    has("the wheel", "▌AB-2", t.text())
    t.mouse(64, 5, 6)
    has("and back", "▌AB-1", t.text())
    t.key("3")
    y = t.find("AB-3")[1]
    x = lines()[y].index("2:00")
    for up in (False, True, False, True):
        t.mouse(0, x, y, up=up)
    has("a day of the week", "Mon 22 December", t.text())
    t.key("Esc", "Esc")

    # others change the board
    sh("add", "from a script", "-p", "AB")
    has("it comes by itself", "from a script", t.until("from a script"))
    t.key("2", "/", "scr")
    sh("add", "second script", "-p", "AB")
    t.key("i")
    ok("not in the middle of typing", "second script" not in t.text(), t.text())
    t.key("Enter")
    has("but after it", "2 found", t.until("2 found"))
    t.key("Esc", "Esc")
    sh("project", "NEW")
    sh("start", "AB-2")
    has("a clock from elsewhere", "● AB-2", t.until("● AB-2"))
    sh("stop")

    # the same time twice
    sh("log", "AB-1", "mon", "10-10:30")
    t.key("3")
    has("the week tells", "recorded twice", t.until("recorded twice"))
    has("the sign", "!2:30", t.text())
    s = t.key("Home", "Left", "Enter")
    ok("the day shows which", sum("!" in x for x in s.split("\n")) == 2, s)
    t.key("q")
    ok("it ends", t.end() == 0)
    ok("the mouse is given back", "1002" not in t.modes and "1006" not in t.modes, t.modes)
    t.close()

    os.makedirs(T + "/home/.config/dcboard", exist_ok=True)
    with open(T + "/home/.config/dcboard/config", "a") as g:
        g.write("\nmouse = off\n")
    t = Term([BIN, "AB"], ENV)
    ok("the mouse can be left to the terminal", "1002" not in t.modes, t.modes)
    t.close()
    with open(T + "/home/.config/dcboard/config", "w") as g:
        g.write("")

    sh("start", "AB-3")
    t = Term([BIN], ENV)
    ok("it begins from the running task", any("▌AB-3" in x for x in t.text().split("\n")), t.text())
    t.close()
    sh("stop")

    # many tasks in a small window
    for i in range(30):
        sh("add", f"more {i}", "-p", "AB")
    t = Term([BIN, "AB"], ENV, 60, 16)
    t.key("2", "End")
    ok("the last one is seen", sum(x.startswith("▌") for x in t.text().split("\n")) == 1, t.text())
    ok("nothing is too wide", all(len(x) <= 60 for x in t.text().split("\n")), t.text())
    t.key("PgUp", "PgUp", "PgUp", "PgUp", "PgUp", "PgUp")
    has("and the first", "▌AB-1 ", t.text())
    t.key("?", "PgDn", "PgDn")
    ok("help fits", all(len(x) <= 60 for x in t.text().split("\n")), t.text())
    t.close()


def begun(conf=None):
    """AB-1 has the clock from 11:00 on, and dcboard is open."""
    make()
    if conf:
        os.makedirs(T + "/home/.config/dcboard", exist_ok=True)
        with open(T + "/home/.config/dcboard/config", "w") as f:
            f.write(conf)
    sh("start", "1", "the note")
    return Term([BIN, "AB"], ENV)


def rows():
    """from, to, minutes and the task of each entry; the times of day only."""
    return [(x[2], x[5][11:16], x[6][11:16]) for x in (y.split(",") for y in times().splitlines()[1:])]


def questions():
    # away 12:04-12:51
    def away():
        t = begun()
        for i in (1300, 2600, 3840):
            at(i)
            t.key("Right" if i < 3000 else "Left")
        t.key("Left")
        at(6600, key=3840)
        ok("nobody is back: no question", "Away" not in t.key("Right"))
        at(6660, key=6660)
        t.key("Left")
        return t
    t = away()
    has("the question", "Away 12:04–12:51 (0:47). Was it work on AB-1?", t.text())
    has("the clock is not sure", "1:51?", t.text().split("\n")[0])
    before = files()
    t.key("p", "Home", "Enter")
    ok("other keys work", "priority: urgent" in f(1))
    has("and it is still asked", "Away 12:04", t.text())
    t.key("Tab", "Esc")
    has("Esc does not answer", "Away 12:04", t.text())
    has("keep", "Kept", t.key("Tab", "k"))
    ok("it is not asked again", "Away" not in t.key("r"), t.text())
    ok("nothing changed", rows() == [("AB-1", "11:00", "")], rows())
    t.key("q")
    t.close()
    t = Term([BIN, "AB"], ENV)
    ok("nor after a new start", "Away" not in t.text() and "slept" not in t.text(), t.text())
    t.close()

    t = away()
    has("drop", "0:47 was taken out of AB-1", t.key("Tab", "d"))
    at(6720)
    ok("two pieces", rows() == [("AB-1", "11:00", "12:04"), ("AB-1", "12:51", "")], rows())
    ok("both have the note", times().count("the note") == 2)
    has("the clock is of the second", "0:01", sh("status"))
    ok("the question is gone", "Away" not in t.text(), t.text())
    t.key("u")
    ok("undo in one", rows() == [("AB-1", "11:00", "")], rows())
    has("the clock", "1:52", sh("status"))
    t.key("C-r")
    ok("redo", rows() == [("AB-1", "11:00", "12:04"), ("AB-1", "12:51", "")], rows())
    t.close()

    t = away()
    t.click("Was it work")
    has("answered with the mouse", "0:47 was taken out of AB-1", t.click("drop"))
    t.close()

    t = away()
    has("another task", "0:47 went from AB-1 to AB-3", t.key("Tab", "o", "ab-3", "Enter"))
    at(6720)
    ok("three pieces", rows() == [("AB-1", "11:00", "12:04"), ("AB-3", "12:04", "12:51"), ("AB-1", "12:51", "")], rows())
    t.key("u")
    ok("undo of three", rows() == [("AB-1", "11:00", "")], rows())
    t.close()

    t = away()
    t.key("Tab", "e")
    has("the times", "Times and note: 2025-12-23 11:00-now the note", t.text())
    t.key("C-u", "11-12:04 the note", "Enter")
    ok("ended by hand", rows() == [("AB-1", "11:00", "12:04")], rows())
    ok("no clock", sh("status") == "" and "Away" not in t.text(), t.text())
    t.close()

    t = away()  # the clock goes to another task before the answer
    t.key("Down", "Space")
    has("still asked of the first", "work on AB-1?", t.text())
    t.key("Tab", "d")
    ok("a piece of an entry that has ended", rows()[:1] == [("AB-1", "11:00", "12:04")] and len(rows()) <= 3, rows())
    has("the clock of the other goes on", "AB-2", sh("status"))
    t.close()

    t = away()  # two programs, and one of them gets the answer
    u = Term([BIN, "AB"], ENV)
    t.key("Tab", "k")
    t.close()
    u.close()

    # asleep, dcboard open: from the last look to the end of the sleep
    t = begun()
    at(600, key=600)
    t.key("Right")
    at(600 + 3600, key=600, awake=600)
    s = t.key("Left")
    has("asleep", "Asleep 11:10–12:10 (1:00)", s)
    at(600 + 3660, key=600 + 3660, awake=660)
    has("one question of both", "Away 11:10–12:11", t.key("Left"))
    t.key("Tab", "d")
    ok("one hour out", rows()[0] == ("AB-1", "11:00", "11:10"), rows())
    ok("only one was asked", "Asleep" not in t.text() and "Away" not in t.text(), t.text())
    t.close()

    # when dcboard was not open
    begun().close()
    at(7200, awake=3600)
    t = Term([BIN, "AB"], ENV)
    has("slept, but not known when", "The machine slept 1:00 during AB-1", t.text())
    s = t.key("Tab")
    ok("no time is invented", "drop" not in s and "edit" in s, s)
    t.key("Esc")
    t.close()
    t = Term([BIN, "AB"], ENV)
    has("not answered: asked again", "slept 1:00", t.text())
    t.key("Tab", "k")
    t.close()
    t = Term([BIN, "AB"], ENV)
    ok("answered", "slept" not in t.text(), t.text())
    t.close()

    begun().close()
    at(50000, awake=100, boot="b2", btime=49000)
    t = Term([BIN, "AB"], ENV)
    has("off", "The machine was off, until", t.text())
    t.key("Tab", "e", "C-u", "yesterday 11-12", "Enter")
    ok("put right", rows() == [("AB-1", "11:00", "12:00")], rows())
    ok("no question", "was off" not in t.text(), t.text())
    t.close()

    t = begun()
    at(36001, key=36001 - 8, awake=36001)
    has("long, and away for it", "Away", t.key("Right"))
    t.key("Tab", "k")
    has("two questions, one at a time", "AB-1 has run for 10:00", t.text())
    t.key("Tab", "k")
    ok("both answered", "?" not in t.text().split("\n")[0], t.text())
    t.close()

    t = begun("away = 0\nlong_entry = 0\n")
    at(90000)
    s = t.key("Right")
    ok("nothing is asked if so told", "25:00 " in s.split("\n")[0] + " " and "Tab" not in s, s)
    t.close()


KEYS = ["L", "H", "J", "K", "Space", "x", "Up", "Down", "Left", "Right", "Up", "Down", "Left", "Right"]


def one(r):
    """The keys of one thing to do."""
    k = r.randrange(53)
    if k < 14:
        return [KEYS[k]]
    return [["n", r.choice(["one", "日本語 on pitkä otsikko", 'a "b": c', "x" * 90]), "Enter"],
            ["p", r.choice(["Up", "Down"]), "Enter"], ["d", "C-u", r.choice(["fri", "+3d", "", "bad"]), "Enter", "Esc"],
            ["g", "C-u", r.choice(["2h", "", "1d"]), "Enter"], ["#", "C-u", r.choice(["a b", "", "ä"]), "Enter"],
            ["a", r.choice(["5m", "8:00-8:10 x"]), "Enter"], ["Enter", *["Down"] * r.randrange(9), "Enter", "Esc", "Esc"],
            ["u"], ["C-r"], ["Enter", r.choice(["L", "Space", "H"]), "Esc"], ["P", "Down", "Enter"],
            ["t", r.choice(["Down", "Up"]), "Esc"],
            ["3"], ["4"], ["1"], ["3", "Up", "Enter", "Enter", "C-u", r.choice(["8:00-9:30 z", "mon 9-10", "bad"]), "Enter", "Esc"],
            ["3", r.choice(["Left", "Up"]), "Enter", "x"], ["3", "Enter", "o", r.choice(["ab-2", "task", "zz"]), "Enter", "Esc"],
            ["4", r.choice(["b", "w", "[", "]"]), "Enter"], ["Esc"], ["JUMP", "Tab", "d"], ["JUMP", "Tab", "o", "ab-3", "Enter"],
            ["JUMP", "Tab", "k"], ["JUMP", "Space"], ["Tab", "e", "C-u", "10:00-10:20", "Enter", "Esc"], ["Esc", "Esc", "1"],
            ["2"], ["2", r.choice(["o", "End", "Up"]), "Enter", "Esc"], ["/", r.choice(["a", "#b", "-task", "!high", "zz"]), "Enter"],
            ["Esc", "1", "/", "tas", "Esc"], ["?", "PgDn", "Esc"], ["DRAG"], ["DRAG"], ["DRAG"], ["CLICK"], ["CLICK", "CLICK"],
            ["5"], ["5", r.choice(["Down", "End", "Home"]), "Enter", "Esc"], ["5", r.choice(["L", "H", "Space", "x", "o", "J"])]][k - 14]


def rand(seed):
    r = random.Random(seed)
    make()
    sh("project", "HO", "Home")
    sh("add", "other", "-p", "HO")
    sh("log", "AB-1", "today", "8:00-8:45", "a note")
    sh("log", "HO-1", "mon", "9:00-10:15")
    start, begin = files(), times()
    end = time.time() + 20
    now = 0
    rounds = 0
    while time.time() < end:
        rounds += 1
        did = []
        t = Term([BIN], ENV, r.choice([62, 80, 137]), r.choice([16, 25, 40]))
        for _ in range(45):
            k = one(r)
            did += k
            for x in k:
                if x == "JUMP":  # three quarters of an hour, away or asleep
                    now += 2700
                    at(now, awake=now - (r.random() < 0.5) * 2700)
                    t.key("F")  # not a key of anything
                elif x in ("DRAG", "CLICK"):  # anywhere at all
                    a, b = r.randrange(t.w), r.randrange(t.h - 1)
                    t.mouse(0, a, b)
                    if x == "DRAG":
                        a, b = r.randrange(t.w), r.randrange(t.h - 1)
                        t.mouse(32, a, b)
                    t.mouse(0, a, b, up=True)
                else:
                    t.key(x)
            if t.p.poll() is not None:
                break
        what = f"seed {seed} round {rounds}: {did}"
        if not ok("it runs: " + what, t.p.poll() is None, t.text()):
            break
        shown = [row[:] for row in t.cell]
        ok("only what changed was sent, and it was enough: " + what, shown == t.redrawn(), t.text())
        ok("check: " + what, subprocess.run([BIN, "check"], env=ENV, capture_output=True).returncode == 0, sh("check"))
        t.key("Esc", "Esc", "Esc", "1")
        for _ in range(100):
            if "nothing to undo" in t.key("u") or "not undone" in t.text():
                break
        ok("undo to the beginning: " + what, files() == start, t.text())
        ok("no clock is left: " + what, sh("status") == "", sh("status"))
        ok("the times are as they were: " + what, times() == begin, begin + times())
        for _ in range(100):
            if "nothing to redo" in t.key("C-r") or "not redone" in t.text():
                break
        has("redo to the end: " + what, "nothing to redo", t.text())
        for _ in range(100):
            if "nothing to undo" in t.key("u") or "not undone" in t.text():
                break
        ok("and back again: " + what, files() == start, t.text())
        t.key("q")
        ok("it ends: " + what, t.end() == 0, t.text())
        t.close()
        if bad:
            break
    print(f"  {rounds} rounds")


def crash(part):
    """It is killed at every write of a move, an undo, a redo and the trash."""
    for name, before, act in (("move", [], ["L"]), ("undo", ["L"], ["u"]), ("redo", ["L", "u"], ["C-r"]),
                              ("trash", ["L"], ["x"]), ("undo trash", ["L", "x"], ["u"]), ("place", [], ["J"]),
                              ("cut", ["L", "JUMP"], ["Tab", "d"]), ("undo cut", ["L", "JUMP", "Tab", "d"], ["u"]),
                              ("edit", ["L", "JUMP"], ["Tab", "e", "C-u", "10:30-now", "Enter"]))[part::3]:
        for kind in ("DCB_CRASH", "DCB_FULL"):
            for i in range(1, 80):
                make()
                was = files()
                t = Term([BIN, "AB"], {**ENV, kind: str(i)})
                for x in before + act:
                    if x == "JUMP":
                        at(2700)
                        t.key("F")
                    else:
                        t.key(x)
                died = t.p.poll() is not None
                now = {**files(), **{os.path.basename(p): b"trash" for p in glob.glob(D + "/projects/AB/trash/*.md")}}
                ok(f"{name}, {kind}={i}: no task is lost", now.keys() >= was.keys(), now.keys())
                ok(f"{name}, {kind}={i}: no task is broken", "✗" not in sh("check") and all(x for x in now.values()), sh("check"))
                failed = died or any(w in t.text() for w in ("could not", "did not", "only a part", "AB-1: ", "error"))
                t.close()
                n = sum(x[2] == "" for x in rows())  # one clock, or none
                ok(f"{name}, {kind}={i}: at most one clock", n <= 1, rows())
                t = Term([BIN, "AB"], ENV)
                has(f"{name}, {kind}={i}: it can go on", "AB-2", t.key("Down", "Up"))
                t.close()
                if not failed:
                    break


try:
    if MODE == "keys":
        keys()
    elif MODE == "times":
        views()
        questions()
    elif MODE == "look":
        look()
    elif MODE == "today":
        today_view()
    elif MODE == "first":
        first()
    elif MODE == "random":
        rand(int(sys.argv[3]))
    else:
        crash(int(sys.argv[3]))
finally:
    shutil.rmtree(T, ignore_errors=True)
print(f"ui {' '.join(sys.argv[2:])}: {n} checks, {bad} failed")
sys.exit(bad > 0)
