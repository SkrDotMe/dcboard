# dcboard – design

`dcboard` is a task board with a clock for the Linux terminal, written in C17. It takes
from Jira what one person needs (projects, numbered tasks, columns, estimates, reports)
and adds a clock: one key starts it for a task, and it stops when the task leaves
*In progress*.

It follows the dcnotes model: plain files are the only truth, libc only, a
single-threaded `poll()` loop, and only changed rows are sent to the terminal.

**Status:** version 0.4.0. All phases of chapter 14 are done, and dcinstall and dcos
know the program.
Chapter 16 lists what has to be tried or decided.

## 1. Goals and scope

| Goal | Solution | Target |
|---|---|---|
| Recording time takes no effort | One key starts the clock, and it stops when its card is finished (chapter 6) | One key in the usual case |
| Forgotten clocks are found | Sleep, restart and long silence are noticed, and you are asked (chapter 6.3) | Nothing is removed without an answer |
| The files are the only truth | A Markdown file for each task, a text log for time (chapters 3–5) | No database, no index on disk |
| Work is never lost | Atomic saves, a log that is only added to, trash, undo (chapter 7) | A crash loses at most the action in progress |
| A board can be in git | One file per task, one log per person and machine (chapter 8) | No merge conflict unless the same task was changed |
| Fast | Everything is read at the start and kept in memory | First frame < 50 ms with 2,000 tasks and 50,000 log lines (measured for `list`: 43 ms). A key 2 ms, moving a card 121 ms |
| Small | libc only | < 250 KiB stripped, < 15 MiB of memory with that board (measured: 246 KiB, 13.5 MiB). Files where speed does not matter are compiled with `-Os` |
| Idle when idle | Wakes once a minute if a clock is on screen, otherwise only for a key or a file | `poll(-1)` with no clock running |

| In version 1 | Later (chapter 14) | Left out on purpose |
|---|---|---|
| Projects, columns, tasks, tags, priority, due date, estimate | Commits of git in a task | User accounts and permissions |
| Checklists as subtasks | The running task on the panel of dcos | Configurable workflows and rules |
| The clock, correcting times by hand | Import from Jira (CSV) | Live sync with Jira |
| Board, list, task, week and report views | Links to notes of dcnotes | A server or a background process |
| Search, filters, undo | Time in column, burndown | Sprints, epics, story points |
| Commands for scripts, CSV and JSON | Repeating tasks | Invoicing and hourly rates |

**One user.** The program is made for one person. A small team can share a board through
git, and then each one's times are kept apart, but there is no notion of who may do what.

## 2. Words

| Word | Meaning |
|---|---|
| board | a folder with projects and time logs |
| project | a folder with a key, such as `SPARK`, and its own columns |
| task | one file; its key is `SPARK-42` |
| column | the status of a task: `backlog`, `doing`, `review`, `done` by default |
| entry | a piece of time for one task: from, to, and perhaps a note |
| clock | an entry that has no end yet; there is at most one on a machine |

## 3. Files

```
~/.local/share/dcboard/          the board
  .gitignore                     .lock and temporary files
  .lock                          chapter 7.2
  projects/
    SPARK/
      project                    name, columns, limits
      SPARK-41.md                a task
      SPARK-42.md
      trash/SPARK-17.md          deleted tasks; their numbers are not used again
  time/
    sam-laptop-5e0b.log          entries made on this machine

~/.config/dcboard/config         own settings (chapter 11)
~/.local/state/dcboard/now       the clock of this machine (chapter 6.2)
~/.local/state/dcboard/logs      the ids of the logs that this machine has made
```

`XDG_DATA_HOME`, `XDG_CONFIG_HOME` and `XDG_STATE_HOME` are followed. The board is the
first of these:

1. `--board DIR`
2. `$DCBOARD_DIR`
3. a folder `.dcboard` in the current folder or above it, so a repository can carry its board
4. the `board` setting
5. `~/.local/share/dcboard`, which is made on first use

If a place that was named does not exist, dcboard says so and does not go on to the next.

### 3.1 `project`

The same `key = value` format as in the other dc programs, so `dk_get` and `dk_set` of
`dckit.h` read and write it.

```
name = Spark
columns = backlog doing review done
title.doing = In progress
limit.doing = 3
clock = doing
done = done
color = 3
```

| Key | Meaning | Default |
|---|---|---|
| `columns` | ids in order, `[a-z0-9-]`, 1–12 of them | as above |
| `title.ID` | the name on the screen | the id with a capital letter; `In progress` for `doing` |
| `limit.ID` | how many tasks there should be at most | none |
| `clock` | columns where the clock runs, or `none` | `doing` |
| `done` | columns of finished tasks | the last one |
| `color` | 1–8, a color of the theme (chapter 9.8) | from the key |

A limit is a reminder: going over it colors the heading and says so, but does not stop
anyone. A task whose status is not among the columns is shown in an extra column `?` at
the right end, so a typing mistake never hides a task.

