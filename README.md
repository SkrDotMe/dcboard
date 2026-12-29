# dcboard

A task board with a clock for the Linux terminal: projects, numbered tasks, columns, estimates and reports, for one person. `Space` starts the clock for a task, and it stops by itself when the card moves on from *In progress*.

![The board of a project: four columns of cards, and the clock of the running task at the top right](docs/board.png)

Tasks are plain Markdown files and time is a plain text log, so a board can be in git and read by anything. The program is a C binary of about 250 KiB that needs only libc. It also works over SSH.

```bash
make
./dcboard project GARDEN "The garden"
./dcboard add "Order seeds for the spring"
./dcboard
```

To install into `/usr/local` with the manual page (`PREFIX=` picks another place):

```bash
sudo make install
```

Building needs gcc and make. The program runs on Linux only.

## Starting

```bash
dcboard                # the board on the screen
dcboard GARDEN         # one project
dcboard GARDEN-2       # one task
```

At the first start there is no board, so dcboard asks for its name and a short name for its tasks, such as `GARDEN` for GARDEN-1. Nothing is written before the last `Enter`.

![The first start: the name The garden is typed, and GARDEN is suggested as the short name](docs/first.png)

Then it opens the new board and tells the basic keys:

![The new board, and over it a small window with the basic keys](docs/basics.png)

The board is the first of these:

1. the folder of `--board DIR`
2. the folder in the `$DCBOARD_DIR` variable
3. a folder `.dcboard` in the current folder or above it, so a repository can carry its board
4. the `board` setting
5. `~/.local/share/dcboard` (or `$XDG_DATA_HOME/dcboard`), which is made on first use

If a folder that you named is not there, the program says so and does not open another board.

## Keys

**`?` shows all keys, and `m` opens a menu of what can be done.** Everything on the last line can be clicked too.

| Key | Action | Key | Action |
| --- | --- | --- | --- |
| `1` `2` `3` `4` `5` | Board, list, week, report, today | `Enter` `Esc` | Open, back |
| arrows or `h` `j` `k` `l` | Choose | `n` | New task in this column |
| `H` `L` or `Shift-←` `→` | Move to another column | `J` `K` or `Shift-↓` `↑` | Move in the column |
| `Space` | Start or stop the clock | `a` | Add time afterwards |
| `p` | Priority | `d` | Due date: `30.12.`, `fri`, `+3d` |
| `g` | Estimate: `45m`, `3h`, `2d` | `#` | Tags |
| `e` | Edit the text in an editor | `x` | To the trash |
| `/` | Find | `o` | Another order of the list |
| `u` `Ctrl-R` | Undo, redo | `P` | Choose or make a project |
| `t` | Theme | `r` | Read the board again |
| `Tab` | Answer a question about the clock | `q` | Quit |

The mouse chooses with a click, opens with a double click and drags cards. Hold `Shift` to select text as usual, or set `mouse = off`.

`Enter` opens a task with its fields, checklist, time and moves. `Enter` on a row changes it:

![A task: title, status, priority, tags, due date and estimate, a checklist, and the time recorded for it](docs/task.png)

The board shows the tasks finished in the last 14 days. The list has all of them:

![The list by priority, with the status, due date and time of each task](docs/list.png)

### Today

`5` shows what there is to do today in all projects: what is late, due today, in progress and done today. The last column is the time of today, and its total is at the top. The keys for a task work here too, such as `Space` for the clock, `H` `L` to move it and `d` for a new due date.

![Today: tasks of two projects under the headings Late, Due today, In progress and Done today, with the time of each](docs/today.png)

### Finding

`/` filters the board and the list while you type. `Enter` keeps the filter and `Esc` shows everything again. The same words work in `dcboard list`.

