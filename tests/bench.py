#!/usr/bin/env python3
"""bench.py - the targets of chapter 1: a board of 2,000 tasks and 50,000 log lines"""
import os, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(__file__))
from term import Term
exe = os.path.realpath(sys.argv[1])
with tempfile.TemporaryDirectory() as t:
    p = f"{t}/projects/BENCH"
    os.makedirs(p); os.makedirs(f"{t}/time")
    A = "abcdefghijklmnopqrstuvwxyz"
    for i in range(1, 2001):
        rank = A[i // 676 % 26] + A[i // 26 % 26] + A[i % 26] + "n"
        status = ("backlog", "doing", "review", "done")[i % 4]
        with open(f"{p}/BENCH-{i}.md", "w") as f:
            f.write(f"---\ntitle: Task number {i} of the bench\nstatus: {status}\ntags: [a, b{i % 9}]\n"
                    f"estimate: 3h\nrank: {rank}\nuid: {i:08x}\n---\n" + "Some text here.\n- [ ] item\n" * 20)
    with open(f"{t}/time/x-y.log", "w") as f:
        f.write("# dcboard time log 1 5e0b77d1\n")
        for i in range(25000):
            d, h = i // 20 % 28 + 1, i % 20
            a = f"2026-{i // 560 % 12 + 1:02}-{d:02}T{h:02}:00:00+02:00"
            k = i % 2000 + 1
            f.write(f"{a} start {i:08x} {a} BENCH-{k}/{k:08x}\n{a[:14]}50:00+02:00 stop {i:08x} {a[:14]}50:00+02:00\n")
    env = dict(os.environ, HOME=t, DCBOARD_DIR=t)
    os.makedirs(f"{t}/.local/state/dcboard") # the log is that of this machine
    with open(f"{t}/.local/state/dcboard/logs", "w") as f:
        f.write("5e0b77d1\n")
    def measure(*args):
        ms = []
        for _ in range(20):
            s = time.perf_counter()
            subprocess.run([exe, *args], env=env, stdout=subprocess.DEVNULL, check=True)
            ms.append((time.perf_counter() - s) * 1000)
        return sorted(ms)
    ms = measure("list", "--all")
    report = measure("report", "--year")[10]
    subprocess.run([exe, "start", "1"], env=env, stdout=subprocess.DEVNULL, check=True)
    status = measure("status")[10]
    # The output does not fit in the pipe, so the program waits there with all it has read.
    with subprocess.Popen([exe, "list", "--all"], env=env, stdout=subprocess.PIPE) as q:
        q.stdout.read(1)
        kb = int(next(x for x in open(f"/proc/{q.pid}/status") if x.startswith("VmHWM")).split()[1])
        q.stdout.read()
    quiet = 0.2 # which is how long it is waited that nothing more comes
    tty = Term([exe], dict(env, TERM="xterm-256color"), 200, 50)
    def press(*keys):
        ms = []
        for k in keys:
            s = time.perf_counter()
            os.write(tty.fd, k.encode())
            tty.wait(quiet)
            ms.append((time.perf_counter() - s - quiet) * 1000)
        return sorted(ms)
    step, move = press(*"jk" * 5)[5], press(*"LH" * 5)[5]
    tty.key("q")
    print(f"screen: a step {step:.0f} ms, moving a card {move:.0f} ms")
    print(f"list of 2,000 tasks and 50,000 log lines: median {ms[10]:.0f} ms, worst {ms[-1]:.0f} ms, "
          f"report of the year {report:.0f} ms, status {status:.0f} ms, memory {kb / 1024:.1f} MiB, program {os.path.getsize(exe) / 1024:.0f} KiB")