A project key is `[A-Z][A-Z0-9]{1,9}`.

## 4. A task

```markdown
---
title: Mouse lock in the arena
status: doing
priority: high
tags: [arena, input]
due: 2026-12-30
estimate: 3h
created: 2026-12-21
done:
rank: n
uid: 9c1f02ab
---
The mouse leaves the window when you turn fast.

- [x] ask for the lock on the first click
- [ ] tell how to get out of it
```

| Field | Values |
|---|---|
| `title` | one line; the only field that is required |
| `status` | id of a column; missing = the first column |
| `priority` | `urgent`, `high`, `normal`, `low`; missing = `normal` |
| `tags` | `[a, b]`, or a list with `- ` lines as dcnotes and Obsidian write it |
| `due`, `created`, `done` | `YYYY-MM-DD`; `done` is set when the task gets to the done column and cleared when it leaves |
| `estimate` | `45m`, `3h`, `1h30m`, `2d`; a day is `day_hours` long |
| `rank` | the place in the column (below) |
| `uid` | 8 hexadecimal digits, made once and never changed |

- **Only what changed is written.** A change of status replaces one line. Unknown fields,
  comments, the order of fields, line endings and the text stay byte for byte.
- **Subtasks are a checklist** in the text, and the card shows `1/2`. They have no number
  or clock of their own. Work that needs those is a task.
- **A file made by hand is enough:** `SPARK-60.md` with a title is a valid task. The other
  fields are added when something in dcboard needs them. Opening a board writes nothing.
- **A file that cannot be understood** is shown with `!` and its reason: no front matter, no
  title, a field twice, or a conflict of git. It can be opened in the editor, and dcboard
  does not write to it.
- **A field that cannot be understood,** such as `due: soon`, is passed over and told about.
  The rest of the task works, and the field stays as it is until it is given a new value.
- The limit of a task file is 1 MiB. A larger one is shown with `!` too.

**Rank.** Tasks in a column are sorted by `rank`, a string of `a`–`z` compared byte by byte,
then by number. To move a card between two others it gets a string between theirs (`n`
between `m` and `o`, `mn` between `m` and `n`), so moving a card writes one file. At the ends
of a column the first three letters are counted on, `naan`, `nabn`, `nacn`, so thousands of
new tasks do not make ranks longer. A card that comes to a column goes to the bottom, but in
a done column to the top. A rank
never ends in `a`, which guarantees that there is always room before it. Tasks with no rank
come last. If a rank would grow over 32 letters, or a card is moved next to tasks with no
rank or with the same one, the column is ranked again in one action that can be undone.

**Numbers.** A new task gets the highest number seen in the project folder, its trash and
the time logs, plus one. The file is made with `RENAME_NOREPLACE`; if the name was taken
meanwhile, the next number is tried.

**Why `uid`.** Two people who share a board can both make `SPARK-43` before they merge.
Then one of the tasks needs another number, and the times recorded for it must follow. The
logs therefore name a task by both its key and its `uid`, and the `uid` decides.

## 5. The time log

One text file per person and machine, one record per line. Lines are only added.

```
# dcboard time log 1 5e0b77d1
2026-12-23T09:12:05+02:00 start 7f3a91c2 2026-12-23T09:12:05+02:00 SPARK-42/9c1f02ab
2026-12-23T10:32:10+02:00 stop 7f3a91c2 2026-12-23T10:32:10+02:00
2026-12-23T10:40:00+02:00 set 7f3a91c2 2026-12-23T09:12:05+02:00 2026-12-23T10:15:00+02:00 SPARK-42/9c1f02ab pointer lock
2026-12-23T11:02:31+02:00 drop 7f3a91c2
2026-12-23T11:05:00+02:00 move SPARK-42/9c1f02ab doing review
```

The first field is always the time of writing.

| Record | Fields after it | Meaning |
|---|---|---|
| `start` | id, from, task, note | an entry begins |
| `stop` | id, to | it ends; `to` can be earlier than the time of writing |
| `set` | id, from, to, task, note | the entry is this from now on; also makes a new or a dropped one |
| `drop` | id | the entry does not count |
| `move` | task, from, to | a task changed column in dcboard; history only |

- The note is the rest of the line and may be empty. Control characters are not written.
- An entry id is 8 random hexadecimal digits. An entry belongs to the log it began in, and
  only the machine that owns the log changes it.
- The last record about an id is what counts. The order of lines decides, not the clock of
  the machine, which may have been wrong.
- **Lines that make no sense are passed over,** kept in the file, and told about by
  `dcboard check`. These are unknown records, an end before its beginning, and a `stop` or
  `drop` for an id that does not exist.
- The status in the task file is the truth. `move` records are missing for changes made in
  an editor, so views that use them say that they are not complete.
- A last line without its line feed is not whole, whatever it looks like: `SPARK-4` may have
  been going to be `SPARK-42`.