![The board while #wood is typed: only the cards with that tag are left](docs/find.png)

| Word | Finds |
| --- | --- |
| `seeds` | in the key, title, tags or text, without regard to case |
| `-seeds` | those without it; `-` also goes before the others |
| `#wood` | a tag |
| `@review` | a column |
| `!high` | this priority or a higher one |
| `due:late` `due:today` `due:week` `due:none` | by due date |

## Time

There is one clock. `Space` starts and stops it for any task, and it stops when its task moves to a column such as *Review* or *Done*. Moving a card never starts it, unless you set `auto_clock = yes`: then a card that comes to *In progress* starts the clock.

![The week: a row for each task, a column for each day, and the time of each task against its estimate](docs/week.png)

In the week view `Enter` opens a day, where every entry can be changed, dropped or given to another task. `!` marks a day where the same time is recorded twice, for example on two computers.

The report shows where the time went by project, task, tag, day or log, for a week, a month, a year or any two dates:

![The report of the week by task, with a bar for each](docs/report.png)

**A forgotten clock is asked about.** If you were away for half an hour, the machine slept or was turned off, or an entry has gone on for ten hours, a question comes to the bottom. `Tab` answers it: keep the time, drop it, give it to another task or edit it. Nothing is removed without an answer.

![A question at the bottom: Away 11:05-12:00, was it work on GARDEN-2?](docs/away.png)

## Commands

```bash
dcboard add -p GARDEN --due fri --estimate 2h --tag wood "Mend the gate"   # prints the key
dcboard move 5 doing               # a number is enough with one project
dcboard start 3 "a first look"      # the clock goes to another task
dcboard stop --at 16:30
dcboard log 5 yesterday 13-14:30 "the lower hinge"
dcboard list '#wood' '!high'
dcboard status                     # GARDEN-5 1:24 Mend the gate; for a prompt or a status bar
dcboard report --month --by tag
dcboard report --last-week --round 15m --csv
dcboard check                      # exit status 1 if something is wrong
```

`list`, `show`, `status` and `report` have `--json`. `dcboard --help` has the rest, and so does the manual page, `man dcboard`.

## Files

```
~/.local/share/dcboard/
  projects/GARDEN/project        name, columns, limits
  projects/GARDEN/GARDEN-5.md    a task
  projects/GARDEN/trash/         tasks that were removed
  time/sam-laptop-5e0b.log       the time recorded on this machine
```

A task is Markdown with a few fields at the top. A file made by hand needs only a title:

```markdown
---
title: Mend the gate
status: doing
priority: urgent
tags: [wood]
due: 2026-12-28
estimate: 2h
---
- [x] buy a hinge
- [ ] paint
```

dcboard changes only the line that has to change. Unknown fields, comments and the text stay as they are.

The columns of a project are in its file `project`:

```ini
name = The garden
columns = backlog doing review done
title.doing = In progress
limit.doing = 3
clock = doing
done = done
color = 3
```

### A board in git

dcboard does not run git, but its files are made to be merged: a file for each task, and a time log for each person and machine. If both sides made a task with the same number, keep both as files of their own and give one of them the next free number. Its time follows:

```bash
dcboard renumber projects/GARDEN/theirs.md
```

## Settings

The file `~/.config/dcboard/config`, with lines of the form `key = value`:

| Key | Meaning | Default |
| --- | --- | --- |
| `board` | Folder of the board | `~/.local/share/dcboard` |
| `auto_clock` | `yes`: a card that comes to *In progress* starts the clock | `no` |
| `away` | Minutes of silence before a question, at least 5; `0` = never | `30` |
| `long_entry` | Hours after which a running entry is asked about; `0` = never | `10` |
| `day_start` | When a day changes | `04:00` |
| `day_hours` | Length of `1d` in an estimate | `7.5` |
| `done_days` | How many days a finished task stays on the board | `14` |
| `editor` | Command for the text; else `$VISUAL`, `$EDITOR`, dcedit or vi | – |
| `mouse` | `off` leaves the mouse to the terminal | on |
| `log` | Name of the time log, when it is made | user and host |
| `theme` | The name of a theme | shared |

A board cannot set any of these, as it may come from somebody else.

### Themes

![The board in six themes: nord, gruvbox, dracula, paper, catppuccin and forest](docs/themes.png)

The themes are those of the other dc programs, and `t` shows each at once. `Enter` keeps one for dcboard, and `s` makes it the theme of all dc programs. The shared settings are in `~/.config/dc/config`: `theme`, `background`, `color`, `mouse` and `ascii`. No meaning depends on color alone, and `NO_COLOR` is followed.

## Data safety

- Saving is atomic: a file is always either entirely old or entirely new. The time log is only added to.
- Several programs can change the board at the same time. What others change comes to the screen by itself.
- `u` takes back the last 100 actions of the session, but never writes over what somebody else has changed since.
- Nothing is deleted for good. `x` moves a task to the folder `trash`, from where it can be moved back by hand.
- Nothing in a board is run, and its texts cannot control the terminal.

## Limitations

- Silence is noticed only while dcboard is open on the screen. Sleep and turning off are noticed the next time it is opened.
- On network disks changes from outside may not come by themselves; `r` reads them. Locks do not work on every such disk, and `dcboard check` tells about it.
- Making a project and the answer "keep" cannot be undone with `u`.
- The text of a task is edited in an editor of your own, not in dcboard.

The program has been tested on WSL2. The sleep of a real machine, a power failure and network drives have not been tested.

## Development

```bash
make debug              # ASan and UBSan
make -j8 -k test        # units, commands, crashes at each write, random keys in a pseudo-terminal
make bench              # 2,000 tasks and 50,000 lines of log
make static             # one file without libc
```

The tests also need Python 3 and git. [DESIGN.md](DESIGN.md) tells how the files and the program work, and why.

## License

MIT, see [LICENSE](LICENSE).