- An entry of a task that does not exist any more still counts in reports, under its key.

**Size.** With 15 entries and 10 moves a day a log gets about 40 lines and 4 KiB a day, or
about 1 MiB in a year of working days. It is not split or packed.

**The name of the log** is `USER-HOST-ID.log`, where `ID` is the beginning of the random id on
the first line. `log` sets another name in place of `USER-HOST` before the log is made.
Anyone who gets the board sees the name. The id is there because two machines can have the
same name, and their logs would be in conflict in git. The ids of the logs that this machine
has made are in `~/.local/state/dcboard/logs`, and the log is found by them, not by its name.
If that file is lost, a new log is begun and the old one stays as it is.

### 5.1 Time of day

- Times are written in local time with its offset from UTC, so daylight saving and travel do
  not change the length of an entry.
- An entry belongs to the day that the wall clock showed when it began, by its own offset.
- An entry over the start of a day (`day_start`, `04:00` by default) is split in reports.
  The file keeps it as one.
- Lengths are counted in seconds and shown as `h:mm`. Seconds are summed first and rounded
  down last, so a total may be a minute more than the sum of the rows. The rows are not
  adjusted to hide it.
- "This week" of a report follows `day_start` too: at one in the night it is still the day
  before.
- Rounding for billing (`--round 15m`) is for output only and never stored. It rounds the
  total of a task in a day up, and the output says that it is rounded.

## 6. The clock

### 6.1 Rules

| Action | The clock |
|---|---|
| A task moves to a `clock` column | nothing. With `auto_clock = yes` it starts for the task; if it ran for another task, that entry ends |
| The task with the clock moves to a column that is not a `clock` column | stops |
| Another task leaves them | nothing |
| `Space` on a task without the clock | starts for it, whatever its column; the card does not move |
| `Space` on the task with the clock | stops; the card stays |
| dcboard is closed | goes on |
| A task is put in the trash | stops if it was for this task |

Every change is told on the last line, such as `SPARK-42 1:24, now SPARK-51`, and `u` takes
back both the move and the clock. A move did start the clock until version 0.4.0, but being
in progress is not the same as being worked on right now, so that is now a setting.

### 6.2 The file `now`

There is no background process. A running clock is a `start` record with no end, so it
survives closing the program, a lost connection and a restart. For quick reading there is
also `~/.local/state/dcboard/now`:

```
board = /home/sam/.local/share/dcboard
log = time/sam-laptop-5e0b.log
task = SPARK-42/9c1f02ab
title = Mouse lock in the arena
color = 3                  # of the project
entry = 7f3a91c2
from = 2026-12-27T09:12:05+02:00
boot = 6b0f2c1e-...        # /proc/sys/kernel/random/boot_id
seen = 1798355525          # when you last knew that the clock was right; chapter 6.3
awake = 5120               # CLOCK_MONOTONIC at that moment
```

It serves two purposes. A shell prompt or dcos can show the clock without reading a board,
and starting a clock on one board can stop the one that runs on another. The log is the
truth: whoever reads `now` looks in the log that it names whether the entry `entry` is still
open, and if not, for the one that is. `now` is written again when the clock changes
or a question about it is answered. `boot`, `seen` and `awake` stay as they were if only
something else changed, so that a sleep that has not been asked about is not lost.

A clock on another board is stopped before the new one starts. If that board is gone, such
as on a disk that is not there, it cannot be, and the work on this board goes on. Its clock
is then open until it is stopped with `--board`. `dcboard stop` stops the clock wherever it
runs.

The end of one entry and the beginning of the next are one write, so there is no moment
without a clock between them. If the machine's own clock has been set back, an entry ends
when it began, not before it.

### 6.3 Was that work?

A clock is forgotten sooner or later. dcboard looks for signs of it when it starts, at every
key, and once a minute while a clock runs (`away.c`):

| Sign | How it is seen | Suggested end |
|---|---|---|
| The machine slept | the time of day has gone on over 5 min more than `CLOCK_MONOTONIC`. This is seen also in a virtual machine whose host slept | the last look before the sleep if dcboard was open; otherwise unknown |
| The machine was restarted | `boot` is another one, and the machine started over 5 min after `seen` (`btime` in `/proc/stat`). Not in WSL, which turns its machine off when its last window is closed | unknown; the start of the machine is told as the latest possible |
| No key for a long time | none of the user's terminals has been read for `away` (30 min): `st_atime` of the user's own `/dev/pts/*` and `/dev/tty*` | the last key |
| A very long entry | over `long_entry` (10 h) | none |

- **Silence is seen only while dcboard is open** in some terminal. Typing `dcboard` is a key
  too, so when it starts there is no silence left to see.
- A silence with a sleep in it is one question, from the last key on.
- Nothing shorter than 5 min is asked about.
- The questions are about a clock of the open board. One that runs on another board is asked
  about there.

It then asks on one line above the last one:

```
 ? Away 12:04–12:51 (0:47). Was it work on SPARK-42?  Tab answers
 ? Away 12:04–12:51 (0:47). Was it work on SPARK-42?  k keep  d drop  o other task  e edit
```

- **The question does not block anything.** Other keys work as usual, and until there is an
  answer the time is counted, with `?` beside it.
- `Tab` gives the keys to the question, and `Esc` takes them back.
- `k` keeps the time, and it is not asked again. `d` ends the entry where the silence began and starts a new one from
  its end. `o` does the same and gives the silence to another task. `e` opens the times.
- If the end is unknown, the length of the sleep is told and there are only `k` and `e`.
  dcboard does not invent a time.
- An answer is one action for undo. `k` changes nothing, so there is nothing to undo; the
  times can be changed in the week view.
- The question is about the entry, so it can be answered also after the clock has gone to
  another task. It goes away if the entry is changed in some other way.

**What this cannot see:** someone who works in a browser or a graphical editor looks like
someone who is away, because the terminals are quiet. That is why it only asks, and why
`away = 0` turns off that sign. Desktops can tell more through logind; that needs a D-Bus
client and is left for later.

## 7. Data safety

### 7.1 Writing

**A task file** is written to a temporary file in the same folder with the permissions of
the original, then `fsync`, `rename` and `fsync` of the folder. Right before the `rename`
the file is compared with what was read (inode, size, mtime and, if they differ, the
contents). If it has really changed, the change is made to the new contents when it touches
other fields, and otherwise the user chooses.

**The log** is written with `O_APPEND` and one `write()`, then `fsync`. If the file does
not end in a line feed, because of a crash or a full disk, one is written first. The broken
line is then passed over and the lines after it are whole. A write that fails in the middle
is taken back, as the lock is held and nobody else has added anything, and is told at once, and the clock on the screen shows what is in the file, not what was meant.

**An action that needs both** (moving a card stops or starts the clock) writes the task first and
the log then. If the second one fails, the user is told that the card moved but the clock
did not start. The two cannot be made one atomic step, and a card in the wrong column is
easier to see than a missing entry, so the order is this one.

**A symbolic link** in place of a file of the board is not followed, and is told about.

**A program that is killed** can leave a temporary file `.SPARK-42.md.1a2b3c4d.tmp`. It is not
read as a task, git does not see it, and `dcboard check` tells about it.

### 7.2 Several programs at once

- Every change holds `flock` on `.lock` of the board, from reading the current state to the
  last `fsync`. What writes to the log holds `~/.local/state/dcboard/.lock` first, always in
  this order.
- The lock is waited for at most 2 s, and then the change fails with a message.
- Editors and git do not know the lock. The comparison before `rename` finds most of what
  they do, but between the two there is a short window, as in dcnotes.
- `inotify` tells of changes from outside, and the board on the screen follows. Where it
  does not work (some network disks), `r` reads everything again. The board is also read
  again before each change, when the window gets the focus, once a minute while a clock
  runs, and at a key if 5 s have passed. It waits while something is typed or chosen.
- While an editor has a task open, dcboard changes only the fields in it.
  Most editors then say that the file has changed. The text is never written by dcboard,
  except when a checklist item is ticked.

### 7.3 Undo and trash

- `u` undoes and `Ctrl-R` redoes the last 100 actions of this session. An undo is refused
  if the file has changed since, rather than overwriting somebody else's work.
- It is one action, whatever it changed: undoing a move puts the task, the ranks and the
  clock back. All of it is looked at before anything is written.
- Undoing a change of time adds a `set` or a `drop`; nothing is removed from the log. An
  ended entry cannot be opened again, so it is dropped and one with a new id is started from
  the same moment. Undoing a move adds a move back.
- Undoing a new task moves it to the trash. The number is not used again.
- `x` moves a task to `trash/`. dcboard has no command that deletes a file for good.

## 8. A board in git

dcboard does not run git to commit, pull or push. The files are made so that git can merge
them:

| Situation | Result |
|---|---|
| Two people change different tasks | merges by itself |
| Two people record time | merges by itself, as each has a log |
| The same task, fields far apart | usually merges by itself |
| The same task, the same or adjoining fields | a conflict; the task is shown with `!` until it is solved |
| Both made `SPARK-43` | a conflict of the whole file |

After the last one is solved so that both tasks have a file, `dcboard renumber FILE` gives
one of them the next free number. Its `uid` stays, so its times follow. If the same `uid` is
in two files, because a file was copied by hand, `dcboard check` tells about it, and entries
go to the task whose key is the same as in the log.

One person with two computers is the same case as two people. A clock can then run on both
machines, and `check` and the week view mark entries that overlap. `renumber` takes any `.md`
file of a project; if it is a copy with the `uid` of another task, it gets a new one.

## 9. Views

The first line has the project and the views, the last one messages and keys. A clock is
always at the right end of the first line. The smallest window is 60 × 16.

If the board has no projects, as at the first start, `dcboard` asks for a name and then a key,
which it suggests from the longest word of the name (`The garden` → `GARDEN`), makes the project
and goes to it. Nothing is written before that, and `Esc` quits. A folder that was named
but does not exist is still an error (chapter 3).

Over the new board there is once a small window with the basic keys, and `m` and `?` for more.
Any key closes it; `n`, `m` and `?` also do what they say.

### 9.1 Board (`1`)

```
 SPARK  1 Board  2 List  3 Week  4 Report  5 Today           ● SPARK-42 1:24
 Backlog 7            In progress 2/3      Review 1             Done 12
 ───────────────────  ───────────────────  ───────────────────  ───────────────
 SPARK-51 ▲           SPARK-42 ▲ ●         SPARK-39             SPARK-38
 A draw in a          Mouse lock in the    Settings from .env   A link back to
 tournament           arena                0:50 / 1:00          the front page
 due 30 Dec           1:24 / 3:00    1/2                        0:35

 SPARK-52             SPARK-47
 Sound of the shield  Words from a file
```

- A card has the key, priority, title on at most two lines, and then only what there is:
  due date, time and estimate, checklist, tags. The colors are in chapter 9.8.
- Columns are equally wide and at least 18 cells. If they do not fit, the board scrolls
  sideways and the edges tell how many are hidden.
- The done column has only the last 14 days (`done_days`). The rest are in the list.
- All projects can be on one board. The columns are then grouped by id, in the order of the
  first project that has them.

### 9.2 List (`2`)

One task on a row, with columns for key, priority, title, status, due, time and estimate.
`o` changes the order: by column as on the board, due date, priority, time or number. This is
the view for many tasks. Finished ones are here too, last, however old they are. A card can
be moved to another column here, but not up and down. The filter of 9.7 is common with the
board.

### 9.3 Task (`Enter`)

Fields at the top, the text with its checklist below, and then the entries of the task and
its moves. A field is changed on its row. The text is changed with `e` in an editor.

dcboard has no text editor of its own. `$VISUAL` or `$EDITOR` is used, then dcedit if it is
installed, then `vi`. The terminal is given to it for that time, and the file is read again
afterwards. That edit can be undone too.

### 9.4 Week (`3`)

```
 Week 52, 22–28 December 2025                                                       5:15
                          Mon 22 Tue 23 Wed 24 Thu 25 Fri 26 Sat 27 Sun 28  Total   all time
 ──────────────────────────────────────────────────────────────────────────────────────
▌SPARK-1  Mouse lock in…    1:10   1:10                                      2:20  2:20/3:00
 DCOS-1   Tabs that move    2:05                                             2:05  2:05/4:00
 The whole day              3:15   1:10                                      5:15
```

`←` and `→` move between days and `[` `]` between weeks. Weeks are ISO weeks. The last column
is all time of the task with its estimate, not only that of this week; it is there when the
window has 96 cells. `Space`, `p`, `e` and others are for the task of the chosen row.

`Enter` opens the day with all its entries in order:

| Key | Action |
|---|---|
| `Enter` | the times and the note on one line: `2025-12-22 10:15-11:05 a note` |
| `a` | add time to the task of the chosen entry, on this day |
| `x` | drop the entry |
| `o` | give it to another task, by its key or a word of its title |

- Times that are not touched keep their seconds. `-now` in the entry that runs lets it run.
- What is over another entry is added but told about, as in `log`. `!` marks such entries and
  the day in the week view.
- Entries of other machines are shown with the name of their log, and changed only there.
- The entries in the task view are changed with `Enter` and dropped with `x` too.

### 9.5 Report (`4`)

The time of a period by project, task, tag, day or log, with bars. `b` changes what it is by,
`w` goes from a week to a month and a year, `[` and `]` go to earlier and later ones, and `f`
asks for two dates. `Enter` opens the day or the task of the row. Below it is how well estimates held: for finished tasks with an estimate,
the median of time divided by estimate, and the number of tasks it comes from. With fewer
than five tasks it says that there are too few to tell.

A task with two tags is counted in both rows of the report by tag. The total counts it once,
and the view says so.

### 9.6 Today (`5`)

What there is to do now, in all projects whatever the board shows. A task is in the first of
these that it fits:

| Part | Tasks | Order |
|---|---|---|
| Late | the due date has passed | the oldest first |
| Due today | | priority |
| In progress | in a column with the clock, or the clock runs for it | priority |
| Done today | `done` is today | as on the board |

The one with the clock is first of those due today and in progress. A row is as in the list,
and at its end is the time of today; the total is at the top. Keys do what they do in the
list, except that `/` goes to the list and `P` to the board. `H` and `L` move a task by the
columns of its own project. The view is read again every minute, so it is right after
midnight too.

### 9.7 Search

`/` filters the board and the list while you type; from the other views it goes to the list.
`Enter` keeps the filter, `Esc` ends it, and it is seen under the first line. A word that
means nothing yet, such as `!hi`, is passed over. Words are looked for in key, title, tags
and text, without regard to case. Some words have a meaning:

| Filter | Finds |
|---|---|
| `#arena` | a tag |
| `@doing` | a column |
| `!high` | this priority or a higher one |
| `due:week`, `due:late`, `due:none` | by due date |
| `-word` | those without it; also before the others |

### 9.8 Colors

Colors tell what a thing is and how urgent it is, the same way in the commands and on the
screen. They come from the roles of the shared themes (`dckit.h`), so every theme works.

| What | Color | And without color |
|---|---|---|
| The first column, where tasks wait | `DK_DIM` | its name |
| Columns with the clock | `DK_ACCENT` | its name |
| Other columns between | `DK_ACCENT2` | its name |
| Done columns | `DK_GOOD`, their tasks `DK_DIM` | its name |
| Urgent, high, low | `DK_BAD`, `DK_WARN`, `DK_DIM` | `▲▲`, `▲`, `▽` |
| Late | `DK_BAD` | `late` |
| Due today or tomorrow | `DK_WARN` | the word |
| Due within a week, later | text, `DK_DIM` | the date |
| Time up to 80 % of the estimate, up to all of it, over it | `DK_GOOD`, `DK_WARN`, `DK_BAD` | `1:24/3:00` and a bar |
| A column over its limit | `DK_BAD` | `4/3 too many` |
| A finished checklist, a ticked item | `DK_GOOD` | `2/2`, `✓` |
| Projects and tags | one of `DK_S1`–`DK_S8`, always the same for a name | the name |
| Errors, notes | `DK_BAD`, `DK_WARN` | `✗`, `!` |

- **Nothing is told by color alone,** for those who do not see the difference and for output
  without colors. The third column of the table is what remains.
- **The commands do not paint a background,** and ordinary text is in the terminal's own
  color. With the theme `default` they use the 16 colors of the terminal, which fit its
  background whether it is dark or light. A chosen theme is followed as it is.
- Colors are on when the output is a terminal. `--color`, `NO_COLOR` and `color` of the shared
  settings change that. `ascii` of the shared settings, or a locale without UTF-8, gives
  `!!`, `->` and `#` in place of the signs.
- The screen paints the background and panels of the theme too, unless the shared settings
  say no. In 16 colors what is chosen is shown in reverse. A bar at its left edge shows it
  without any colors, and names and tags on it have the color of chosen text, as not every
  color is seen on that background.

## 10. Keys

The shared keys of the dc programs mean the same here: `?` `F1` help, `q` `Ctrl-C` quit,
`Esc` one step back, `/` search, `t` theme, `r` read again, arrows and `h` `j` `k` `l`,
`PgUp` `PgDn` `Home` `End`. `Space`, which is a pause elsewhere, is the clock.

| Key | Action |
|---|---|
| `1`–`5` | board, list, week, report, today |
| `Enter` | open the task |
| `n` | new task in this column: type the title, `Enter` |
| `H` `L`, `Shift` `←` `→` | move the card to another column |
| `J` `K`, `Shift` `↑` `↓` | move it in the column |
| `Space` | start or stop the clock |
| `a` | add time afterwards: `45m`, `9:00-10:15`, `yesterday 13-14:30` |
| `e` | text in the editor |
| `p` | priority |
| `d` | due date: `30.12.`, `fri`, `+3d`, `2026-12-30` |
| `g` | estimate |
| `#` | tags |
| `m` | menu: all actions here with their keys |
| `Tab` | answer the question about the clock |
| `P` | project: choose, make, all |
| `x` | to the trash |
| `u`, `Ctrl-R` | undo, redo |

While a question of chapter 6.3 is on the screen, `k` and `d` would be ambiguous. The
question therefore takes keys only after `Tab`, and the line then says so.

The mouse chooses with a click, opens with a double click, and moves cards by dragging, to
another column or to a place in one; a line shows where. The views, the keys on the last
line, menus and questions can be clicked, and the wheel moves the choice.

## 11. Settings

`~/.config/dcboard/config`, read and written with `dckit.h`. The theme, colors, mouse and
ASCII come from the shared settings of the dc programs unless set here.

| Key | Meaning | Default |
|---|---|---|
| `board` | the folder of the board | – |
| `log` | name of the time log of this machine, when it is made | `USER-HOST` |
| `auto_clock` | a card that comes to a `clock` column starts the clock | `no` |
| `away` | minutes of silence before a question, 0 = never; at least 5 | `30` |
| `long_entry` | hours after which an entry is asked about, 0 = never | `10` |
| `day_start` | when a day changes | `04:00` |
| `day_hours` | the length of `1d` in an estimate | `7.5` |
| `done_days` | how old tasks the done column shows | `14` |
| `editor` | command for the text | chapter 9.3 |
| `mouse` | `off` leaves it to the terminal | shared |
| `theme` | theme of this program | shared |

A board that somebody else made cannot set any of these. In particular, `editor` is never
read from a board, as it runs a command.

## 12. Command line

```
dcboard [--board DIR] [PROJECT | TASK]     opens the board or a task

dcboard project [KEY [NAME]]               the projects, or a new one
dcboard add [-p PROJECT] [-c COLUMN] [--due D] [--estimate E] [--priority P]
            [--tag T]... TITLE
dcboard move TASK COLUMN [--top|--bottom]
dcboard start TASK [NOTE]
dcboard stop [--at 16:30]                  the latest such time that has been
dcboard log TASK [DAY] TIME [NOTE]         adds time: 45m, 9:00-10:15, yesterday 13-14:30,
                                           mon 22-1, 23.12. 9-10, 11:30-now
dcboard list [-p PROJECT] [FILTER...] [--all] [--json]
dcboard show TASK [--json]
dcboard status [--json]                    the clock; for a prompt or a status bar
dcboard report [-p PROJECT] [--week|--last-week|--month|--year|--from D [--to D]]
               [--by project|task|tag|day|log] [--round 15m] [--csv|--json]
dcboard check                              what is wrong in the files; changes nothing
dcboard renumber FILE                      chapter 8
```

- `--board DIR` and `--color auto|always|never` go with every command.
- `add` prints the key of the new task and nothing else, so it can be used in a script.
- A command follows the same rules as the screen: `move SPARK-42 done` stops its clock.
- A task can be given as `42` if there is one project or `-p` says which.
- `status` prints `SPARK-42 1:24 Mouse lock in the arena`, or nothing when no clock runs.
- `45m` ends now. A day needs both times, as dcboard does not invent one. Time that has not
  been yet is refused, and time that was recorded already is added but told about.
- `report` shows this week by task if not told otherwise.
- Exit codes: 0 done, 1 failed, 2 wrong usage, 3 not found (also `status` without a clock).
- CSV has the columns `date,project,task,title,log,from,to,minutes,note`, one entry on a
  row, or two if it goes over the start of a day, quoted as RFC 4180 says. The minutes are
  rounded to the nearest. With `--round` there is a row for each task and day instead, and
  no log, times or notes. `to` is empty while the clock runs. JSON has times in ISO 8601 and lengths in seconds.

## 13. Architecture

```
 projects/*/*.md ─► task.c ──┐
 projects/*/project ─────────┼─► board.c ─► model in memory ─► ui.c ─► screen.c
 time/*.log ──────► tlog.c ──┘      ▲            │
                                    │            └─► show.c, report.c (commands)
 inotify ───────────► watch.c ──────┘

 keys ─► input.c ─► ui.c ────┐
 commands ─► main.c ─────────┴─► act.c ─► clock.c, undo.c ─► store.c ─► files
```

`act.c` has every action that changes something, one function for each. The screen and the
command line both call it, so they cannot behave differently. `store.c` is the only module
that writes to a board.

| Module | Origin | Purpose | Lines, estimate |
|---|---|---|---|
| `terminal.c` `input.c` `util.c` `utf8.c` `theme.c` `clip.c` | dcnotes | terminal, keys, mouse, text, themes | 1,500, copied |
| `paint.c` `show.c` | new | colors and what the commands print | 700 |
| `me.c` | new | own settings, the place of the board, the log of this machine | 200 |
| `screen.c` | new | a grid of cells, only changes are sent | 230 |
| `task.c` | new | frontmatter: reading, replacing one line, checklist | 450 |
| `tlog.c` | new | the log: reading, records, entries | 350 |
| `when.c` | new | dates, lengths, what the user types, weeks, days | 400 |
| `board.c` | new | model, order, ranks, filter | 500 |
| `store.c` | new | locks, atomic saves, comparison, trash | 400 |
| `act.c` `undo.c` | new | actions and taking them back | 500 |
| `clock.c` | new | rules of the clock, `now` | 270 |
| `away.c` | new | signs that a clock was forgotten | 120 |
| `report.c` | new | sums by day, task, tag; CSV and JSON | 400 |
| `watch.c` | new | inotify | 65 |
| `ui.c` | new | the loop, all views, input, menus, questions, the mouse, help | 3,100 |
| `cli.c` `main.c` | new | commands, settings, the loop | 700 |

That is about 8,000 new lines. The copied modules are as they are in dcnotes, because the dc
programs have no shared library; `dckit.h` is kept up to date with `dcinstall --sync`.

`when.c`, `task.c`, `tlog.c`, `report.c` and the rank code do not read the clock, the
environment or files. They get the time and the bytes as parameters, so tests are exact.

The Makefile has the targets of dcnotes: `release`, `debug`, `test`, `fuzz`, `bench`,
`install`, `uninstall`, and also `static`.

### 13.1 Threat model

A board may come from somebody else through git, so its files are not trusted.

| Threat | Protection |
|---|---|
| Control characters in a title or a note move the cursor or change the clipboard | Everything from a file goes through one function that replaces C0, C1 and direction marks |
| A board runs a command | Nothing in a board is run. The editor is from the user's own settings and environment |
| `status: ../../x` or a project named `..` | File names are made only from checked keys and numbers, and opened with `openat` and `O_NOFOLLOW` |
| Huge or broken files | Limits of size and count, and fuzzing of the parsers |
| A formula in CSV (`=HYPERLINK(…)`) runs in a spreadsheet | A text cell that begins with `=`, `+`, `-`, `@`, tab or CR gets `'` before it |
| Others on the machine read what you do | New folders are 0700 and files 0600; existing permissions are kept |

## 14. Order of work

Each phase ends in something that works, with its tests.

| Phase | Contents | Done when |
|---|---|---|
| 1. Files ✓ | `task.c` `tlog.c` `when.c` `board.c` `store.c`, commands `project` `add` `list` `show` `move` `check`, colors | Tasks can be handled from the shell; the crash and fuzz tests pass |
| 2. Clock ✓ | `act.c` `clock.c`, commands `start` `stop` `log` `status` `report` | A week can be recorded and reported without the screen |
| 3. Board ✓ | the loop, board and task views, new task, moving, undo, editor, themes | It replaces the shell in daily use |
| 4. Time on screen ✓ | week and report views, correcting entries, questions of chapter 6.3 | A forgotten clock can be put right without an editor |
| 5. Finish ✓ | list, filters, mouse, help, inotify, manual page, README, screenshots | Version 0.1; it is added to dcinstall and dcos |

The file formats are settled in phase 1. After phase 2 they are used for real for a week
before the views are made, as changing them later is expensive.

After version 0.1, in this order:

1. **dcos** ✓**:** the running task is on its panel since dcos 0.25, read from `now`.
2. **git:** `repo = PATH` for a project in the user's own settings. Commits that mention
   `SPARK-42` are shown in the task. `git log` is run directly, not through a shell.
3. **dcnotes:** `[[note]]` in a task opens it in dcnotes.
4. **Jira:** `dcboard import FILE.csv`, first showing what would be made.
5. **History:** time in each column, from `move` records.

## 15. Testing

| What | How |
|---|---|
| Frontmatter | Tables of input and output; every byte that was not to change is compared |
| Ranks | 100,000 random moves: the order is always right, and one file is written for each except when the column is ranked again |
| Log | Random records against a simple model; a file cut at every byte must give all the whole records before the cut |
| Time | Both changes of daylight saving, weeks 52, 53 and 1, 29 February, an entry over `day_start`, travel between offsets |
| Clock | Time, sleep, boot id and silence are given by the test, so every row of 6.1 and 6.3 is tested without waiting |
| Crash | The process is killed before and after each system call that writes; `check` must find no errors, no task may be missing, and the same command must work afterwards |
| Several at once | 8 processes add and move tasks at the same time: no number twice, no lost change |
| Full disk | `ENOSPC` from each write is told to the user, and the old file is whole |
| git | Real merges of every row in chapter 8 |
| Screen | `ui.py` runs the program in a pseudo terminal and reads its screen. Random keys: what was sent is the same as a whole new screen, and undoing everything gives every file its old bytes. Killed at each write of a move, undo, redo and trash |
| The optimizer | The commands, the clock and the screen also with the flags of the release. The test build fills variables that were not set |
| Fuzzing | Task, project and log parsers, with the sanitizers |
| Speed | `make bench` makes a board of 2,000 tasks and 50,000 log lines and measures the targets of chapter 1 |

The independent groups run at the same time, so `make -j8 test` takes about a minute.

## 16. Risks and open questions

| Risk | What is done about it |
|---|---|
| The question about silence is asked too often and becomes a nuisance | To be seen in real use after phase 4. If more than a few a day are wrong, `away` is off by default |
| `st_atime` of terminals does not tell what is expected in tmux, WSL or containers | Tried in tmux and WSL at the start of phase 4: a key changes it within 8 s, and output does not. Containers are not tried. Sleep and restart do not depend on it |
| Sleep is not seen in a virtual machine or WSL, where the host sleeps | The time of day is compared with `CLOCK_MONOTONIC`, which covers both. Tested with given times, not yet with a real sleep. Setting the clock forward by hand looks the same |
| `flock` does not work on every network disk | `check` tries it and warns. Files stay whole without it, but numbers may be given twice |
| The scope grows towards Jira | The third column of the table in chapter 1 |

**Decisions to confirm.** The plan assumes the first choice for each:

1. **Moving a card does not start the clock** (decided in 0.4.0). `auto_clock = yes` does it.
2. **One clock at a time.** Several would make days longer than they were.
3. **The interface is in English,** as in the other dc programs. The week begins on Monday,
   and dates can be typed as `30.12.` too.
4. **`1d` is 7.5 hours** in an estimate.
5. **No text editor inside.** Taking the one of dcnotes would add about 2,300 lines.
