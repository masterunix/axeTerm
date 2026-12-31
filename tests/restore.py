#!/usr/bin/env python3
"""restore.py <build folder> <scenario>: ends a real axeTerm in some way, starts the next one and
looks at what came back. Everything happens in a folder of its own, without showing a window."""
import hashlib, json, os, re, resource, shutil, signal, socket, struct, subprocess, sys, tempfile, threading, time, zlib

BUILD = os.path.abspath(sys.argv[1])
# Some desktops tell of every program that crashes. A limit of one byte is Linux's way to let it end in silence.
most = resource.getrlimit(resource.RLIMIT_CORE)[1]
resource.setrlimit(resource.RLIMIT_CORE, (1 if most == resource.RLIM_INFINITY else min(1, most), most))


class World:
    def __init__(self, config=""):
        self.dir = tempfile.mkdtemp(prefix="axr-")
        self.home, self.run_, self.work = (os.path.join(self.dir, d) for d in ("home", "run", "work"))
        for d in (self.home, self.run_, self.work):
            os.mkdir(d, 0o700)
        with open(self.home + "/config", "w") as f:
            f.write("api = true\nconfirm-close = false\nundo-timeout = 0\nrestore-at-once = false\n" + config)
        with open(self.home + "/.bashrc", "w") as f:
            f.write("PS1='box$ '\n")
        self.env = {k: v for k, v in os.environ.items() if not k.startswith(("AXETERM", "XDG", "HYPR", "WAYLAND", "TMUX", "CLAUDE", "CODEX", "LD_", "DBUS", "DISPLAY", "SWAY"))}
        self.env.update(HOME=self.home, SHELL="/bin/bash", XDG_RUNTIME_DIR=self.run_, XDG_STATE_HOME=self.dir + "/state", QT_QPA_PLATFORM="offscreen",
                        QSG_RHI_BACKEND="null", QT_FORCE_STDERR_LOGGING="1", DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent",  # nothing of this may reach the desktop
                        QT_NO_XDG_DESKTOP_PORTAL="1", PATH="/usr/bin:/bin:/usr/local/bin")
        self.sessions = self.dir + "/state/axeterm/sessions"
        self.started = []

    def start(self, *args, before=None):
        main = self.run_ + "/axeterm.sock"
        taken = self.answers(main)
        p = subprocess.Popen([BUILD + "/axeterm", "--config", self.home + "/config", *args], env=self.env, cwd="/", stdin=subprocess.DEVNULL, preexec_fn=before)
        self.started.append(p)
        path = f"{main}-{p.pid}" if taken else main
        self.wait(lambda: self.answers(path), "a socket")
        t = Term(self, p, path)
        self.wait(lambda: t.answer("list") is not None, "an answer")
        return t

    def run(self, *args):
        """axeterm as a command: what it says, and how it ends."""
        return subprocess.run([BUILD + "/axeterm", *args, "--config", self.home + "/config"], env=self.env, cwd="/", stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=15)

    def sockets(self):
        return [self.run_ + "/" + f for f in os.listdir(self.run_) if f.startswith("axeterm.sock")]

    def answers(self, path):
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.connect(path)
                return True
        except OSError:
            return False

    def wait(self, f, what, secs=12):
        end = time.time() + secs
        while time.time() < end:
            got = f()
            if got:
                return got
            time.sleep(0.05)
        raise AssertionError("waited in vain for " + what)

    def end(self):
        for p in self.started:
            if p.poll() is None:
                p.kill()
        # What a restart started, keepers and programs: all have our folder in their environment.
        for pid in filter(str.isdigit, os.listdir("/proc") if os.path.isdir("/proc") else []):
            try:
                with open(f"/proc/{pid}/environ", "rb") as f:
                    if self.dir.encode() in f.read() and int(pid) != os.getpid():
                        os.kill(int(pid), signal.SIGKILL)
            except (OSError, ValueError):
                pass
        shutil.rmtree(self.dir, ignore_errors=True)


class Term:
    def __init__(self, world, process, path):
        self.w, self.p, self.path = world, process, path

    def answer(self, method, **params):
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(5)
                s.connect(self.path)
                s.sendall(json.dumps({"id": 1, "method": method, "params": params}).encode() + b"\n")
                got = b""
                while not got.endswith(b"\n"):
                    b = s.recv(65536)
                    if not b:
                        return None
                    got += b
            return json.loads(got).get("result")
        except OSError:
            return None

    def panes(self):
        r = self.answer("list")
        return r.get("panes", []) if isinstance(r, dict) else r or []

    def windows(self):
        r = self.answer("list")
        return r.get("windows", []) if isinstance(r, dict) else []

    def text(self, pane):
        return (self.answer("text", pane=pane) or {}).get("text", "")

    def act(self, what, pane=None):
        assert self.answer("action", action=what, **({"pane": pane} if pane else {})) is not None, what
        time.sleep(0.1)

    def send(self, text, pane):
        self.answer("send", text=text, pane=pane)

    def first(self):
        pane = self.w.wait(lambda: self.panes(), "a pane")[0]["pane"]
        self.shows("box$", pane)
        return pane

    def stop(self, pane):
        """Ctrl+C, again if it came just when the shell was busy starting something."""
        def back():
            self.send("\x03", pane)
            time.sleep(0.3)
            return self.text(pane).rstrip().endswith("box$")
        self.w.wait(back, "the prompt")

    def shows(self, text, pane, secs=12):
        try:
            self.w.wait(lambda: text in self.text(pane), repr(text), secs)
        except AssertionError as e:
            raise AssertionError(f"{e}, but there was:\n{self.text(pane)}")

    def ends(self, how=None):
        if how:
            self.p.send_signal(how)
        self.p.wait(10)

    def saved(self):
        """What is on the screen has reached the disk: it does a moment after the last output."""
        time.sleep(2.5)


def cat(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


# ---- scenarios ----------------------------------------------------------------------

def quitting(w):
    """Tabs, splits, folders, text, marks; a program that ran is typed again but not started."""
    a = w.start()
    one = a.first()
    a.send(f"cd {w.work}; echo first-text; printf '\\033[31mred\\033[0m'; echo; false\r", one)
    a.shows("\nfirst-text\n", one)  # printed, not only typed
    a.w.wait(lambda: a.text(one).rstrip().endswith("box$"), "the prompt")
    a.act("split_right")
    a.act("new_tab")
    a.act("group_tab:pair")
    three = [p["pane"] for p in a.panes()]
    assert len(three) == 3, three
    last = a.w.wait(lambda: [p for p in three if p != one and "box$" in a.text(p)], "prompts")[-1]
    a.send(f"sleep 1000 # {w.dir}\r", last)
    a.shows("sleep 1000", last)
    time.sleep(0.5)
    a.act("quit")
    a.ends()
    b = w.start("--working-directory=" + w.home)  # as desktops do
    b.w.wait(lambda: len(b.panes()) == 3, "three panes")
    assert {p["pane"] for p in b.panes()} == set(three), "other numbers"
    b.shows("first-text", one)
    b.shows("restored, last seen", one)
    assert b.text(one).count("box$ cd ") == 1, b.text(one)
    folder = [p for p in b.panes() if p["pane"] == one][0]["folder"]
    assert os.path.realpath(folder) == os.path.realpath(w.work), folder
    b.shows("restored", last)
    b.w.wait(lambda: b.text(last).split("last seen")[-1].count("sleep 1000") == 1, "the command to be there again")
    time.sleep(0.5)
    p = [p for p in b.panes() if p["pane"] == last][0]
    assert p["process"] != "sleep", p
    # And once more: no pile of prompts and notes
    b.act("quit")
    b.ends()
    c = w.start()
    c.shows("first-text", one)
    time.sleep(0.5)
    assert c.text(one).count("restored, last seen") == 1, c.text(one)
    c.send("echo still-$((40+2))\r", one)
    c.shows("still-42", one)


HALVES = r"""
import hashlib, os, select, sys, termios, time, tty
n, place = int(sys.argv[1]), sys.argv[2]
out = sys.stdout.buffer
halves = [(b"one \x1b[38;2;10;20", b"0;30mtwo\x1b[0m"), (b"one caf\xc3", b"\xa9 two"), (b"one \x1b]0;first ha", b"lf\x07two"), (b"one \x1b", b"]0;another\x07two"),
          (b"one \x1b]1337;File=inline=1:AAAA", b"BBBB\x07two"), (b"one \x1b_Ga=T,f=24,s=1,v=1,q=2;AA", b"AA\x1b\\two")]
def wait(name):
    while not os.path.exists(f"{place}/{name}"): time.sleep(0.05)
def say(name, text=""):
    with open(f"{place}/{name}.part", "w") as f: f.write(text)
    os.rename(f"{place}/{name}.part", f"{place}/{name}")
if n < len(halves):
    out.write(b"\r\n" + halves[n][0]); out.flush()
    say(f"half{n}"); wait("go")
    out.write(halves[n][1] + b"\r\n"); out.flush()
    say(f"whole{n}")
else:  # it does not read yet, while somebody pastes a lot
    tty.setraw(0)
    say(f"half{n}"); wait("go")
    got = b""
    while select.select([0], [], [], 3)[0]: got += os.read(0, 65536)
    say("got", f"{len(got)} {hashlib.md5(got).hexdigest()}")
time.sleep(100)
"""


def inTheMiddle(w):
    """A restart may come in the middle of a code, of a character or of a long paste. The rest of it is taken for what it is, and nothing is missing."""
    a = w.start()
    one = a.first()
    with open(w.dir + "/halves.py", "w") as f:
        f.write(HALVES)
    panes = [one]
    for _ in range(6):
        a.act("new_tab")
        panes += a.w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in panes], "a new tab")
    for n, pane in enumerate(panes):
        a.shows("box$", pane)
        a.send(f"python3 {w.dir}/halves.py {n} {w.dir}\r", pane)
    w.wait(lambda: all(os.path.exists(f"{w.dir}/half{n}") for n in range(7)), "all halves")
    much = "".join(f"line {i} of much text\n" for i in range(9000))
    a.send(much, panes[6])
    time.sleep(1)
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    w.wait(lambda: len(b.panes()) == 7, "all panes")
    time.sleep(0.5)
    open(w.dir + "/go", "w").close()
    w.wait(lambda: all(os.path.exists(f"{w.dir}/whole{n}") for n in range(6)), "the other halves")
    time.sleep(0.5)
    for n, pane in enumerate(panes[:6]):
        text = b.text(pane).split(f"halves.py {n} ")[-1].split("\n", 1)[-1]
        assert {1: "one café two", 5: "one  two"}.get(n, "one two") in text and "0;30m" not in text, (n, text)  # the picture takes a cell
    titles = {p["pane"]: p["title"] for p in b.panes()}
    assert titles[panes[2]] == "first half" and titles[panes[3]] == "another", titles
    w.wait(lambda: cat(w.dir + "/got"), "the end of the paste", 20)
    want = much.encode()
    assert cat(w.dir + "/got") == f"{len(want)} {hashlib.md5(want).hexdigest()}", (cat(w.dir + "/got"), len(want))


def signsStay(w):
    """What a tab shows is as it was: an agent that waits for you, one whose end you have seen, a command that failed in the background. None of it is told as news again."""
    os.mkdir(w.home + "/bin")
    with open(w.home + "/bin/notify-send", "w") as f:
        f.write(f"#!/bin/sh\necho \"$*\" >> {w.dir}/told\n")
    os.chmod(w.home + "/bin/notify-send", 0o755)
    w.env["PATH"] = w.home + "/bin:" + w.env["PATH"]
    a = w.start()
    panes = [a.first()]
    for _ in range(6):
        a.act("new_tab")
        panes += w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in panes], "a tab")
        a.shows("box$", panes[-1])
    a.act("goto_tab:1")
    for n, what in ((1, "state=blocked"), (2, "state=done"), (3, "state=done")):
        a.send(f"printf '\\033]7501;{what}:app=claude-code\\007'; sleep 100\r", panes[n])
    def hook(**e):
        env = dict(w.env, AXETERM_PANE=panes[4], AXETERM_SOCKET=a.path)
        subprocess.run([BUILD + "/axectl", "hook", "claude"], env=env, input=json.dumps(e), text=True, timeout=10)
    a.send("sleep 101\r", panes[4])
    time.sleep(0.7)
    hook(hook_event_name="UserPromptSubmit", prompt="Fix the tabs", session_id="chat-1")
    hook(hook_event_name="PermissionRequest", tool_name="Bash", tool_input={"description": "Delete it"})
    a.act("goto_tab:4")  # and so this one has been seen
    time.sleep(0.5)
    a.act("goto_tab:6")
    a.send("sleep 0.5; false\r", panes[5])
    a.act("goto_tab:1")
    def signs(t):
        by = {p["pane"]: p.get("agent") or {} for p in t.panes()}
        news = [x["news"] for x in t.answer("windows")["windows"][0]["tabs"]]
        return [(by[p].get("state"), by[p].get("unseen"), by[p].get("task"), by[p].get("since"), n) for p, n in zip(panes, news)]
    w.wait(lambda: signs(a)[5][4] == "failed", "the command that fails")
    time.sleep(1)
    was = signs(a)
    assert [x[0] for x in was] == [None, "waiting", "done", "done", "waiting", None, None] and [x[1] for x in was[1:5]] == [True, True, False, True] and was[4][2] == "Fix the tabs", was
    assert "waits for you" in cat(w.dir + "/told"), cat(w.dir + "/told")  # when it was news
    b = a
    for how in ("restart", "crash"):
        time.sleep(2.5)
        with open(w.dir + "/told", "w"):
            pass
        if how == "restart":
            b.act("restart_axeterm")
            b.ends()
            w.wait(lambda: w.answers(a.path), "the next one", 15)
            b = Term(w, None, a.path)
        else:
            for p in filter(str.isdigit, os.listdir("/proc")):
                if "--adopt" in cat(f"/proc/{p}/cmdline") and w.dir in cat(f"/proc/{p}/cmdline"):
                    os.kill(int(p), signal.SIGKILL)
            w.wait(lambda: not w.answers(a.path), "its end")
            b = w.start()
        w.wait(lambda: len(b.panes()) == 7, "all tabs")
        time.sleep(2)
        assert signs(b) == was, f"after a {how}:\n{was}\n{signs(b)}"
        assert not cat(w.dir + "/told"), cat(w.dir + "/told")


def noRoomForThreads(w):
    """When the system has no room for another process or thread, as when a program runs wild, axeTerm still answers, and goes on as usual once there is."""
    a = w.start()
    one = a.first()
    a.saved()
    was = resource.prlimit(a.p.pid, resource.RLIMIT_NPROC)
    for n in range(2):
        resource.prlimit(a.p.pid, resource.RLIMIT_NPROC, (1, was[1]))
        a.send(f"echo tight-{n}-$((40+2))\r", one)
        a.shows(f"tight-{n}-42", one)
        time.sleep(3)  # it is time to write that down
        a.answer("action", action="new_tab")
        w.wait(lambda: a.answer("list") is not None, "an answer", 8)
        resource.prlimit(a.p.pid, resource.RLIMIT_NPROC, was)
        a.answer("action", action="new_tab")
        w.wait(lambda: any("box$" in a.text(p["pane"]) for p in a.panes() if p["pane"] != one), "a new shell")
    a.send("echo afterwards-$((40+2))\r", one)
    a.shows("afterwards-42", one)
    a.saved()
    a.ends(signal.SIGKILL)
    b = w.start()
    for text in ("tight-0-42", "tight-1-42", "afterwards-42"):
        b.shows(text, one)


def crashing(w, how=signal.SIGKILL):
    """The programs go on, and the next axeTerm shows them."""
    a = w.start()
    one = a.first()
    a.send("echo before-it; export KEPT=yes\r", one)
    a.shows("before-it", one)
    a.act("split_down")
    two = [p["pane"] for p in a.panes() if p["pane"] != one][0]
    a.shows("box$", two)
    a.send(f"i=0; while sleep 0.1; do i=$((i+1)); echo $i > {w.dir}/count; done\r", two)
    w.wait(lambda: cat(w.dir + "/count"), "the loop")
    a.saved()
    a.ends(how)
    was = int(cat(w.dir + "/count") or 0)
    w.wait(lambda: int(cat(w.dir + "/count") or 0) > was + 3, "the loop to go on alone")
    b = w.start("--working-directory=" + w.home)
    w.wait(lambda: len(b.panes()) == 2, "both panes")
    b.shows("before-it", one)
    assert "restored" not in b.text(one), b.text(one)
    b.send("echo kept-$KEPT\r", one)
    b.shows("kept-yes", one)  # the same shell
    was = int(cat(w.dir + "/count") or 0)
    w.wait(lambda: int(cat(w.dir + "/count") or 0) > was + 3, "the loop to go on")
    b.stop(two)
    b.send("echo i-is-$((i > 5))\r", two)
    b.shows("i-is-1", two)
    # Ending well ends them, too
    b.send(f"while sleep 0.1; do echo x >> {w.dir}/more; done\r", two)
    w.wait(lambda: cat(w.dir + "/more"), "the second loop")
    b.act("quit")
    b.ends()
    time.sleep(0.5)
    size = len(cat(w.dir + "/more"))
    time.sleep(0.6)
    assert len(cat(w.dir + "/more")) == size, "it still runs"
    assert not [f for f in os.listdir(w.run_) if "keep" in f], os.listdir(w.run_)


def crashingAtOnce(w):
    """Killed right after a pane was opened: its program is not lost."""
    a = w.start()
    one = a.first()
    a.saved()
    a.answer("action", action="split_right")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "the new pane")[0]
    a.send(f"while sleep 0.1; do echo x >> {w.dir}/loop; done\r", two)
    w.wait(lambda: cat(w.dir + "/loop"), "the loop")
    for d in os.listdir(w.sessions):  # as if there had been no time to write it down
        f = f"{w.sessions}/{d}/state.json"
        if os.path.exists(f):
            a.p.send_signal(signal.SIGSTOP)
            s = json.loads(cat(f))
            tree = s["windows"][0]["tabs"][0]["tree"]
            s["windows"][0]["tabs"][0]["tree"] = tree if "cwd" in tree else tree["a"]
            with open(f, "w") as out:
                json.dump(s, out)
    a.ends(signal.SIGKILL)
    b = w.start()
    w.wait(lambda: {p["pane"] for p in b.panes()} == {one, two}, "both panes")
    b.stop(two)
    b.send("echo here-$((1+1))\r", two)
    b.shows("here-2", two)


def backAtOnce(w):
    """After a crash the windows come back by themselves, with what runs in them. Not after a goodbye, a restart, or when somebody ended axeTerm."""
    with open(w.home + "/config", "a") as f:
        f.write("restore-at-once = true\n")
    there = lambda: list({tuple(p["pane"] for p in t.panes()): t for t in (Term(w, None, s) for s in w.sockets()) if t.panes()}.values())
    def count(what):  # axeTerms, not those that ended before they could begin
        return [p for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/cmdline").startswith(BUILD + "/axeterm") and w.home in cat(f"/proc/{p}/cmdline")] if what else []
    a = w.start()
    one = a.first()
    a.saved()
    a.ends(signal.SIGKILL)  # it has not lived for long: nobody knows whether the next one would
    time.sleep(2.5)
    assert not count(1), "back, although it might crash for ever"
    w.env["AXETERM_KEEP_SOON"] = "1"
    a = w.start()
    a.shows("box$", one)
    a.act("split_right")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "the split")[0]
    a.shows("box$", two)
    a.send("umask 027; umask; cat\r", one)
    w.wait(lambda: [p["process"] for p in a.panes() if p["pane"] == one] == ["cat"], "the program")
    a.saved()
    a.ends(signal.SIGKILL)
    w.wait(lambda: there(), "all of it, by itself", 20)
    b = there()[0]
    assert len(there()) == 1 and {p["pane"] for p in b.panes()} == {one, two}, b.panes()
    b.send("goes on\r", one)
    b.shows("goes on\ngoes on", one)
    # Nothing of the keeper sticks to what is started there: neither what it ignores nor its mask
    b.act("new_tab")
    three = w.wait(lambda: [p["pane"] for p in b.panes() if p["pane"] not in (one, two)], "a tab")[0]
    b.shows("box$", three)
    b.send("echo mask-$(umask); sleep 1000\r", three)
    b.shows("mask-0022", three)
    b.stop(three)
    b.saved()
    # Once more, and with SIGABRT as a crash has it
    pid = int(count(1)[0])
    os.kill(pid, signal.SIGABRT)
    w.wait(lambda: count(1) and count(1) != [str(pid)] and there(), "it again", 20)
    c = there()[0]
    assert {p["pane"] for p in c.panes()} == {one, two, three}
    # A restart brings one, not two
    c.act("restart_axeterm")
    time.sleep(3)
    w.wait(lambda: len(count(1)) == 1 and there(), "one", 10)
    # Ended on purpose
    os.kill(int(count(1)[0]), signal.SIGTERM)
    w.wait(lambda: not count(1), "its end")
    time.sleep(2.5)
    assert not count(1), "back after SIGTERM"
    d = w.start()
    w.wait(lambda: len(d.panes()) == 3, "all of them with the next start")
    d.shows("goes on", one)
    d.act("quit")
    d.ends()
    time.sleep(2)
    assert not count(1), "back after a goodbye"


def terminating(w):
    crashing(w, signal.SIGTERM)


def restarting(w):
    """The same with a request, twice, and with a full-screen program."""
    a = w.start()
    one = a.first()
    a.send("printf '\\033[?1049h\\033[2J\\033[5;5Hfull-screen'; read x; printf '\\033[?1049l'; echo got-$x-$$\r", one)
    a.shows("full-screen", one)
    pid = a.p.pid
    b = a
    for _ in range(2):
        old = b.p
        b.act("restart_axeterm")
        if hasattr(old, "wait"):
            old.wait(10)
        time.sleep(0.3)
        w.wait(lambda: w.answers(w.run_ + "/axeterm.sock"), "the next one", 15)
        b = Term(w, a.p, w.run_ + "/axeterm.sock")
        b.shows("full-screen", one)
    b.send("word\r", one)
    b.shows("got-word-", one)
    assert "printf" in b.text(one), "what was there before is gone:\n" + b.text(one)


def renewing(w):
    """axeterm --restart changes all of them over, whichever axeTerm they belong to."""
    ts = [w.start(), w.start()]
    names = [t.first() for t in ts]
    for n, t in zip(names, ts):
        t.send("export KEPT=$((40+2))\r", n)
    time.sleep(1)
    said = subprocess.run([BUILD + "/axeterm", "--restart"], env=w.env, capture_output=True, text=True, timeout=10).stdout
    assert "2 axeTerms" in said, said
    for t in ts:
        t.ends()
    def back():
        return {p["pane"]: Term(w, None, s) for s in w.sockets() if w.answers(s) for p in Term(w, None, s).panes()}
    w.wait(lambda: set(back()) == set(names), "both windows", 20)
    for n, t in back().items():
        t.send("echo kept-$KEPT\r", n)
        t.shows("kept-42", n)
    # They go over to the one that asks, though they were started from elsewhere: a package, and there is a newer one in the home folder
    other = w.dir + "/other"
    os.mkdir(other)
    for f in ("axeterm", "axectl"):
        shutil.copy2(f"{BUILD}/{f}", other)
    exes = lambda: sorted(os.readlink(f"/proc/{p}/exe") for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/comm").strip() == "axeterm" and w.dir in cat(f"/proc/{p}/environ"))
    assert exes() == [os.path.realpath(BUILD + "/axeterm")] * 2, exes()
    subprocess.run([other + "/axeterm", "--restart"], env=w.env, capture_output=True, text=True, timeout=10)
    w.wait(lambda: exes() == [os.path.realpath(other + "/axeterm")] * 2 and set(back()) == set(names), "both with the other one", 20)
    for n, t in back().items():
        t.send("echo again-$KEPT\r", n)
        t.shows("again-42", n)


def inAService(w):
    """systemd ends what is left in a service when its first process has ended, as after "systemd-run --user axeterm". What runs in axeTerm goes on all the same."""
    bus = f"unix:path=/run/user/{os.getuid()}/bus"
    real = {**w.env, "DBUS_SESSION_BUS_ADDRESS": bus, "XDG_RUNTIME_DIR": f"/run/user/{os.getuid()}"}
    def service(n, **env):
        """An axeTerm as the first process of a service, and how to talk to it"""
        known = set(w.sockets())
        name = f"{os.path.basename(w.dir)}-{n}"
        e = {**w.env, "DBUS_SESSION_BUS_ADDRESS": bus, **env}
        subprocess.run(["systemd-run", "--user", "--quiet", "--collect", "--unit=" + name, *(f"--setenv={k}={v}" for k, v in e.items() if "\n" not in v and not k.startswith("BASH_FUNC")), BUILD + "/axeterm", "--config", w.home + "/config"], env=real, check=True, timeout=10)
        w.wait(lambda: any(w.answers(s) for s in set(w.sockets()) - known), "a socket")
        t = Term(w, None, next(s for s in set(w.sockets()) - known if w.answers(s)))
        w.wait(t.panes, "a pane")
        return t
    def gone(pid):
        return not os.path.exists(f"/proc/{pid}") or cat(f"/proc/{pid}/stat").rsplit(")", 1)[-1].split()[:1] == ["Z"]
    if not shutil.which("systemd-run") or subprocess.run(["systemd-run", "--user", "--quiet", "--wait", "true"], env=real, capture_output=True, timeout=20).returncode:
        print("no systemd for users here")
        w.end()
        sys.exit(77)
    main = lambda t: struct.unpack("3i", _peer(t.path))[0]
    t = service("a")
    one, old = t.first(), main(t)
    t.send("KEPT=$((40+2)); sleep 1000 & echo started\r", one)
    t.shows("\nstarted", one)
    t.saved()
    t.act("restart_axeterm")
    w.wait(lambda: gone(old), "the old one to end")
    time.sleep(1)  # systemd takes a moment as well
    t = w.wait(lambda: next((x for s in w.sockets() if w.answers(s) for x in [Term(w, None, s)] if x.panes()), None), "the next one")
    t.send("echo restarted-$KEPT\r", one)
    t.shows("restarted-42", one)
    t.saved()
    # A crash
    old = main(t)
    os.kill(old, signal.SIGKILL)
    w.wait(lambda: gone(old), "the crash")
    time.sleep(1)
    w.env["DBUS_SESSION_BUS_ADDRESS"] = bus
    t = w.start()
    w.wait(lambda: any(p["pane"] == one for p in t.panes()), "the pane after the crash")
    t.send("echo crashed-$KEPT\r", one)
    t.shows("crashed-42", one)
    # One that is still in such a service, as an older one would be, gives its windows to us
    b = service("b", DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent")
    two, old = b.first(), main(b)
    b.send("KEPT=$((40+3))\r", two)
    b.saved()
    t.act("merge_windows")
    w.wait(lambda: any(p["pane"] == two for p in t.panes()), "its pane")
    w.wait(lambda: gone(old), "that one to end")
    time.sleep(1)
    t.send("echo merged-$KEPT\r", two)
    t.shows("merged-43", two)


def _peer(path):
    with socket.socket(socket.AF_UNIX) as s:
        s.connect(path)
        return s.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12)


def addresses(w):
    """An axeTerm answers where those before it did, as long as a program knows that address and no longer. However many it has, it is asked to restart once."""
    def owner(path):
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.connect(path)
                return struct.unpack("3i", s.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[0]
        except OSError:
            return 0
    def where():
        l = {}
        for s in w.sockets():
            if owner(s):
                l.setdefault(owner(s), set()).add(s)
        return l
    def having(pane):
        return next((t for t in (Term(w, None, s) for s in w.sockets()) if pane in [p["pane"] for p in t.panes()]), None)
    def renew(*panes):
        before = set(where())
        said = subprocess.run([BUILD + "/axeterm", "--restart"], env=w.env, capture_output=True, text=True, timeout=10).stdout
        assert "Asked 2 axeTerms" in said, said + str(where())
        w.wait(lambda: len(where()) == 2 and not before & set(where()) and all(map(having, panes)), "the next two", 20)
        time.sleep(0.3)
    def known(pane):
        t = having(pane)
        t.send("echo at-$AXETERM_SOCKET-\r", pane)
        t.shows(f"at-{w.run_}", pane)
        return t.text(pane).split("\nat-")[-1].split("-\n")[0].replace("\n", "")
    a, b = w.start(), w.start()
    one, two = a.first(), b.first()
    old = known(two)
    assert old == b.path, (old, b.path)
    for _ in range(3):
        renew(one, two)
        assert w.answers(old), where()
        assert sum(map(len, where().values())) <= 3, where()  # one of their own for each, and that one
    # Whoever knew it is gone
    t = having(two)
    t.act("new_tab")
    three = w.wait(lambda: [p["pane"] for p in t.panes() if p["pane"] not in (one, two)], "a new tab")[0]
    t.shows("box$", three)
    t.send("exit\r", two)
    w.wait(lambda: not having(two), "the end of the old one")
    renew(one, three)
    assert not w.answers(old), where()
    new = known(three)
    assert w.answers(new), (new, where())
    # As versions before 28 December 2026 wrote it down: nothing about who knows what
    def crash():
        time.sleep(2.5)
        os.kill(owner(having(three).path), signal.SIGKILL)
        w.wait(lambda: not having(three), "its end")
    crash()
    for d in os.listdir(w.sessions):
        f = f"{w.sessions}/{d}/state.json"
        if os.path.exists(f) and three in cat(f):
            r = json.loads(cat(f))
            r["windows"][0]["tabs"][0]["tree"].pop("address", None)
            r["sockets"] += [f"{w.run_}/axeterm.sock-{n}" for n in range(1, 9)]
            with open(f, "w") as out:
                json.dump(r, out)
    w.start()
    w.wait(lambda: having(three), "the third one")
    assert w.answers(new), (new, where())
    assert not [n for n in range(1, 9) if w.answers(f"{w.run_}/axeterm.sock-{n}")], where()
    # And when a window is not taken over by the next one, but asked for
    c = w.start()
    four = c.first()
    time.sleep(2.5)
    c.ends(signal.SIGKILL)
    having(one).act("reopen_window")
    w.wait(lambda: having(four), "its window")
    assert w.answers(c.path), (c.path, where())
    # Whatever a record says, only sockets are taken away
    with open(w.dir + "/notes", "w") as f:
        f.write("precious")
    crash()
    for d in os.listdir(w.sessions):
        f = f"{w.sessions}/{d}/state.json"
        if os.path.exists(f) and new in cat(f):
            text = cat(f).replace(new, w.dir + "/notes")
            with open(f, "w") as out:
                out.write(text)
    w.start()
    w.wait(lambda: having(three), "it once more")
    assert cat(w.dir + "/notes") == "precious", "a file is gone"


def nextOneFails(w):
    """After an update that went wrong the next axeTerm may not start at all. Then the present one goes on as if nobody had asked."""
    here = w.dir + "/app"
    os.mkdir(here)
    for f in ("axeterm", "axectl"):
        shutil.copy(BUILD + "/" + f, here)
    def put(text):  # as an update does it: a new file takes the place of the old one
        with open(here + "/new", "w") as f:
            f.write(text)
        os.chmod(here + "/new", 0o755)
        os.rename(here + "/new", here + "/axeterm")
    p = subprocess.Popen([here + "/axeterm", "--config", w.home + "/config"], env=w.env, cwd="/", stdin=subprocess.DEVNULL)
    w.started.append(p)
    a = Term(w, p, w.run_ + "/axeterm.sock")
    w.wait(lambda: a.answer("list") is not None, "an answer")
    one = a.first()
    a.send("export KEPT=yes; i=0; while sleep 0.1; do i=$((i+1)); echo $i > " + w.dir + "/count; done &\r", one)
    w.wait(lambda: cat(w.dir + "/count"), "the loop")
    for n, broken in enumerate(("#!/bin/sh\nexit 127\n", "#!/bin/sh\nsleep 1; exit 1\n", "not a program at all")):
        put(broken)
        a.act("restart_axeterm")
        time.sleep(2)
        assert p.poll() is None, f"it is gone, and nobody came ({broken!r})"
        w.wait(lambda: a.answer("list") is not None, "an answer again")
        a.send(f"echo still-{n}-$KEPT\r", one)
        a.shows(f"still-{n}-yes", one)
        a.act("new_tab")
        w.wait(lambda: len(a.panes()) == n + 2 and all("box$" in a.text(x["pane"]) for x in a.panes()), "a new tab")
    was = int(cat(w.dir + "/count") or 0)
    w.wait(lambda: int(cat(w.dir + "/count") or 0) > was + 3, "the loop to go on")
    # What is remembered is right as well
    a.saved()
    os.remove(here + "/axeterm")
    shutil.copy(BUILD + "/axeterm", here)
    a.act("restart_axeterm")
    a.ends()
    b = Term(w, None, a.path)
    w.wait(lambda: len(b.panes()) == 4, "all of them, in one that works", 20)
    b.send("echo at-last-$KEPT\r", one)
    b.shows("at-last-yes", one)
    b.act("quit")
    time.sleep(1)
    left = [x for x in os.listdir("/proc") if x.isdigit() and w.dir in cat(f"/proc/{x}/cmdline")]
    assert not left, [cat(f"/proc/{x}/cmdline") for x in left]


def noGapBetween(w):
    """The windows of one axeTerm stay until those of the next are there."""
    a = w.start()
    one = a.first()
    a.saved()
    a.answer("action", action="restart_axeterm")
    b = Term(w, None, a.path)
    end = time.time() + 20
    while time.time() < end:
        gone = a.p.poll() is not None  # asked first: whoever answers next has to have it
        there = one in [p["pane"] for p in b.panes()]
        assert there or not gone, "nobody shows anything"
        if gone:
            break
        time.sleep(0.005)
    a.ends()
    b.send("echo here-$((40+2))\r", one)
    b.shows("here-42", one)


class Hyprland:
    """Stands in for the real one: knows windows by their process, and does with them what the real one did when it was asked the same (0.57)."""
    def __init__(self, w, windows):
        os.makedirs(w.run_ + "/hypr/standin")
        w.env["HYPRLAND_INSTANCE_SIGNATURE"] = "standin"
        self.each, self.all, self.asked, self.count = windows, [], [], 0
        self.door = socket.socket(socket.AF_UNIX)
        self.door.bind(w.run_ + "/hypr/standin/.socket.sock")
        self.door.listen(8)
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            c, _ = self.door.accept()
            pid = struct.unpack("3i", c.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[0]
            c.sendall(self.reply(c.recv(65536).decode(), pid).encode())
            c.close()

    def ours(self, pid):
        return [x for x in self.all if x["pid"] == pid]

    def appear(self, pid):
        self.count += 1
        self.all.append({"address": f"0x{self.count:x}", "stableId": f"{self.count:x}", "pid": pid, "workspace": {"name": "1"}, "floating": False, "at": [0, 0], "size": [900 + self.count, 700], "fullscreen": 0, "pinned": False, "focusHistoryID": 9})

    def reply(self, asked, pid):
        self.all = [x for x in self.all if os.path.exists(f"/proc/{x['pid']}") and " Z " not in cat(f"/proc/{x['pid']}/stat")]
        if not self.ours(pid):
            for _ in range(self.each): self.appear(pid)
        if asked == "version": return "Hyprland"
        if asked == "j/clients": return json.dumps(self.all)
        if asked == "j/monitors": return json.dumps([{"x": 0, "y": 0, "width": 1920, "height": 1080}])
        self.asked.append(asked)
        window = re.search(r'window = "address:(0x[0-9a-f]+)"', asked)
        x = next((x for x in self.all if window and x["address"] == window[1]), None)
        value = lambda k: (re.search(rf'\b{k} = "?(-?\w+)', asked) or [None, None])[1]
        if x and "window.swap" in asked:
            y = next(y for y in self.all if y["address"] == re.search(r'target = "address:(0x[0-9a-f]+)"', asked)[1])
            if x["fullscreen"] or y["fullscreen"]: return "warning: Can't swap fullscreen window"
            for k in ("workspace", "floating", "at", "size"): x[k], y[k] = y[k], x[k]
            if x["floating"] and x["workspace"]["name"] != "1": x["at"], x["size"] = [140, 0], [200, 200]  # one that is out of view loses these
        elif x and "window.fullscreen" in asked: x["fullscreen"] = 0 if value("action") == "unset" else {"maximized": 1, "fullscreen": 2}[value("mode")]
        elif x and "window.float" in asked: x["floating"] = value("action") == "enable"
        elif x and "window.resize" in asked and "relative = true" in asked:  # it does so around the middle
            x["size"] = [x["size"][0] + int(value("x")), x["size"][1] + int(value("y"))]
            x["at"] = [x["at"][0] + 1, x["at"][1]]
        elif x and "window.resize" in asked: x["size"] = [int(value("x")) + 1, int(value("y"))]  # and rounds
        elif x and "window.pin" in asked: x["pinned"] = not x["pinned"]
        elif x and "window.move" in asked and value("workspace"): x["workspace"] = {"name": re.search(r'workspace = "(?:name:)?([^"]+)"', asked)[1]}
        elif x and "window.move" in asked: x["at"] = [int(value("x")), int(value("y"))]
        elif x and "dsp.focus" in asked:
            for y in self.all: y["focusHistoryID"] = 9
            x["focusHistoryID"] = 0
        return "ok"


def onHyprland(w):
    """Windows are where they were, in the same state: each trades places with its old one in a restart, so that nothing around them moves. After a crash they are put there."""
    h = Hyprland(w, 4)
    a = w.start()
    a.first()
    for _ in range(3):
        a.act("new_window")
    w.wait(lambda: len(a.panes()) == 4, "four windows")
    w.wait(lambda: len(h.ours(a.p.pid)) == 4, "somebody asking")
    one, two, three, four = h.ours(a.p.pid)
    two.update(workspace={"name": "3"}, fullscreen=2)
    three.update(workspace={"name": "5"}, floating=True, at=[200, 150], size=[500, 300], pinned=True)
    four.update(fullscreen=1, focusHistoryID=0)
    what = lambda l: [{k: x[k] for k in ("workspace", "floating", "at", "size", "fullscreen", "pinned", "focusHistoryID")} for x in l]
    was = what(h.ours(a.p.pid))
    seen = lambda: next((l for l in ([x for x in h.all if x["pid"] == p] for p in {x["pid"] for x in h.all} - {a.p.pid}) if len(l) == 4), [])
    a.saved()
    h.asked.clear()
    a.act("restart_axeterm")
    a.ends()
    time.sleep(0.5)
    assert what(seen()) == was, f"after a restart:\n{was}\n{what(seen())}"
    assert sum("window.swap" in x for x in h.asked) == 4, h.asked
    b = Term(w, None, a.path)
    b.act("set_mark")
    time.sleep(12)  # places are asked for every ten seconds
    b.send("echo something\r", b.panes()[0]["pane"])
    time.sleep(3)
    old = seen()
    os.kill(old[0]["pid"], signal.SIGKILL)
    w.wait(lambda: not w.answers(a.path), "its end")
    h.asked.clear()
    c = w.start()
    w.wait(lambda: len(c.panes()) == 4 and any("dsp.focus" in x for x in h.asked), "all of them again")
    time.sleep(0.5)
    now = what(h.ours(c.p.pid))
    for x, y in zip(sorted(now, key=str), sorted(was, key=str)):
        assert {k: x[k] for k in ("workspace", "floating", "fullscreen", "pinned")} == {k: y[k] for k in ("workspace", "floating", "fullscreen", "pinned")}, f"after a crash:\n{was}\n{now}"
        assert not x["floating"] or (x["at"], x["size"]) == (y["at"], y["size"]), f"after a crash:\n{was}\n{now}"


def quietChanges(w):
    """What is changed while nothing prints is kept as well, not only with the next output."""
    os.mkdir(w.home + "/profiles")
    with open(w.home + "/profiles/big.conf", "w") as f:
        f.write("cursor-style = bar\n")
    a = w.start()
    one = a.first()
    a.act("new_tab")
    a.act("group_tab:g")
    a.act("new_tab")
    a.act("split_right")
    two = w.wait(lambda: len(a.panes()) == 4 and a.panes()[-1]["pane"], "four panes")
    a.shows("box$", two)
    state = lambda: json.loads(cat([f"{w.sessions}/{d}/state.json" for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/state.json")][0]))["windows"][0]
    lost = []
    def change(name, do, seen):
        time.sleep(2.6)  # nothing is left to be saved
        do()
        end = time.time() + 1.5
        while time.time() < end and not seen(state()):
            time.sleep(0.05)
        if not seen(state()):
            lost.append(name)
    has = lambda key, value: lambda s: f'"{key}": {json.dumps(value)}' in json.dumps(s)
    change("fold", lambda: a.act("fold_group:g"), lambda s: s["folded"] == ["g"])
    change("size", lambda: a.act("increase_font"), lambda s: '"font"' in json.dumps(s))
    change("title", lambda: a.answer("title", pane=two, text="mine"), has("givenTitle", "mine"))
    change("badge", lambda: a.answer("badge", pane=two, text="B"), has("givenBadge", "B"))
    change("profile", lambda: a.act("set_profile:big"), has("profile", "big"))
    was = state()["tabs"][2]["current"]
    change("focus", lambda: a.act("next_pane"), lambda s: s["tabs"][2]["current"] != was)
    assert not lost, lost


def zoomedAway(w):
    """Panes that are out of sight because another one is zoomed come back as well: what runs in them goes on, and their folder is known."""
    a = w.start()
    one = a.first()
    a.act("split_right")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "a second pane")[0]
    a.shows("box$", two)
    a.send(f"cd {w.work}; i=0; while sleep .1; do echo n-$((i+=1)); done\r", two)
    a.shows("n-3\n", two)
    a.act("goto_pane:1")
    a.act("toggle_zoom")
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    b = Term(w, None, w.run_ + "/axeterm.sock")
    w.wait(lambda: len(b.panes()) == 2, "both panes")
    def last():
        n = [int(l[2:]) for l in b.text(two).split() if l.startswith("n-") and l[2:].isdigit()]
        return n[-1] if n else 0
    before = w.wait(last, "what it prints")
    w.wait(lambda: last() > before + 5, "it going on")
    b.stop(two)
    b.saved()
    pid = next(int(p) for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/comm").strip() == "axeterm" and w.dir in cat(f"/proc/{p}/environ"))
    for _ in range(2):
        os.kill(pid, signal.SIGKILL)
        time.sleep(0.5)
        c = w.start()
        w.wait(lambda: any(p["pane"] == two and p["folder"] == w.work for p in c.panes()), "its folder")
        c.saved()
        pid = c.p.pid


def jobsAreKnown(w):
    """What a shell has in the background is asked for before it ends, also when another axeTerm has taken over since."""
    with open(w.home + "/config") as f:
        config = f.read().replace("confirm-close = false", "confirm-close = true")
    with open(w.home + "/config", "w") as f:
        f.write(config)
    a = w.start()
    one = a.first()
    a.act("new_tab")
    a.act("goto_tab:1")
    a.send("sleep 300 &\r", one)
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    w.wait(lambda: len(b.panes()) == 2, "both tabs")
    time.sleep(1)
    b.act("goto_tab:1")
    b.act("close_tab")
    time.sleep(0.5)
    assert len(b.panes()) == 2, "closed without a question"


def tmuxGoesOn(w):
    """A connection to tmux outlives us like any program. The next axeTerm goes on with it: its tabs are there, and nothing that is typed is a command to tmux."""
    if not shutil.which("tmux", path=w.env["PATH"]):
        return print("no tmux here")
    w.env["TMUX_TMPDIR"] = w.run_
    tmux = lambda *a: subprocess.run(["tmux", "-f", "/dev/null", *a], env=w.env, capture_output=True, text=True).stdout.strip()
    try:
        a = w.start()
        one = a.first()
        a.act("new_tab")
        a.shows("box$", w.wait(lambda: len(a.panes()) == 2 and [p["pane"] for p in a.panes() if p["pane"] != one], "another tab")[0])
        a.send("tmux -f /dev/null -CC new-session -s on 'bash --norc --noprofile'\r", one)
        w.wait(lambda: len(a.panes()) == 3, "the tab of tmux")
        inside = lambda t: [p["pane"] for p in t.panes() if "here-42" in t.text(p["pane"]) and p["pane"] != one]
        a.send("echo here-$((40+2))\r", w.wait(lambda: [p["pane"] for p in a.panes() if "bash-" in a.text(p["pane"])], "its prompt")[0])
        w.wait(lambda: inside(a), "what is printed there")
        def front():
            """Is a tab of tmux in front, as the record of the session has it?"""
            d = max((f"{w.sessions}/{d}/state.json" for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/state.json")), key=os.path.getmtime)
            return json.loads(cat(d))["windows"][0].get("inTmux")
        for n, how in enumerate(("restart", "crash", "restart")):
            a.saved()
            assert front() is (n < 2), (n, front())
            if how == "restart":
                a.act("restart_axeterm")
                a.ends()
                w.wait(lambda: w.answers(a.path), "the next one", 15)
                pid = next(int(p) for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/comm").strip() == "axeterm" and w.dir in cat(f"/proc/{p}/environ"))
                a = Term(w, None, a.path)
            else:
                os.kill(pid, signal.SIGKILL)
                time.sleep(0.5)
                a = w.start()
            tab = w.wait(lambda: inside(a), f"the tab of tmux after {n + 1} times")[0]
            assert len(a.panes()) == 3, a.panes()
            a.send(f"echo again-{n}-$((40+2))\r", tab)
            a.shows(f"again-{n}-42", tab)
            a.send("kill-server\r", one)
            time.sleep(0.3)
            assert tmux("list-windows", "-F", "x") == "x", "what was typed was a command"
            if n == 1:
                a.act("goto_tab:2")  # and this one stays where it is
        assert tmux("list-clients", "-F", "x") == "x"
        a.saved()
        assert front() is False
    finally:
        tmux("kill-server")


def tmuxEndedMeanwhile(w):
    """Behind something else, as ssh is, tmux may end between a crash and the next start. Then nothing of ours is typed into what comes after it."""
    if not shutil.which("tmux", path=w.env["PATH"]):
        return print("no tmux here")
    w.env["TMUX_TMPDIR"] = w.run_
    tmux = lambda *a: subprocess.run(["tmux", "-f", "/dev/null", *a], env=w.env, capture_output=True, text=True).stdout.strip()
    with open(w.home + "/far.sh", "w") as f:
        f.write("tmux -f /dev/null -CC new-session -A -s far 'bash --norc --noprofile'\necho over-there; read -r x; echo \"got-[$x]\"; read -r y\n")
    try:
        for ended in (False, True):
            a = w.start()
            one = a.panes()[0]["pane"]
            if not ended:
                a.shows("box$", one)
                a.send(f"bash {w.home}/far.sh\r", one)
            w.wait(lambda: len(a.panes()) == 2, "the tab of tmux")
            a.saved()
            a.ends(signal.SIGKILL)
            if ended:
                tmux("kill-server")
                time.sleep(0.5)
        b = w.start()
        b.shows("over-there", one)
        time.sleep(1.5)
        assert "got-" not in b.text(one), "something was typed:\n" + b.text(one)
        b.send("mine\r", one)
        b.shows("got-[mine]", one)
        assert len(b.panes()) == 1
    finally:
        tmux("kill-server")


ASKS = r"""
import json, os, select, sys, time, tty
tty.setraw(0)
def ask(question):
    os.write(1, question)
    got, end = b"", time.time() + 2
    while time.time() < end:
        if select.select([0], [], [], 0.12)[0]: got += os.read(0, 4096)
        elif got: break
    return got.decode(errors="replace").replace("\x1b", "^")
def look():
    r = {f"mode {n}": ask(b"\x1b[?%d$p" % n) for n in (1, 6, 7, 25, 66, 1000, 1002, 1003, 1004, 1006, 1007, 1049, 2004, 2026, 2027, 2031)}
    r.update({"insert": ask(b"\x1b[4$p"), "kitty keys": ask(b"\x1b[?u"), "other keys": ask(b"\x1b[?4m"), "cursor": ask(b"\x1bP$q q\x1b\\"), "region": ask(b"\x1bP$qr\x1b\\"), "sides": ask(b"\x1bP$qs\x1b\\"), "mode 69": ask(b"\x1b[?69$p"),
              "style": ask(b"\x1bP$qm\x1b\\"), "place": ask(b"\x1b[6n"), "color 1": ask(b"\x1b]4;1;?\x07"), "color 2": ask(b"\x1b]4;2;?\x07"), "text": ask(b"\x1b]10;?\x07"), "background": ask(b"\x1b]11;?\x07")})
    return r
screen, out = sys.argv[1:]
if screen == "changed": # what was so when the full-screen program began is not so any more
    os.write(1, b"\x1b[?25l\x1b[?1h\x1b[?1002h\x1b[?2004h\x1b[?7l\x1b=\x1b[4h\x1b[>4;2m\x1b[4;9r\x1b]4;1;rgb:12/34/56\x07\x1b[3 q\x1b(0\x1b[?1049h\x1b[2J\x1b[H"
             b"\x1b[?25h\x1b[?1l\x1b[?1002l\x1b[?2004l\x1b[?7h\x1b>\x1b[4l\x1b[>4;0m\x1b[r\x1b[5;5H\x1b]104;1\x07\x1b[0 q\x1b(B")
elif screen == "margins": # places count from the corner of the region, and there is one at the sides too
    os.write(1, b"\x1b[?69h\x1b[4;14r\x1b[11;40s\x1b[?6h\x1b[3;5H")
elif screen == "edge": # the next letter goes to the next line
    os.write(1, b"\r" + b"e" * os.get_terminal_size().columns)
else: os.write(1, (b"\x1b[?1049h\x1b[2J\x1b[H" if screen == "alternate" else b"") + b"\x1b[?1h\x1b[?25l\x1b[?1002h\x1b[?1004h\x1b[?1006h\x1b[?2004h\x1b[?2031h\x1b[?7l\x1b=\x1b[>1u\x1b[=13u\x1b[>4;2m\x1b[5 q"
         b"\x1b[3;12r\x1b[7;9H\x1b]4;1;rgb:12/34/56\x07\x1b]11;rgb:01/02/03\x07\x1b[1;31;44m\x1b[4h\x1b(0")
time.sleep(0.3)
for n in "12":
    while n == "2" and not os.path.exists(out + ".go"): time.sleep(0.1)
    time.sleep(0.3)
    while select.select([0], [], [], 0)[0]: os.read(0, 4096)
    with open(out + ".new", "w") as f: json.dump(look(), f)
    os.rename(out + ".new", out + n)
os.write(1, b"x")
with open(out + ".new", "w") as f: json.dump(ask(b"\x1b[6n"), f)
os.rename(out + ".new", out + "3")
while not os.path.exists(out + ".end"): time.sleep(0.1)
if screen in ("alternate", "changed"): os.write(1, b"\x1b[?1049l")
time.sleep(60)
"""


def agreementsHold(w):
    """What a program and its terminal have agreed on holds when another axeTerm takes over: it asks for each before and after. Twice, and nobody looks at these tabs."""
    with open(w.home + "/asks.py", "w") as f:
        f.write(ASKS)
    kinds = ("ordinary", "alternate", "changed", "margins", "edge", "cleared")
    a = w.start()
    a.first()
    pane = {}
    for k in kinds:
        before = {p["pane"] for p in a.panes()}
        a.act("new_tab")
        pane[k] = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in before], "a tab")[0]
        a.shows("box$", pane[k])
        a.send(f"seq 5; python3 {w.home}/asks.py {k} {w.home}/{k}\r" if k != "cleared" else "seq 5\r", pane[k])
        if k == "cleared":
            a.shows("\n5\n", pane[k])
            a.send(f"python3 {w.home}/asks.py {k} {w.home}/{k}\r", pane[k])
    a.act("goto_tab:1")
    out = lambda k, n: f"{w.home}/{k}{n}"
    w.wait(lambda: all(os.path.exists(out(k, 1)) for k in kinds), "the first answers", 30)
    a.act("clear_above", pane["cleared"])  # takes the text out and puts it back
    assert "\n4\n" not in a.text(pane["cleared"]), a.text(pane["cleared"])
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    pid = next(int(p) for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/comm").strip() == "axeterm" and w.dir in cat(f"/proc/{p}/environ"))
    time.sleep(1.5)
    Term(w, None, a.path).saved()
    os.kill(pid, signal.SIGKILL)
    time.sleep(0.5)
    b = w.start()
    time.sleep(1.5)
    for k in kinds:
        open(out(k, ".go"), "w").close()
    w.wait(lambda: all(os.path.exists(out(k, 3)) for k in kinds), "the answers afterwards", 30)
    different = {}
    for k in kinds:
        x, y = json.loads(cat(out(k, 1))), json.loads(cat(out(k, 2)))
        assert len(x) > 27, x
        different.update({f"{k}: {n}": (x[n], y[n]) for n in x if x[n] != y[n] and (k, n) != ("cleared", "place")})
    assert "1212" in json.loads(cat(out("ordinary", 1)))["color 1"]
    if not json.loads(cat(out("edge", 3))).endswith(";2R"):
        different["edge: the next letter"] = json.loads(cat(out("edge", 3)))
    for k, letter in (("ordinary", "\u2502"), ("alternate", "\u2502"), ("changed", "x"), ("edge", "x")):
        if letter not in b.text(pane[k]).splitlines()[-1]:
            different[f"{k}: a letter"] = (letter, b.text(pane[k])[-60:])
        open(out(k, ".end"), "w").close()
    time.sleep(0.6)
    for k in ("alternate", "changed"):
        if "asks.py" not in b.text(pane[k]):
            different[f"{k}: what is behind it"] = b.text(pane[k])[-60:]
    assert not different, "\n".join(f"{n}: {v}" for n, v in different.items())


def fullScreenIsOver(w):
    """A full-screen program that ends right after another axeTerm took over is gone, also for the one after that. And a screen that was cleared stays so."""
    with open(w.home + "/full.py", "w") as f:
        f.write("import os, time\nos.write(1, b'\\x1b[?1049h\\x1b[HOLD-SCREEN')\nwhile not os.path.exists('go'): time.sleep(0.05)\nos.write(1, b'\\x1b[?1049l')\nprint('it-is-over')\n")
    a = w.start()
    one = a.first()
    a.act("new_tab")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "a tab")[0]
    a.shows("box$", two)
    a.send("seq 1000 1200; printf '\\033[H\\033[2J'; read -r x; printf '\\0337\\033[5;1Hfifth-row\\0338'; read -r y\r", two)
    a.send("python3 full.py\r", one)
    a.shows("OLD-SCREEN", one)
    time.sleep(0.5)
    a.saved()
    a.ends(signal.SIGKILL)
    open(w.home + "/go", "w").close()
    time.sleep(0.3)
    b = w.start()
    b.shows("it-is-over", one)
    b.send("\r", two)
    w.wait(lambda: any(r.startswith("fifth-row") for r in b.text(two).splitlines()), "what the program prints")  # it is in the command as well
    rows = b.text(two).splitlines()
    at = next(i for i, r in enumerate(rows) if r.startswith("fifth-row"))
    assert at >= 4 and not "".join(rows[at - 4:at]).strip(), rows[max(0, at - 8):]
    b.saved()
    time.sleep(1)
    b.ends(signal.SIGKILL)
    time.sleep(0.5)
    c = w.start()
    time.sleep(1.5)
    assert "it-is-over" in c.text(one) and "OLD-SCREEN" not in c.text(one), c.text(one)


def wildNumbers(w):
    """A damaged record may claim anything about where the text and the cursor were. That costs neither time nor memory."""
    a = w.start()
    one = a.first()
    a.send("echo still-here\r", one)
    a.shows("\nstill-here", one)
    most = lambda t: int(cat(f"/proc/{t.p.pid}/status").split("VmHWM:")[1].split()[0]) // 1024
    usual, seen = most(a), "still-here"
    for n, wild in enumerate(({"last": -300000000, "above": True}, {"last": 5, "up": -300000000}, {"last": 300000000, "up": 300000000, "x": -300000000}, {"up": -100000000, "last": None})):
        a.saved()
        a.ends(signal.SIGKILL)
        time.sleep(0.3)
        name = next(f"{w.sessions}/{d}/{one}" for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/{one}"))
        with open(name, "rb") as f:
            head, text = zlib.decompress(f.read()[4:]).split(b"\n", 1)
        head = {k: v for k, v in {**json.loads(head), **wild}.items() if v is not None}
        raw = json.dumps(head).encode() + b"\n" + text
        with open(name, "wb") as f:
            f.write(len(raw).to_bytes(4, "big") + zlib.compress(raw))
        a = w.start()
        a.shows(seen, one)  # what is typed now may well end up in the middle of it
        a.send(f"echo go-{n}-$((40+2))\r", one)
        seen = f"go-{n}-42"
        a.shows(seen, one)
        assert most(a) < usual + 90, f"{wild}: {most(a)} MB instead of {usual}"
    # What else is told of a program that goes on: each tab gets something else that makes no sense
    odd = ("", 7, None, [], {}, {"name": [], "state": 3}, {"name": "claude", "state": "waiting", "since": 1e300, "asking": 5, "helpers": -9e18, "message": {}}, {"name": "x" * 99999, "state": "done", "asking": [5, None, {"who": []}] * 999}, "%%%", True)
    panes = [one]
    for _ in odd[1:]:
        a.act("new_tab")
        panes += w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in panes], "a tab")
        a.shows("box$", panes[-1])
    a.saved()
    a.ends(signal.SIGKILL)
    time.sleep(0.3)
    name = next(f"{w.sessions}/{d}/state.json" for d in os.listdir(w.sessions) if one in cat(f"{w.sessions}/{d}/state.json"))
    r = json.loads(cat(name))
    r["windows"][0]["rung"] = 1e300
    for tab, wild in zip(r["windows"][0]["tabs"], odd):
        tab.update({k: wild for k in ("finished", "failed", "attention")})
        tab["tree"].update({k: wild for k in ("agent", "reports", "rest", "tail", "unsent", "slow", "address", "jobs", "gate", "alert", "noMouse", "log")})
    with open(name, "w") as f:
        json.dump(r, f)
    a = w.start()
    w.wait(lambda: len(a.panes()) == len(odd), "all tabs")
    for n, pane in enumerate(panes):
        a.send(f"\x15echo odd-{n}-$((40+2))\r", pane)
        a.shows(f"odd-{n}-42", pane)


def commandGoesOn(w):
    """A command has run as long as it has, whoever wanted to hear of its end does, a pane that keeps the mouse to itself still does, and lines keep their times."""
    os.mkdir(w.home + "/bin")
    with open(w.home + "/bin/notify-send", "w") as f:
        f.write(f'#!/bin/sh\necho "$@" >> {w.home}/told\n')
    os.chmod(w.home + "/bin/notify-send", 0o755)
    w.env["PATH"] = w.home + "/bin:" + w.env["PATH"]

    def record(pane):
        """What is on the disk about a pane: its entry, and what comes with its text"""
        d = max((f"{w.sessions}/{d}" for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/{pane}")), key=os.path.getmtime)
        with open(f"{d}/{pane}", "rb") as f:
            return json.loads(cat(d + "/state.json"))["windows"][0]["tabs"][0]["tree"], json.loads(zlib.decompress(f.read()[4:]).split(b"\n", 1)[0])
    a = w.start()
    one = a.first()
    a.send("printf ear; sleep 1.2; printf ly; sleep 1.2; echo\r", one)  # a line that has several times: the last one counts
    a.shows("\nearly\nbox$", one)
    time.sleep(1.2)
    began = time.time()
    a.send("echo late; sleep 12\r", one)
    a.shows("\nlate", one)
    a.act("alert_when_done", one)
    a.act("toggle_mouse_reporting", one)
    a.saved()
    old = record(one)[1].get("times")
    printed = time.time() * 1000
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    busy = lambda t: t.answer("windows")["windows"][0]["tabs"][0]["running"]
    wrong = [] if busy(b) else ["the tab does not say that something runs"]
    assert time.time() - began < 11, "too slow to tell"
    w.wait(lambda: not b.answer("last_run", pane=one)["running"], "its end", 15)
    if busy(b):
        wrong.append("the tab says that it still runs")
    try:
        w.wait(lambda: "Command finished" in cat(w.home + "/told"), "word of its end", 3)
    except (AssertionError, OSError) as e:
        wrong.append(f"nobody was told: {e}")
    b.saved()
    tree, head = record(one)
    ms = [m["ms"] for m in head["marks"] if "sleep 12" in m["command"]]
    if len(ms) != 1 or not 11500 < ms[0] < 20000:
        wrong.append(f"it ran 12 seconds, not {ms} ms")
    if tree.get("noMouse") is not True:
        wrong.append("programs get the mouse again")
    if not old or (head.get("times") or [])[:len(old) - 1] != old[:-1]:
        wrong.append(f"lines lost their times: {old} {head.get('times')}")
    elif len({t[0] for t in old}) != len(old) or sorted(old) != old or old[-1][1] > printed:
        wrong.append(f"one line, one time: {old}")
    assert not wrong, wrong


PICTURES = r"""
import base64, os, struct, sys, time, zlib
def chunk(kind, data): return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
def png(w, h, color): return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress((b"\0" + bytes(color) * w) * h)) + chunk(b"IEND", b"")
print("above", flush=True)
os.write(1, b"  \x1b_Ga=T,q=2,f=32,s=2,v=2,c=6,r=2,i=7,p=3,z=-1;" + base64.b64encode(bytes(range(16))) + b"\x1b\\\r\n")
print("between", flush=True)
os.write(1, b"\x1b]1337;File=inline=1;width=4;height=2:" + base64.b64encode(png(8, 8, (10, 200, 30))) + b"\x07\r\n")
print("below", flush=True)
while not os.path.exists("more"): time.sleep(0.1)
os.write(1, b"\x1b]1337;File=inline=1;width=5;height=3:" + base64.b64encode(png(9, 9, (200, 10, 90))) + b"\x07\r\nanother\r\n")
while not os.path.exists("last"): time.sleep(0.1)
os.write(1, b"\x1b_Ga=T,q=2,f=24,s=20,v=70,i=9;" + base64.b64encode(bytes(20 * 70 * 3)) + b"\x1b\\")  # as tall as it is, and no text below
while not os.path.exists("go"): time.sleep(0.1)
os.write(1, b"\x1b_Ga=d,d=I,q=2,i=7\x1b\\one-less\r\n")
"""


def picturesComeBack(w):
    """Pictures in the text are where they were, with the same pixels, and their program can still take them away."""
    with open(w.home + "/pictures.py", "w") as f:
        f.write(PICTURES)

    def record(pane):
        d = max((f"{w.sessions}/{d}" for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/{pane}")), key=os.path.getmtime)
        with open(f"{d}/{pane}", "rb") as f:
            head = json.loads(zlib.decompress(f.read()[4:]).split(b"\n", 1)[0])
        if not os.path.exists(f"{d}/{pane}.img"):
            return head.get("pictures", []), {}
        with open(f"{d}/{pane}.img", "rb") as f:
            top, rest = f.read().split(b"\n", 1)
        pixels = {}
        for i in json.loads(top)["images"]:
            pixels[i["id"]], rest = (i["w"], i["h"], zlib.decompress(rest[:i["size"]])), rest[i["size"]:]
        return head.get("pictures", []), pixels
    a = w.start()
    one = a.first()
    a.send("python3 pictures.py\r", one)
    a.shows("\nbelow", one)
    a.saved()
    places, pixels = record(one)
    assert len(places) == 2 and len(pixels) == 2, (places, pixels)
    mine = next(p for p in places if p["i"] == 7)
    assert (mine["x"], mine["c"], mine["r"], mine["z"], mine["p"]) == (2, 6, 2, -1, 3), mine
    assert pixels[7] == (2, 2, bytes(range(16))), pixels[7]
    where = lambda l: [{k: v for k, v in p.items() if k != "i"} for p in sorted(l, key=lambda p: p["l"])]
    look = lambda px: sorted(v for v in px.values())
    a.ends(signal.SIGKILL)
    for n in range(2):
        a = w.start()
        a.send("x", one)  # something new, so that it is saved again
        a.saved()
        got, px = record(one)
        assert where(got) == where(places) and look(px) == look(pixels), (n, got, places, sorted(px), sorted(pixels))
        if not n:
            open(w.home + "/more", "w").close()  # one more without a number, after others got theirs anew
            a.shows("another", one)
            a.saved()
            places, pixels = record(one)
            assert len(places) == 3 and len(look(pixels)) == 3, (places, sorted(pixels))
            a.ends(signal.SIGKILL)
    open(w.home + "/last", "w").close()
    time.sleep(0.4)
    a.saved()
    places, pixels = record(one)
    assert len(places) == 4 and 9 in pixels, (places, sorted(pixels))
    a.ends(signal.SIGKILL)
    a = w.start()
    time.sleep(1)
    a.send("x", one)
    a.saved()
    got, px = record(one)
    assert where(got) == where(places) and look(px) == look(pixels), ("below the text", got, places)
    open(w.home + "/go", "w").close()
    a.shows("one-less", one)
    a.shows("box$", one)
    a.saved()
    got, px = record(one)
    assert len(got) == 3 and 7 not in px, (got, sorted(px))
    a.act("quit")  # and in the text of a shell that is no more
    a.ends()
    b = w.start()
    b.shows("below", one)
    b.send("echo new\r", one)
    b.shows("\nnew", one)
    b.saved()
    again, py = record(one)
    assert where(again) == where(got) and look(py) == look(px), (again, got)


def busy(t, pane):
    """An agent is believed as long as something runs there. Back at the prompt there is none any more."""
    t.send("sleep 1000\r", pane)
    t.w.wait(lambda: [p for p in t.panes() if p["pane"] == pane][0]["process"] == "sleep", "a program that runs")


def agentsEverywhere(w):
    """Windows are often an axeTerm each. Whoever needs somebody is found in all of them."""
    a, b, c = w.start(), w.start(), w.start()
    one, two, three = a.first(), b.first(), c.first()
    for t in (a, c):
        t.act("split_right")  # so that the one with the agent is not the one in front
    focused = lambda t: [p["pane"] for p in t.panes() if p["focused"]]
    assert focused(a) != [one] and focused(c) != [three]
    busy(a, one), busy(c, three)
    c.answer("status", pane=three, state="working", text="Builds", agent="claude")
    b.act("next_agent")  # nobody needs anything
    time.sleep(0.6)
    assert focused(a) != [one] and focused(c) != [three]
    a.answer("status", pane=one, state="waiting", text="May I?", agent="claude")
    b.act("next_agent")
    w.wait(lambda: focused(a) == [one], "the one that waits")
    assert focused(c) != [three]
    c.answer("status", pane=three, state="failed", text="No room", agent="claude")
    a.p.send_signal(signal.SIGSTOP)  # one that does not answer holds up nobody
    try:
        b.act("next_agent")
        w.wait(lambda: focused(c) == [three], "the one that failed", 4)
    finally:
        a.p.send_signal(signal.SIGCONT)


def listedEverywhere(w):
    """axectl knows the panes of every axeTerm, and each once."""
    a, b, c = w.start(), w.start(), w.start()
    panes = [t.first() for t in (a, b, c)]
    b.act("split_right")
    b.act("title_nothing")  # an odd one changes nothing
    b.answer("title", pane=panes[1], text='odd "panes":[ ]}} title')
    a.act("merge_windows")  # one of many addresses
    for t in (b, c): t.ends()
    d = w.start()
    panes.append(d.first())
    def listed(**env):
        out = subprocess.run([BUILD + "/axectl", "list"], env=dict(w.env, **env), capture_output=True, text=True, timeout=20).stdout
        return [p["pane"] for p in json.loads(out)["result"]["panes"]]
    all_ = [p["pane"] for t in (a, d) for p in t.panes()]
    assert len(all_) == 5 and set(panes) <= set(all_)
    assert sorted(listed()) == sorted(all_)
    mine = listed(AXETERM_SOCKET=d.path)
    assert sorted(mine) == sorted(all_) and mine[0] == panes[3], (mine, panes)  # one's own first
    a.p.send_signal(signal.SIGSTOP)  # one that hangs holds it up for a second, not for ever
    try:
        assert listed(AXETERM_SOCKET=d.path) == [panes[3]]
    finally:
        a.p.send_signal(signal.SIGCONT)


def foundEverywhere(w):
    """Whoever looks for something finds it in every axeTerm, and gets there."""
    a, b = w.start(), w.start()
    one, two = a.first(), b.first()
    b.send("echo needle-$((40+2))\r", two)
    b.shows("needle-42", two)
    b.act("new_tab")
    name = cat("/proc/self/comm").strip()
    assert "hits" not in (b.answer("find", text="needle") or {})  # not for everybody
    with open("/proc/self/comm", "w") as f:
        f.write("axeterm")
    try:
        hits = b.answer("find", text="needle-42")["hits"]
        assert [(h["line"], h["number"], h["pane"]) for h in hits] == [("needle-42", 1, two)], hits
        assert b.answer("find", text="needle-43")["hits"] == [] and a.answer("find", text="needle-42")["hits"] == []
        b.answer("visit", pane=two, look="needle-42")
        w.wait(lambda: [p["pane"] for p in b.panes() if p["focused"]] != [two] and b.answer("windows")["windows"][0]["tabs"][0]["current"], "its tab, with the search over it")
    finally:
        with open("/proc/self/comm", "w") as f:
            f.write(name)


def allInOne(w):
    """Windows are often an axeTerm each. Brought together they are tabs of one, and what runs in them goes on."""
    a, b, c = w.start(), w.start(), w.start()
    own = w.start("--title=Special", "-e", "sleep", "1000")  # opened for a program: it stays what it is
    one, two, three = a.first(), b.first(), c.first()
    b.act("split_right")
    b.act("new_tab")
    b.act("group_tab:pair")
    b.act("new_tab")
    b.act("bury_tab")
    c.act("new_window")
    w.wait(lambda: len(c.panes()) == 2, "the second window")
    of = {t: [p["pane"] for p in t.panes()] for t in (a, b, c)}
    assert [len(l) for l in of.values()] == [1, 4, 2], of
    b.send("echo from-b; sleep 1000 & sleep 1001\r", two)
    b.shows("from-b\n", two)
    c.send("printf 'half a \\033[1'; exec sleep 1002\r", three)
    c.shows("half a", three)
    pid = lambda pane: next(int(p) for p in os.listdir("/proc") if p.isdigit() and f"AXETERM_PANE={pane}" in cat(f"/proc/{p}/environ") and cat(f"/proc/{p}/stat").rsplit(")", 1)[-1].split()[4:5] != ["0"] and cat(f"/proc/{p}/stat").rsplit(")", 1)[-1].split()[3] == p)
    was = {p: pid(p) for l in of.values() for p in l}
    a.send("echo typed-before", one)
    focused = lambda: [p["pane"] for p in a.panes() if p["focused"]]
    before = focused()
    a.act("merge_windows")
    for t in (b, c):
        t.ends()
    assert own.p.poll() is None and len(own.panes()) == 1
    w.wait(lambda: len(a.panes()) == 7, "all panes in one")
    assert {p["pane"]: pid(p["pane"]) for p in a.panes()} == was, "other programs"
    assert focused() == before  # what one looks at stays in front
    tabs = a.answer("windows")["windows"]
    assert len(tabs) == 1 and len(tabs[0]["tabs"]) == 5, tabs  # and one is hidden
    assert [t["group"] for t in tabs[0]["tabs"]].count("pair") == 1, tabs
    a.shows("from-b", two)
    a.send("\x03echo here-$((40+2))\r", two)
    a.shows("here-42", two)
    busy(a, two)
    # Programs know the address they were started with
    for t in (a, b, c):
        assert w.answers(t.path), t.path
    b.answer("status", pane=two, state="waiting", text="May I?", agent="claude")
    w.wait(lambda: [p for p in a.panes() if p["pane"] == two][0]["agent"].get("state") == "waiting", "what an agent says")
    # And all of it is known to the next one
    a.saved()
    a.ends(signal.SIGKILL)
    d = w.start()
    w.wait(lambda: len(d.panes()) == 7, "all of them after a crash")
    assert {p["pane"]: pid(p["pane"]) for p in d.panes()} == was, "other programs after a crash"


def gatheredHalfway(w):
    """Whoever wants to have all windows may end in the middle of it, or two may want them at once."""
    a, b, c = w.start(), w.start(), w.start()
    one, two = a.first(), b.first()
    c.first()
    a.send("echo $((40+2))-before\r", one)
    a.shows("42-before", one)
    a.act("new_window")
    w.wait(lambda: len(a.panes()) == 2, "the second window")
    extra = next(p["pane"] for p in a.panes() if p["pane"] != one)
    a.shows("box$", extra)
    config = w.home + "/config"
    ask = lambda s, config: s.sendall(json.dumps({"id": 1, "method": "hand_over", "params": {"config": config}}).encode() + b"\n")
    with socket.socket(socket.AF_UNIX) as s:  # not for everybody
        s.connect(a.path); ask(s, config)
        assert "only another axeTerm" in json.loads(s.recv(4096))["error"]
    name = cat("/proc/self/comm").strip()
    with open("/proc/self/comm", "w") as f:
        f.write("axeterm")
    try:
        with socket.socket(socket.AF_UNIX) as s:  # nor for one with other settings
            s.connect(a.path); ask(s, "/nowhere/config")
            assert json.loads(s.recv(4096))["result"]["session"] == ""
            assert w.answers(a.path)
        for _ in range(2):
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10)
                s.connect(a.path); ask(s, config)
                id = json.loads(s.recv(4096))["result"]["session"]
                assert os.path.isdir(f"{w.sessions}/{id}") and not w.answers(a.path)
            w.wait(lambda: w.answers(a.path), "it to go on")
            a.send("echo $((40+3))-after\r", one)
            a.shows("43-after", one)
            assert len(a.panes()) == 2
    finally:
        with open("/proc/self/comm", "w") as f:
            f.write(name)
    # What was closed a moment ago is closed, and what was closed in a tab can be opened again there
    a.act("close_window", extra)
    w.wait(lambda: len(a.panes()) == 1, "the second window to go")
    a.act("new_tab")
    a.act("close_tab")
    # Two at once: nobody gets lost, wherever everything ends up
    ts = [threading.Thread(target=t.answer, args=("action",), kwargs={"action": "merge_windows"}) for t in (b, c)]
    for t in ts: t.start()
    for t in ts: t.join()
    time.sleep(1)
    left = [t for t in (a, b, c) if t.p.poll() is None]
    assert left and a not in left, left
    assert sorted(len(t.panes()) for t in left) in ([3], [1, 2]), [t.panes() for t in left]
    left[0].act("merge_windows")
    w.wait(lambda: len(left[0].panes()) == 3, "all in one")
    left[0].act("reopen_tab")
    w.wait(lambda: len(left[0].panes()) == 4, "the tab that was closed elsewhere")
    assert not [p for p in left[0].panes() if p["pane"] == extra], "a window that was closed came back"
    left[0].shows("43-after", one)


def addressesGo(w):
    """Whoever takes in others answers where their programs expect it, for as long as there are any."""
    a, b = w.start(), w.start()
    one, two = a.first(), b.first()
    a.act("merge_windows")
    b.ends()
    w.wait(lambda: len(a.panes()) == 2, "both")
    assert w.answers(b.path)
    a.act("close_pane", two)
    w.wait(lambda: len(a.panes()) == 1, "the pane to go")
    c = w.start()
    three = c.first()
    a.act("merge_windows")
    c.ends()
    w.wait(lambda: len(a.panes()) == 2, "the third")
    assert w.answers(c.path) and w.answers(a.path) and not w.answers(b.path)
    c.send("echo here-$((40+2))\r", three)
    c.shows("here-42", three)


def killedInBetween(w):
    """Whoever takes over writes that down first, then takes the programs, then clears the old record away. Killed in between, the windows are where it
    is written, once: neither does the old axeTerm go on with them, nor do they come back twice."""
    name = cat("/proc/self/comm").strip()
    alive = lambda pid: os.path.exists(f"/proc/{pid}") and " Z " not in cat(f"/proc/{pid}/stat")
    for kind, cls in (("plain", "axeterm"), ("own", "special")):
        a = w.start()
        one = a.first()
        a.send("echo what-was-there; exec cat\r", one)
        a.shows("\nwhat-was-there", one)
        pid = next(p for p in os.listdir("/proc") if p.isdigit() and f"AXETERM_PANE={one}" in cat(f"/proc/{p}/environ"))
        with open("/proc/self/comm", "w") as f:
            f.write("axeterm")
        try:
            with socket.socket(socket.AF_UNIX) as s:
                s.settimeout(10)
                s.connect(a.path)
                s.sendall(json.dumps({"id": 1, "method": "hand_over", "params": {"config": w.home + "/config"}}).encode() + b"\n")
                id = json.loads(s.recv(4096))["result"]["session"]
                was = json.loads(cat(f"{w.sessions}/{id}/state.json"))
                other = "0" * 31 + str(len(w.started))
                os.mkdir(f"{w.sessions}/{other}", 0o700)
                with open(f"{w.sessions}/{other}/state.json", "w") as f:
                    json.dump(dict(was, kind=kind, start={"class": cls, "title": "", "hold": False}, keep="", took=[id]), f)
        finally:
            with open("/proc/self/comm", "w") as f:
                f.write(name)
        a.ends()
        assert alive(pid)
        b = w.start()
        having = lambda: {tuple(p["pane"] for p in t.panes()): t for t in (Term(w, None, x) for x in w.sockets()) if one in [p["pane"] for p in t.panes()]}
        w.wait(having, "the pane")
        time.sleep(1)
        got = having()
        assert len(got) == 1 and list(got) == [(one,)], got
        t = got[(one,)]
        assert ([p["pane"] for p in b.panes()] == [one]) == (kind == "plain")
        t.shows("what-was-there", one)
        t.send("goes on\r", one)
        t.shows("goes on\ngoes on", one)
        assert alive(pid) and t.panes()[0]["process"] == "cat"
        w.wait(lambda: not os.path.exists(f"{w.sessions}/{id}") and not os.path.exists(f"{w.sessions}/{other}"), "the old records to go")
        for x in {id_: x for x in (Term(w, None, y) for y in w.sockets()) for id_ in [tuple(p["pane"] for p in x.panes())] if id_}.values():
            x.act("quit")
        w.wait(lambda: not [x for x in w.sockets() if w.answers(x)], "the end")
        shutil.rmtree(w.sessions)


def tabsChangeHands(w):
    """A tab goes to a window of another axeTerm. That one's windows stay as and where they are, and everything goes on."""
    h = Hyprland(w, 0)
    a, b, c = w.start(), w.start(), w.start("--title=Special", "-e", "sleep", "1000")
    one, two = a.first(), b.first()
    a.act("new_tab")
    a.act("split_down")
    b.act("new_window")
    w.wait(lambda: len(b.panes()) == 2, "the second window")
    three = next(p["pane"] for p in b.panes() if p["pane"] != two)
    for t, space, at in ((a, "1", [0, 0]), (b, "2", [0, 0]), (b, "3", [70, 80])):
        h.appear(t.p.pid)
        h.all[-1].update(workspace={"name": space}, at=at, floating=at != [0, 0], size=[600, 400])
    b.act("goto_tab:1", two)
    for t, pane, say in ((a, one, "alpha"), (b, two, "beta"), (b, three, "gamma")):
        t.send(f"exec sh -c 'echo {say}; exec cat'\r", pane)
        t.shows("\n" + say, pane)
    a.saved()
    a.act("tab_to_window:" + three)
    w.wait(lambda: len(a.panes()) == 5, "their windows")
    for _ in range(2): h.appear(a.p.pid)
    b.ends()
    split = [p["pane"] for p in a.panes() if p["pane"] not in (one, two, three)]
    look = lambda: sorted(sorted(q for t in x["tabs"] for q in t["panes"]) for x in a.answer("windows")["windows"])
    w.wait(lambda: look() == sorted([[one], [two], sorted([three] + split)]), "the tab in its new window")
    for pane, say in ((one, "one"), (two, "two"), (three, "three")):
        a.send(say + "\r", pane)
        a.shows(f"{say}\n{say}", pane)
    assert w.answers(b.path)
    places = sorted((x["workspace"]["name"], x["at"]) for x in h.ours(a.p.pid))
    assert places[1:] == [("2", [0, 0]), ("3", [70, 80])], places


def programsInTabs(w):
    """axeterm --tab, and with programs-in-tabs every axeterm -e, is a tab of the ordinary window used last"""
    def run(*args):
        return subprocess.run([BUILD + "/axeterm", "--config", w.home + "/config", *args], env=w.env, cwd=w.work, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=15)
    a = w.start()
    one = a.first()
    c = w.start("--title=Special", "-e", "sleep", "1000")  # opened last, but it is there for its program
    windows = lambda t: [[x["title"] for x in l["tabs"]] for l in t.answer("windows")["windows"]]
    assert run("--tab", "--title", "Codex: here", "-e", "sh", "-c", "echo 'in  a'; pwd; exec cat").returncode == 0
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "a tab")[0]
    a.shows(f"in  a\n{w.work}", two)
    assert len(windows(a)) == 1 and windows(a)[0][1] == "Codex: here", windows(a)
    assert len(c.panes()) == 1
    with open(w.home + "/config", "a") as f:
        f.write("programs-in-tabs = true\n")
    before = len(w.started)
    assert run("--title", "Codex: too", "-e", "cat").returncode == 0
    w.wait(lambda: len(a.panes()) == 3, "another tab")
    assert windows(a)[0][2] == "Codex: too", windows(a)
    d = w.start("--class=org.example.special", "-e", "cat")  # that one wants a window of its own kind
    assert len(d.panes()) == 1 and len(a.panes()) == 3
    for t in (c, d):
        t.ends(signal.SIGKILL)
    a.act("quit")
    a.ends()
    e = w.start("--tab", "-e", "sh", "-c", "echo alone; exec cat")  # nobody there: a window
    e.shows("alone", w.wait(e.panes, "a pane")[0]["pane"])


def openedForAProgram(w):
    """A window that was opened for a program stays by itself when all others are brought together. But somebody may put a tab there, and take one from there, and it keeps its class."""
    a = w.start()
    one = a.first()
    a.act("new_tab")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "a tab")[0]
    c = w.start("--title=Special", "--class=org.example.special", "-e", "bash", "-c", "echo special; exec cat")
    special = w.wait(lambda: c.panes(), "a pane")[0]["pane"]
    c.shows("special", special)
    for pane, say in ((one, "alpha"), (two, "beta")):
        a.send(f"exec sh -c 'echo {say}; exec cat'\r", pane)
        a.shows("\n" + say, pane)
    a.saved()
    a.act("merge_windows")
    time.sleep(0.6)
    assert len(a.panes()) == 2 and [p["pane"] for p in c.panes()] == [special] and c.p.poll() is None
    look = lambda t: sorted(sorted(q for x in v["tabs"] for q in x["panes"]) for v in t.answer("windows")["windows"])
    # One of ours goes there: it is that window that changes hands, not all of ours
    a.act("tab_to_window:" + special, two)
    w.wait(lambda: look(a) == sorted([[one], sorted([two, special])]), "the tab in that window")
    c.ends()
    for pane, say in ((one, "one"), (two, "two"), (special, "three")):
        a.send(say + "\r", pane)
        a.shows(f"{say}\n{say}", pane)
    a.saved()
    states = [json.loads(cat(f"{w.sessions}/{d}/state.json") or "{}") for d in os.listdir(w.sessions)]
    windows = [v for s in states for v in s.get("windows", []) if not v.get("closed")]
    assert sorted(v.get("class", "") for v in windows) == ["", "org.example.special"], windows
    # And the other way, from another one of that kind, asked by hand from there
    d = w.start("--title=Other", "-e", "bash", "-c", "echo other; exec cat")
    other = w.wait(lambda: d.panes(), "a pane")[0]["pane"]
    d.shows("other", other)
    d.act("tab_to_window:" + one)
    w.wait(lambda: any(look(t) and any({one, other} <= set(v) for v in look(t)) for t in (a, d)), "its tab in the ordinary window")


def sameNumbers(w):
    """Copies of windows had the numbers of the first ones until 28 December 2026. Brought together, one of two programs would be lost: such a window stays."""
    a = w.start()
    one = a.first()
    a.saved()
    a.ends(signal.SIGKILL)
    record = next(d for d in os.listdir(w.sessions) if one in cat(f"{w.sessions}/{d}/state.json"))
    was = json.loads(cat(f"{w.sessions}/{record}/state.json"))
    b = w.start()
    w.wait(lambda: [p["pane"] for p in b.panes()] == [one], "the window")
    copy = "0" * 32
    os.mkdir(f"{w.sessions}/{copy}", 0o700)
    with open(f"{w.sessions}/{copy}/state.json", "w") as f:
        json.dump(dict(was, keep=""), f)
    c = w.start()
    w.wait(lambda: [p["pane"] for p in c.panes()] == [one], "its copy")
    d = w.start()
    d.first()
    for t in (b, c):
        t.send("cat\r", one)
        w.wait(lambda: t.panes()[0]["process"] == "cat", "a program")
    b.act("merge_windows")
    d.ends()  # this one can come
    w.wait(lambda: len(b.panes()) == 2, "the third")
    w.wait(lambda: w.answers(c.path), "the copy to go on")
    for t in (b, c):
        t.send("alive\r", one)
        t.shows("alive\nalive", one)


def several(w):
    """Windows are often an axeTerm each. Closed together they come back together; one closed long before does not."""
    a, b, c = w.start(), w.start(), w.start()
    # Whoever starts next has to know at once that these are here.
    kinds = [json.loads(cat(f"{w.sessions}/{d}/state.json") or "{}").get("kind") for d in os.listdir(w.sessions) if os.path.isdir(f"{w.sessions}/{d}")]
    assert kinds == ["plain"] * 3, kinds
    names = []
    for i, t in enumerate((a, b, c)):
        one = t.first()
        t.send(f"echo window-{i}\r", one)
        t.shows(f"window-{i}", one)
        names.append(one)
    a.act("close_window")
    a.ends()
    # as if that had been a minute ago
    for d in os.listdir(w.sessions):
        f = f"{w.sessions}/{d}/state.json"
        s = json.loads(cat(f) or "{}")
        for one in s.get("windows", []):
            if "closed" in one:
                one["closed"] -= 60000
                with open(f, "w") as out:
                    json.dump(s, out)
    d = w.start()  # others are open: nothing comes back
    assert len(d.panes()) == 1 and d.panes()[0]["pane"] not in names
    d.act("reopen_window")  # unless asked for
    w.wait(lambda: names[0] in [p["pane"] for p in d.panes()], "the closed window")
    d.act("close_window", names[0])
    d.send("exit\r", [p["pane"] for p in d.panes() if p["pane"] != names[0]][0])
    d.ends()
    for t in (b, c):
        t.act("close_window")
        t.ends()
    e = w.start()
    w.wait(lambda: len(e.panes()) >= 2, "the windows")
    assert set(names[1:]) <= {p["pane"] for p in e.panes()}, "missing"
    f = w.start()
    assert len(f.panes()) == 1, "restored twice"


def leaving(w):
    """Whoever types exit is done with it. And somebody who wants a folder gets it."""
    a = w.start()
    a.send("echo secret-text; exit\r", a.first())
    a.ends()
    b = w.start()
    one = b.first()
    assert "secret-text" not in b.text(one) and "restored" not in b.text(one)
    b.act("close_window")
    b.ends()
    c = w.start("--working-directory=" + w.work)
    w.wait(lambda: len(c.panes()) == 2, "the old one and the folder")
    assert one in [p["pane"] for p in c.panes()]
    assert any(os.path.realpath(p["folder"]) == os.path.realpath(w.work) for p in c.panes()), c.panes()


def dropDownFirst(w):
    """Ordinary windows of an axeTerm that began as a drop-down come back with it."""
    a = w.start("--drop-down")
    one = a.first()
    a.act("new_window")
    w.wait(lambda: len(a.panes()) == 2, "the window")
    two = [p["pane"] for p in a.panes() if p["pane"] != one][0]
    a.send("echo in-the-window\r", two)
    a.shows("in-the-window", two)
    a.saved()
    a.act("quit")
    a.ends()
    b = w.start("--drop-down")
    w.wait(lambda: {p["pane"] for p in b.panes()} == {one, two}, "both")
    b.shows("in-the-window", two)


def dropDownLast(w):
    """The last ordinary window comes back, although a drop-down was open for longer."""
    a = w.start()
    one = a.first()
    a.act("new_tab")
    two = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] != one], "the tab")[0]
    a.shows("box$", two)
    subprocess.run([BUILD + "/axeterm", "--drop-down"], env=w.env, timeout=10)
    drop = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in (one, two)], "the drop-down")[0]
    a.shows("box$", drop)
    a.act("close_window", one)
    w.wait(lambda: len(a.panes()) == 1, "the window to close")
    a.act("close_window", drop)
    a.ends()
    b = w.start()
    w.wait(lambda: {one, two} <= {p["pane"] for p in b.panes()}, "both tabs")


def rightOneAnswers(w):
    """Windows are often an axeTerm each, and any of them may have the common address. The desktop's keys reach the right one all the same."""
    def tell(*args):
        return subprocess.run([BUILD + "/axeterm", *args], env=w.env, capture_output=True, text=True, timeout=20)
    all_ = lambda: list({frozenset(p["pane"] for p in t.panes()): t for t in (Term(w, None, s) for s in w.sockets()) if t.panes()}.values())  # one may have several addresses
    a, b, c = w.start(), w.start(), w.start()
    a.first(), b.first()
    three = c.first()
    tell("--drop-down")
    w.wait(lambda: len(a.panes()) == 2, "the drop-down window")
    drop = next(p["pane"] for p in a.panes() if p["pane"] not in (a.first(),))
    a.send("echo in-the-drop-down\r", drop)
    a.shows("in-the-drop-down\n", drop)
    tell("--drop-down")  # away
    tell("--restart")
    for t in (a, b, c): t.ends()
    w.wait(lambda: len(all_()) == 3, "all three")
    time.sleep(1)
    for _ in range(3):
        tell("--drop-down")
        time.sleep(0.5)
        with_it = [t for t in all_() if drop in [p["pane"] for p in t.panes()]]
        assert len(with_it) <= 1 and sum(len(t.panes()) for t in all_()) == 3 + len(with_it), [t.panes() for t in all_()]
    assert with_it, "the drop-down window has not come back"
    with_it[0].shows("in-the-drop-down\n", drop)
    # An action is for the window used last, and also when nobody has the common address
    main = Term(w, None, w.run_ + "/axeterm.sock")
    main.act("quit")
    w.wait(lambda: not w.answers(main.path), "the end of the one with the address")
    left = [t for t in all_()]
    assert left
    done = tell("--action", "new_tab")
    assert done.returncode == 0, done.stderr
    w.wait(lambda: sum(len(t.panes()) for t in all_()) == sum(1 for t in left) + 1 + (1 if any(drop in [p["pane"] for p in t.panes()] for t in left) else 0), "a new tab")


def withoutText(w):
    """restore-lines = 0 also takes away what was written before."""
    a = w.start()
    one = a.first()
    a.send("echo first-text\r", one)
    a.shows("first-text", one)
    a.saved()
    def texts():
        return [f for d in os.listdir(w.sessions) if os.path.isdir(f"{w.sessions}/{d}") for f in os.listdir(f"{w.sessions}/{d}") if f not in ("lock", "state.json")]
    assert texts()
    with open(w.home + "/config", "a") as f:
        f.write("restore-lines = 0\n")
    w.wait(lambda: not texts(), "the text to go")
    a.send("echo second-text\r", one)
    a.saved()
    assert not texts()
    a.act("quit")
    a.ends()
    b = w.start()
    assert b.first() == one
    assert "-text" not in b.text(one), b.text(one)


def screens(w):
    """After a full-screen program has ended, a crash does not bring its picture back."""
    a = w.start()
    one = a.first()
    a.send("printf '\\033[?1049h\\033[2J\\033[5;5HONLY-''ALT'; read x; printf '\\033[?1049l'; echo back-$x\r", one)
    a.shows("ONLY-ALT", one)
    a.saved()
    a.send("word\r", one)
    a.shows("back-word", one)
    a.saved()
    a.ends(signal.SIGKILL)
    b = w.start()
    b.shows("back-word", one)
    b.send("echo on-$((6*7))\r", one)
    b.shows("on-42", one)


def fewLines(w):
    """The empty rows of a tall window are not among the lines that are kept."""
    with open(w.home + "/config", "a") as f:
        f.write("restore-lines = 5\n")
    a = w.start()
    one = a.first()
    a.send("echo short-text\r", one)
    a.shows("\nshort-text", one)
    a.saved()
    a.act("quit")
    a.ends()
    b = w.start()
    b.shows("\nshort-text", one)


def switchedOn(w):
    """Off and on again: from then on it remembers."""
    a = w.start()
    one = a.first()
    a.act("set:restore-session=false")
    w.wait(lambda: not [d for d in os.listdir(w.sessions) if os.path.isdir(f"{w.sessions}/{d}")], "it to forget")
    a.act("set:restore-session=true")
    a.act("new_tab")
    a.send("export KEPT=yes\r", one)
    a.saved()
    names = {p["pane"] for p in a.panes()}
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    w.wait(lambda: {p["pane"] for p in b.panes()} == names, "both tabs")
    b.send("echo kept-$KEPT\r", one)
    b.shows("kept-yes", one)


def twoCrashes(w):
    """What runs in a pane reaches axeTerm at the address it was once given, however often that crashed."""
    a = w.start()
    b = w.start()
    one = b.first()
    address = b.path
    for _ in range(2):
        b.saved()
        b.ends(signal.SIGKILL)
        b = w.start()
        w.wait(lambda: one in [p["pane"] for p in b.panes()], "the pane")
        env = dict(w.env, AXETERM_SOCKET=address, AXETERM_PANE=one)
        w.wait(lambda: subprocess.run([BUILD + "/axectl", "list"], env=env, capture_output=True, text=True).stdout.count(one), "an answer at the old address")


def quickRestart(w):
    """Settings changed right before a restart are kept, and so is what --hold was said of. How a program that
    was taken over ended is not known, so nothing is claimed about it."""
    a = w.start("--hold")
    one = a.first()
    a.saved()
    a.answer("action", action="set:font-size=19")
    a.answer("action", action="restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    assert "font-size = 19" in cat(w.home + "/config"), cat(w.home + "/config")
    b = Term(w, None, a.path)
    b.shows("box$", one)
    time.sleep(1.6)
    b.send("exit 42\r", one)
    b.shows("[finished - press", one)


def longPaths(w):
    """Sockets have short names. Where the usual place is too long, what runs survives all the same."""
    w.run_ = w.dir + "/" + "r" * (83 - len(w.dir) - 1)
    os.mkdir(w.run_, 0o700)
    w.env.update(XDG_RUNTIME_DIR=w.run_)
    a = w.start()
    one = a.first()
    a.send("export KEPT=yes\r", one)
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    b.send("echo kept-$KEPT\r", one)
    b.shows("kept-yes", one)


def keeperGone(w):
    """Who keeps the programs may be gone, too. Then somebody else does it."""
    a = w.start()
    one = a.first()
    a.send("export KEPT=yes\r", one)
    a.saved()
    def keeper():
        for pid in filter(str.isdigit, os.listdir("/proc")):
            try:
                with open(f"/proc/{pid}/cmdline", "rb") as f:
                    words = f.read().split(b"\0")
                with open(f"/proc/{pid}/environ", "rb") as f:
                    if words[1:2] == [b"keep"] and w.dir.encode() in f.read():
                        return int(pid)
            except OSError:
                pass
    old = w.wait(keeper, "a keeper")
    os.kill(old, signal.SIGKILL)
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    b.send("echo kept-$KEPT\r", one)
    b.shows("kept-yes", one)
    # And should axeTerm crash after that
    os.kill(w.wait(keeper, "the next keeper"), signal.SIGKILL)
    w.wait(lambda: not keeper(), "its end")
    os.kill(w.wait(keeper, "a new one"), signal.SIGKILL)
    w.wait(lambda: not keeper(), "its end, too")
    w.wait(keeper, "another one")
    time.sleep(0.3)
    for pid in filter(str.isdigit, os.listdir("/proc")):
        try:
            with open(f"/proc/{pid}/environ", "rb") as f:
                if w.dir.encode() in f.read() and os.readlink(f"/proc/{pid}/exe").startswith(os.path.realpath(BUILD) + "/axeterm"):
                    os.kill(int(pid), signal.SIGKILL)
        except OSError:
            pass
    w.wait(lambda: not w.answers(b.path), "its end")
    c = w.start()
    c.send("echo still-$KEPT\r", one)
    c.shows("still-yes", one)


def keeperIsSlow(w):
    """On a computer with too much to do the keeper may take seconds to answer. What it holds is waited for."""
    a = w.start()
    one = a.first()
    a.send("cat\r", one)
    a.w.wait(lambda: a.panes()[0]["process"] == "cat", "the program")
    a.saved()
    keeper = next(int(p) for p in os.listdir("/proc") if p.isdigit() and cat(f"/proc/{p}/cmdline").startswith("axectl\0keep\0" + w.run_))
    a.ends(signal.SIGKILL)
    os.kill(keeper, signal.SIGSTOP)
    threading.Timer(4.5, os.kill, (keeper, signal.SIGCONT)).start()
    b = w.start()
    w.wait(lambda: [p["process"] for p in b.panes()] == ["cat"], "the program again")
    b.send("still here\r", one)
    b.shows("still here\nstill here", one)


def fewerLines(w):
    """The limit counts for what was saved before it was changed, too."""
    a = w.start()
    one = a.first()
    a.send("seq 101 180\r", one)
    a.shows("180", one)
    a.saved()
    a.act("set:restore-lines=4")
    a.act("quit")
    a.ends()
    b = w.start()
    b.shows("180", one)
    assert "178" in b.text(one) and "176" not in b.text(one) and "101" not in b.text(one), b.text(one)
    # Changed while nothing runs
    b.act("set:restore-lines=1000")
    b.send("seq 201 280\r", one)
    b.shows("280", one)
    b.saved()
    b.act("quit")
    b.ends()
    with open(w.home + "/config") as f:
        text = f.read()
    assert "restore-lines = 1000" in text, text
    with open(w.home + "/config", "w") as f:
        f.write(text.replace("restore-lines = 1000", "restore-lines = 6"))
    c = w.start()
    c.shows("280", one)
    assert "277" in c.text(one) and "274" not in c.text(one) and "201" not in c.text(one), c.text(one)


def programTwice(w):
    """What a window was opened for is offered again, also when axeTerm was restarted in between."""
    a = w.start("-e", "sh", "-c", "sleep 300; echo 'a  b'")
    one = w.wait(a.panes, "a pane")[0]["pane"]
    a.act("new_local_tab")
    w.wait(lambda: len(a.panes()) == 2, "two tabs")
    a.saved()
    for _ in range(2):
        a.act("restart_axeterm")
        time.sleep(0.5)
        w.wait(lambda: w.answers(w.run_ + "/axeterm.sock"), "the next one", 15)
        a = Term(w, None, w.run_ + "/axeterm.sock")
        w.wait(lambda: len(a.panes()) == 2, "both of them")
        a.saved()
    a.act("quit")
    w.wait(lambda: not w.answers(a.path), "its end")
    w.start()
    def other():
        for s in w.sockets():
            t = Term(w, None, s)
            if one in [p["pane"] for p in t.panes()]:
                return t
    b = w.wait(other, "its window")
    b.shows("box$ sh -c 'sleep 300; echo '\\''a  b'\\''" + "'", one)
    time.sleep(1)
    assert b.text(one).count("sleep 300") == 1, b.text(one)


def programAgain(w):
    """Starting the program of a pane again starts that one, also after a restart of axeTerm."""
    a = w.start("-e", "sh", "-c", "echo 'begun  now'; sleep 300")
    one = w.wait(a.panes, "a pane")[0]["pane"]
    a.shows("begun  now", one)
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    b.shows("begun  now", one)
    b.act("restart", one)
    w.wait(lambda: b.text(one).count("begun  now") == 2, "the program once more")


def staysAsSet(w):
    """What is being logged still is after a restart, and what was stopped by hand stays so. A read-only pane stays one."""
    logs = w.home + "/logs"
    with open(w.home + "/config", "a") as f:
        f.write(f"log-directory = {logs}\nlog-format = plain\n")
    everything = lambda: "".join(cat(f"{logs}/{n}") or "" for n in (os.listdir(logs) if os.path.isdir(logs) else []))
    a = w.start()
    one = a.first()
    a.act("split_right")
    two = [p["pane"] for p in a.panes() if p["pane"] != one][0]
    a.shows("box$", two)
    a.act("toggle_logging", two)
    a.send("echo before-$((6*7))\r", one)
    w.wait(lambda: "before-42" in everything(), "the log")
    a.act("split_down", two)
    three = [p["pane"] for p in a.panes() if p["pane"] not in (one, two)][0]
    a.shows("box$", three)
    a.act("toggle_read_only", three)
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    b.shows("before-42", one)
    b.send("echo after-$((6*7))\r", one)
    b.send("echo quiet-$((6*7))\r", two)
    b.shows("quiet-42", two)
    w.wait(lambda: "after-42" in everything(), "the rest in the log")
    assert "quiet-42" not in everything()
    b.send("echo typed\r", three)
    time.sleep(0.3)
    assert "typed" not in b.text(three)
    b.act("toggle_read_only", three)
    b.send("echo again-$((6*7))\r", three)
    b.shows("again-42", three)


def folded(w):
    """What is folded stays so, after a goodbye and after a crash, and opens again."""
    a = w.start()
    one = a.first()
    a.send("seq 501 560\r", one)
    a.shows("\n560", one)
    a.w.wait(lambda: a.text(one).rstrip().endswith("box$"), "the prompt")
    a.act("fold", one)
    a.shows("60 lines", one)
    assert "\n530" not in a.text(one)
    a.act("quit")
    a.ends()
    b = w.start()
    b.shows("60 lines", one)
    b.saved()
    b.ends(signal.SIGKILL)
    c = w.start()
    c.shows("60 lines", one)
    c.act("unfold", one)
    c.shows("\n530\n", one)
    assert "60 lines" not in c.text(one)
    c.send("echo on-$((6*7))\r", one)
    c.shows("on-42", one)


def arranged(w):
    """Windows from a saved arrangement are remembered like all others. Typing it brings is typed once."""
    with open(w.dir + "/a.json", "w") as f:
        json.dump({"windows": [{"current": 1, "tabs": [{"title": "one", "tree": {"cwd": w.work, "type": "echo typed-$((3*3))\r"}}, {"title": "", "tree": {"cwd": w.home}}]}]}, f)
    a = w.start("--arrangement", w.dir + "/a.json")
    w.wait(lambda: len(a.panes()) == 2, "two tabs")
    one = w.wait(lambda: [p["pane"] for p in a.panes() if "typed-9" in a.text(p["pane"])], "what was typed")[0]
    assert a.text(one).count("echo typed-") == 1, a.text(one)
    a.act("quit")
    a.ends()
    b = w.start()
    w.wait(lambda: len(b.panes()) == 2, "two tabs again")
    b.shows("typed-9", one)


def goesOnWithoutText(w):
    """With restore-lines = 0 nothing of the screen is written down. What runs goes on all the same: its command, its end, and what it agreed on with its terminal."""
    with open(w.home + "/config", "a") as f:
        f.write("restore-lines = 0\n")
    with open(w.home + "/asks.py", "w") as f:
        f.write(ASKS)
    os.mkdir(w.home + "/bin")
    with open(w.home + "/bin/notify-send", "w") as f:
        f.write(f'#!/bin/sh\necho "$@" >> {w.home}/told\n')
    os.chmod(w.home + "/bin/notify-send", 0o755)
    w.env["PATH"] = w.home + "/bin:" + w.env["PATH"]
    a = w.start()
    idle = a.first()
    pane = {}
    for k in ("command", "ordinary", "alternate"):
        before = {p["pane"] for p in a.panes()}
        a.act("new_tab")
        pane[k] = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in before], "a tab")[0]
        a.shows("box$", pane[k])
    a.send("echo secret-$((2+3)); read x; echo got-$x; (exit 23)\r", pane["command"])
    a.shows("secret-5", pane["command"])
    a.act("alert_when_done", pane["command"])
    for k in ("ordinary", "alternate"):
        a.send(f"python3 {w.home}/asks.py {k} {w.home}/{k}\r", pane[k])
        w.wait(lambda: os.path.exists(f"{w.home}/{k}1"), "the first answers", 20)
    a.send("echo old-$((3+3)); (exit 19)\r", idle)
    a.shows("old-6", idle)
    a.act("goto_tab:1")
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    w.wait(lambda: b.answer("last_run", pane=idle), "the panes")
    wrong = []
    is_ = lambda what, got, want: got == want or wrong.append(f"{what}: {got!r}, not {want!r}")
    run = lambda p: b.answer("last_run", pane=p)
    is_("running", [t["running"] for t in b.answer("windows")["windows"][0]["tabs"]], [False, True, True, True])
    is_("the last one", (run(idle)["exit_code"], run(idle)["running"]), (19, False))
    is_("it runs", run(pane["command"])["running"], True)
    b.send("pear\r", pane["command"])
    b.shows("got-pear", pane["command"])
    w.wait(lambda: not run(pane["command"])["running"], "its end")
    is_("its end", run(pane["command"])["exit_code"], 23)
    w.wait(lambda: cat(w.home + "/told"), "word of its end", 5)
    is_("word of it", cat(w.home + "/told").count("(23)"), 1)
    b.send("echo next-$((6*8)); (exit 8)\r", idle)
    w.wait(lambda: run(idle)["exit_code"] == 8, "the next command")
    time.sleep(0.3)
    is_("the next command", {k: str(v).strip() for k, v in run(idle).items()}, {"command": "echo next-$((6*8)); (exit 8)", "exit_code": "8", "output": "next-48", "running": "False"})
    for k in ("ordinary", "alternate"):
        open(f"{w.home}/{k}.go", "w").close()
        w.wait(lambda: os.path.exists(f"{w.home}/{k}2"), "the answers afterwards", 20)
        x, y = json.loads(cat(f"{w.home}/{k}1")), json.loads(cat(f"{w.home}/{k}2"))
        for n in x:
            is_(f"{k}, {n}", y[n], x[n])
    b.saved()
    for root, _, files in os.walk(w.sessions):
        for f in files:
            with open(f"{root}/{f}", "rb") as g:
                text = g.read()
            if f not in ("lock", "state.json") or b"secret-5" in text or b"old-6" in text:
                wrong.append(f"written down: {f}")
    assert not wrong, "\n".join(wrong)


def picturesAgain(w):
    """Pictures are saved again when saving is switched on again."""
    with open(w.home + "/pictures.py", "w") as f:
        f.write(PICTURES.split("while not")[0])
    a = w.start()
    one = a.first()
    a.send("python3 pictures.py\r", one)
    a.shows("\nbelow", one)
    a.saved()
    sizes = lambda: sorted(os.path.getsize(f"{r}/{f}") for r, _, l in os.walk(w.sessions) for f in l if f == one + ".img")
    first = sizes()
    assert len(first) == 1 and first[0] > 100, first
    for off, on in (("set:restore-lines=0", "set:restore-lines=10000"), ("set:restore-session=false", "set:restore-session=true"), ("set:restore-lines=900", "set:restore-lines=10000")):
        a.act(off)
        w.wait(lambda: not sizes() or "900" in off, "nothing", 5)
        time.sleep(0.6)
        a.act(on)
        w.wait(lambda: sizes() == first, f"the pictures after {on}, not {sizes()}", 6)
    a.act("quit")
    a.ends()
    b = w.start()
    b.shows("\nbelow", one)
    b.send("echo returned\r", one)
    b.saved()
    assert sizes() == first, sizes()


def halfTheWayIn(w):
    """A program goes to the other screen, and the code for that arrives in two pieces, or is another one of the three. What was on the ordinary screen is not lost with a restart."""
    ways = [(b"\x1b[?1049h"[:n], b"\x1b[?1049h"[n:]) for n in range(1, 8)] + [(b"", b"\x1b[?1047h"), (b"", b"\x1b[?47h"), (b"", b"\x1b[?25l\x1b[?2004;1049h")]
    a = w.start()
    a.first()
    pane = {}
    for n, (x, y) in enumerate(ways):
        with open(f"{w.home}/change{n}.py", "w") as f:
            f.write(f"import os, time\nprint('latest-{n}', flush=True)\nos.write(1, {x!r})\ntime.sleep(.15)\nos.write(1, {y!r} + b'\\x1b[H\\x1b[2Jin-alternate\\r\\n')\ninput()\nos.write(1, b'\\x1b[?1049l\\x1b[?1047l\\x1b[?47l')\nprint('back-now')\n")
        before = {p["pane"] for p in a.panes()}
        a.act("new_tab")
        pane[n] = w.wait(lambda: [p["pane"] for p in a.panes() if p["pane"] not in before], "a tab")[0]
        a.shows("box$", pane[n])
        a.send("echo first-$((1+2))\r", pane[n])
        a.shows("first-3", pane[n])
    a.saved()
    for n in pane:
        a.send(f"python3 change{n}.py\r", pane[n])
    for n in pane:
        a.shows("in-alternate", pane[n])
    a.saved()
    a.act("restart_axeterm")
    a.ends()
    w.wait(lambda: w.answers(a.path), "the next one", 15)
    b = Term(w, None, a.path)
    wrong = []
    for n in pane:
        b.shows("in-alternate", pane[n])
        if not b.answer("last_run", pane=pane[n])["running"]:
            wrong.append(f"{ways[n]}: nothing runs")
        b.send("go\r", pane[n])
    for n in pane:
        b.shows("back-now", pane[n])
        if f"latest-{n}" not in b.text(pane[n]):
            wrong.append(f"{ways[n]}: {b.text(pane[n])!r}")
    assert not wrong, "\n".join(wrong)


def outputEnds(w):
    """Where the output of a command ended is known after a restart, too: a prompt that says something is no part of it."""
    with open(w.home + "/.bashrc", "a") as f:
        f.write("PROMPT_COMMAND='echo ready for more'\n")
    a = w.start()
    one = a.first()
    want = []
    long = "x" * (a.answer("list")["panes"][0].get("cols") or 80)
    for command, output in (("printf no-end", "no-end"), ("true", ""), (f"printf '{long}'", long), (f"printf 'a{long}b'", f"a{long}b"), ("echo last; false", "last")):
        a.send(command + "\r", one)
        w.wait(lambda: (a.answer("last_run", pane=one) or {}).get("command") == command and not a.answer("last_run", pane=one)["running"], command)
        time.sleep(0.2)
        r = a.answer("last_run", pane=one)
        assert r["output"].strip() == output, r
    a.saved()
    a.act("restart_axeterm")
    a.p.wait(10)
    b = Term(w, a.p, a.path)
    r = w.wait(lambda: b.answer("last_run", pane=one), "the next one")
    assert r["output"].strip() == "last", r
    assert r["exit_code"] == 1, r
    b.send("printf again\r", one)
    w.wait(lambda: b.answer("last_run", pane=one)["command"] == "printf again" and not b.answer("last_run", pane=one)["running"], "another command")
    time.sleep(0.2)
    assert b.answer("last_run", pane=one)["output"].strip() == "again"


def arrangedAll(w):
    """An arrangement has the windows of every axeTerm, and where they were on the desktop."""
    h = Hyprland(w, 0)
    a, b = w.start(), w.start()
    own = w.start("--title=Special", "-e", "sleep", "1000")  # opened for a program: that is no part of it
    a.first(), b.first()
    b.act("split_right")
    b.act("new_window")
    w.wait(lambda: len(b.panes()) == 3, "the second window")
    for t in (a, b, b): h.appear(t.p.pid)
    one, two, three = h.ours(a.p.pid) + h.ours(b.p.pid)
    one["workspace"], two["workspace"], three["workspace"] = {"name": "2"}, {"name": "3"}, {"name": "work"}
    three.update(floating=True, at=[30, 40], size=[500, 300])
    a.act("save_arrangement:all of it")
    f = w.dir + "/state/axeterm/arrangements/all of it.json"
    saved = w.wait(lambda: json.loads(cat(f) or "{}").get("windows"), "the arrangement")
    what = [(x["place"]["workspace"], x["place"]["floating"], len(x["tabs"])) for x in saved]
    assert what == [("2", False, 1), ("3", False, 1), ("work", True, 1)], saved
    assert not any(k in x["place"] for x in saved for k in ("address", "front")), saved
    a.act("save_arrangement:only once")  # several addresses, one axeTerm
    assert len(w.wait(lambda: json.loads(cat(f.replace("all of it", "only once")) or "{}").get("windows"), "the second one")) == 3
    ids = {p["pane"] for t in (a, b) for p in t.panes()}
    h.each = 3
    c = w.start("--arrangement", "all of it")  # while the others are still there
    w.wait(lambda: len(c.panes()) == 4, "all windows")
    assert not ids & {p["pane"] for p in c.panes()}, "the same number twice"
    w.wait(lambda: sorted(x["workspace"]["name"] for x in h.ours(c.p.pid)) == ["2", "3", "work"], "their workspaces")
    w.wait(lambda: [(x["at"], x["floating"]) for x in h.ours(c.p.pid) if x["workspace"]["name"] == "work"] == [([30, 40], True)], "its place")
    assert len(own.panes()) == 1
    # Opened in an axeTerm that has windows already: those stay where they are
    was = [dict(x) for x in h.ours(a.p.pid)]
    assert len(was) == 1 and was[0]["workspace"]["name"] == "2"
    was[0]["workspace"] = h.ours(a.p.pid)[0]["workspace"] = {"name": "9"}
    a.act("restore_arrangement:all of it")
    w.wait(lambda: len(a.panes()) == 5, "all windows here, too")
    for _ in range(3): h.appear(a.p.pid)
    w.wait(lambda: sorted(x["workspace"]["name"] for x in h.ours(a.p.pid)[1:]) == ["2", "3", "work"], "their workspaces")
    time.sleep(0.3)
    assert h.ours(a.p.pid)[0]["workspace"] == {"name": "9"} and not h.ours(a.p.pid)[0]["floating"], h.ours(a.p.pid)
    a.act("merge_windows")
    w.wait(lambda: len(a.panes()) == 12, "everything in one")
    assert len({p["pane"] for p in a.panes()}) == 12 and len(own.panes()) == 1


def groupsIn(w, name):
    """The groups of the tabs in each window of a saved arrangement, or None if there is none that can be read."""
    try:
        return [[t["group"] for t in x["tabs"]] for x in json.loads(cat(f"{w.dir}/state/axeterm/arrangements/{name}.json"))["windows"]]
    except (ValueError, KeyError):
        return None


def groupsOpen(t):
    return sorted([x["group"] for x in v["tabs"]] for v in t.answer("windows")["windows"])


def arrangedPatiently(w):
    """One that does not answer is not left out of a saved arrangement: what was saved before stays."""
    a, b = w.start(), w.start()
    a.act("group_tab:local")
    b.act("group_tab:peer")
    a.act("save_arrangement:all")
    both = [["local"], ["peer"]]
    w.wait(lambda: groupsIn(w, "all") == both, "both of them")
    b.p.send_signal(signal.SIGSTOP)
    try:
        a.act("save_arrangement:all")
        time.sleep(2.8)
        assert groupsIn(w, "all") == both, groupsIn(w, "all")
        r = w.run("--save-arrangement", "all")
        assert r.returncode and "answer" in r.stderr, r
    finally:
        b.p.send_signal(signal.SIGCONT)
    a.act("new_tab")
    a.act("group_tab:more")
    a.act("save_arrangement:all")
    w.wait(lambda: groupsIn(w, "all") == [["local", "more"], ["peer"]], "both again")


def arrangedInOrder(w):
    """What is saved is what was there when somebody said so, the latest one stays, and whoever opens it at once gets that one."""
    a, b = w.start(), w.start()
    a.act("group_tab:local")
    b.act("group_tab:peer")
    a.act("chain:save_arrangement:work|save_window:work")
    time.sleep(1)
    assert groupsIn(w, "work") == [["local"]], groupsIn(w, "work")
    a.act("chain:save_window:work|save_arrangement:work")
    w.wait(lambda: groupsIn(w, "work") == [["local"], ["peer"]], "the later one")
    a.act("new_tab")
    a.act("group_tab:target")
    a.act("chain:save_arrangement:before|close_tab")
    w.wait(lambda: groupsIn(w, "before"), "the arrangement")
    assert groupsIn(w, "before") == [["local", "target"], ["peer"]], groupsIn(w, "before")
    for how, came in (("save_window", [["local", "new"]]), ("save_arrangement", [["local", "new"], ["peer"]])):
        a.act(how + ":again")
        w.wait(lambda: groupsIn(w, "again"), "the first one")
        a.act("new_tab")
        a.act("group_tab:new")
        was = groupsOpen(a)
        a.act(f"chain:{how}:again|restore_arrangement:again")
        w.wait(lambda: groupsOpen(a) == sorted(was + came), f"{came} on top of {was}, not {groupsOpen(a)}")
        for v in range(len(came)):
            a.act("close_window")
        w.wait(lambda: groupsOpen(a) == was, "only the first window")
        a.act("close_tab")
        w.wait(lambda: groupsOpen(a) == [["local"]], "only the first tab")


def arrangedWhoever(w):
    """Whoever is asked, the same windows are saved: not those that were opened for a program, and not the drop-down."""
    a, b = w.start(), w.start()
    own = w.start("--title=Special", "-e", "sleep", "1000")
    a.act("group_tab:local")
    b.act("group_tab:peer")
    own.act("group_tab:special")
    a.act("save_arrangement:one")
    own.act("save_arrangement:two")
    for name in ("one", "two"):
        w.wait(lambda: groupsIn(w, name), name)
        assert sorted(groupsIn(w, name)) == [["local"], ["peer"]], groupsIn(w, name)
    own.act("save_window:three")  # but that one, if somebody wants it
    w.wait(lambda: groupsIn(w, "three") == [["special"]], "the window itself")
    for t in (a, b):
        t.act("quit")
        t.ends()
    own.act("save_arrangement:one")  # nothing to save: what was there stays
    own.act("quit")
    own.ends()
    drop = w.start("--drop-down")
    drop.act("group_tab:drop")
    drop.act("save_arrangement:one")
    drop.act("save_arrangement:never")
    time.sleep(1)
    assert sorted(groupsIn(w, "one")) == [["local"], ["peer"]], groupsIn(w, "one")
    assert groupsIn(w, "never") is None
    r = w.run("--save-arrangement", "one")
    assert r.returncode and "window" in r.stderr, r
    drop.act("save_window:never")
    w.wait(lambda: groupsIn(w, "never") == [["drop"]], "the drop-down itself")


def arrangedFromOutside(w):
    """axeterm --save-arrangement says whether it worked, and only when it is done."""
    a = w.start()
    a.act("group_tab:local")
    folder = w.dir + "/state/axeterm/arrangements"
    with open(folder, "w") as f:
        f.write("blocked")
    r = w.run("--save-arrangement", "work")
    assert r.returncode and folder in r.stderr, r
    assert cat(folder) == "blocked"
    os.remove(folder)
    for name in ("   ", ""):
        r = w.run("--save-arrangement", name)
        assert r.returncode and "name" in r.stderr, r
    assert not os.path.exists(folder) or not os.listdir(folder)
    b = w.start()
    b.act("group_tab:peer")
    for i in range(5):
        r = w.run("--save-arrangement", f"work {i}")
        assert not r.returncode and not r.stderr, r
        assert sorted(groupsIn(w, f"work {i}") or []) == [["local"], ["peer"]], groupsIn(w, f"work {i}")  # there already


def withoutWindow(w):
    """With keep-running an axeTerm stays when its last window is closed, and opens one again when somebody wants it. One that was opened for a program ends with it."""
    with open(w.home + "/config", "a") as f:
        f.write("keep-running = true\n")
    w.start("-e", "sleep", "1").ends()
    a = w.start()
    a.first()
    ask = lambda *args: subprocess.run([BUILD + "/axeterm", *args, "--config", w.home + "/config"], env=w.env, capture_output=True, text=True, timeout=10)
    a.act("close_window")
    w.wait(lambda: not a.panes(), "the end of the window")
    time.sleep(0.5)
    assert a.p.poll() is None, "it is gone"
    ask("--action", "new_window")
    w.wait(lambda: len(a.panes()) == 1, "a window again")
    a.act("close_window")
    w.wait(lambda: not a.panes(), "the end of that one")
    ask("--restart")  # there is nothing to keep, and whoever wants a window next gets the new version
    a.ends()


def withoutScreen(w):
    """Over ssh there is no screen. What only says something, or tells it to the axeTerm that runs, works all the same."""
    a = w.start()
    a.first()
    bare = {k: v for k, v in w.env.items() if k not in ("QT_QPA_PLATFORM", "WAYLAND_DISPLAY", "DISPLAY")}
    run = lambda *args: subprocess.run([BUILD + "/axeterm", *args], env=bare, capture_output=True, text=True, timeout=10)
    r = run("--version")
    assert r.returncode == 0 and r.stdout.startswith("axeTerm "), r
    r = run("--help")
    assert r.returncode == 0 and "--drop-down" in r.stdout, r
    r = run("--action", "new_tab")
    assert r.returncode == 0, r
    w.wait(lambda: len(a.panes()) == 2, "the new tab")
    a.act("quit")
    a.ends()
    r = run("--action=new_tab")
    assert r.returncode == 1 and "not running" in r.stderr, r


def switchedOff(w):
    with open(w.home + "/config", "a") as f:
        f.write("restore-session = false\n")
    a = w.start()
    one = a.first()
    a.send("echo not-kept\r", one)
    a.shows("not-kept", one)
    time.sleep(1)
    a.act("quit")
    a.ends()
    assert not os.listdir(w.sessions), os.listdir(w.sessions)
    b = w.start()
    assert b.panes()[0]["pane"] != one


def programs(w):
    """A window opened for a program: a chat goes on, anything else does not run twice."""
    os.makedirs(w.home + "/bin")
    chat = "0a1b2c3d-1111-2222-3333-444455556666"
    os.makedirs(w.home + "/.claude/sessions")
    os.makedirs(w.home + "/.claude/projects/-x")
    open(f"{w.home}/.claude/projects/-x/{chat}.jsonl", "w").close()
    with open(w.home + "/bin/claude", "w") as f:  # keeps its name for whoever looks
        f.write("#!/bin/bash\necho \"claude runs with: $*\"\necho '{\"sessionId\":\"" + chat + "\"}' > ~/.claude/sessions/$$.json\nwhile read x; do echo; done\n")
    os.chmod(w.home + "/bin/claude", 0o755)
    w.env["PATH"] = w.home + "/bin:" + w.env["PATH"]
    a = w.start("--class=org.some.agent", "-e", "claude", "--permission-mode", "auto", "do something")
    one = w.wait(a.panes, "a pane")[0]["pane"]
    a.shows("claude runs with: --permission-mode auto do something", one)
    b = w.start("-e", "sleep", "1000")
    w.wait(b.panes, "a pane")
    c = w.start()
    two = c.first()
    c.send("claude --model opus\r", two)
    c.shows("claude runs with: --model opus", two)
    time.sleep(0.5)
    for t in (a, b, c):
        t.act("close_window")
        t.ends()
    d = w.start()
    d.shows(f"claude runs with: --model opus --resume {chat}", two)
    assert len(d.panes()) == 1, d.panes()
    def other():
        for s in w.sockets():
            t = Term(w, None, s)
            if one in [p["pane"] for p in t.panes()]:
                return t
    e = w.wait(other, "the window of the agent")
    e.shows(f"claude runs with: --permission-mode auto --resume {chat}", one)


def python(w, code, env=None, secs=30):
    e = dict(w.env, PYTHONPATH=os.path.join(os.path.dirname(os.path.abspath(__file__)), "../resources/python"), PYTHONDONTWRITEBYTECODE="1", **(env or {}))
    r = subprocess.run([sys.executable, "-c", "import asyncio, axeterm\nasync def main(app):\n" + "".join("    " + l + "\n" for l in code.strip().split("\n")) + "axeterm.run(main)"],
                       env={k: v for k, v in e.items() if v is not None}, capture_output=True, text=True, timeout=secs, cwd="/")
    assert r.returncode == 0, r.stderr[-1500:]
    return r.stdout.strip().split("\n")


def scripts(w):
    """Python and axectl from outside get the pane they mean, and hear of what happened."""
    a = w.start()
    one = a.first()
    out = python(w, """
first = await app.pane()
new = await app.new_window()
print(new.id != first.id, len(await app.panes()))
tab = await new.perform("new_tab")
await tab.perform("bury_tab")
await tab.focus()
side = await tab.split()
print(len({first.id, new.id, tab.id, side.id}), len(await app.panes()))
await asyncio.sleep(1)
for i in range(4):
    await first.send_line(f"echo done-{i}; (exit {i})")
    await asyncio.sleep(.4)  # it is over before anybody asks
    done = await asyncio.wait_for(first.wait_for("command_finished"), 15)
    print(done["exit_code"], f"done-{i}" in done["command"])
await side.close()
try: await asyncio.wait_for(side.wait_for("title"), 15)
except axeterm.Error as e: print(e)
""")
    assert out == ["True 2", "4 4", "0 True", "1 True", "2 True", "3 True", "the pane is gone"], out
    # Refused: at once, every time, and without being stuck afterwards
    with open(w.home + "/config") as f:
        config = f.read()
    with open(w.home + "/config", "w") as f:
        f.write(config.replace("api = true", "api = false"))
    w.wait(lambda: a.answer("list") is None, "the door to shut")
    out = python(w, """
async def ask():
    try: await asyncio.wait_for(anext(app.events("title")), 2)
    except Exception as e: return type(e).__name__
print(await ask(), await ask(), *await asyncio.gather(ask(), ask()))
""")
    assert out == ["Error Error Error Error"], out
    r = subprocess.run([BUILD + "/axectl", "events"], env=w.env, capture_output=True, text=True, timeout=4)
    assert r.returncode == 1 and not r.stdout and "not allowed" in r.stderr, r
    with open(w.home + "/config", "w") as f:
        f.write(config)
    w.wait(lambda: a.answer("list") is not None, "the door to open")
    p = subprocess.Popen([BUILD + "/axectl", "events"], env=w.env, stdout=subprocess.PIPE, text=True)
    w.started.append(p)
    assert '"ok":true' in p.stdout.readline()
    time.sleep(5.5)  # longer than an answer may take
    a.send("true news\r", one)
    w.wait(lambda: "true news" in p.stdout.readline(), "the event")
    # The arguments of a program, the empty ones as well
    with open(w.home + "/args.py", "w") as f:
        f.write("import sys\nprint('ARGS', sys.argv[1:], flush=True)\nsys.stdin.read()\n")
    args = ["", "hello", "", "two words", 'x"y', "--flag", "--reverse", "-reverse", "--version", "-e", ""]
    b = w.start("-e", "python3", w.home + "/args.py", *args)
    b.shows(repr(args), w.wait(b.panes, "a pane")[0]["pane"])


def atOnce(w):
    """Several that start in the same moment can all be reached."""
    env = dict(w.env)
    with open(w.dir + "/slow.c", "w") as f:  # their sockets take a while to appear, so that they get in each other's way
        f.write("""#define _GNU_SOURCE
#include <dlfcn.h>
#include <sys/socket.h>
#include <unistd.h>
int bind(int fd, const struct sockaddr *a, socklen_t n) {
    int (*real)(int, const struct sockaddr *, socklen_t) = dlsym(RTLD_NEXT, "bind");
    if (a->sa_family == AF_UNIX) usleep(300000);
    return real(fd, a, n);
}
""")
    if shutil.which("cc") and subprocess.run(["cc", "-shared", "-fPIC", w.dir + "/slow.c", "-o", w.dir + "/slow.so", "-ldl"]).returncode == 0:
        env["LD_PRELOAD"] = w.dir + "/slow.so"
    for _ in range(3):
        w.started.append(subprocess.Popen([BUILD + "/axeterm", "--config", w.home + "/config"], env=env, cwd="/", stdin=subprocess.DEVNULL))
    w.wait(lambda: sum(len(Term(w, None, s).panes()) for s in w.sockets() if w.answers(s)) == 3, "all three")


def fullDisk(w):
    """What cannot be written down again is not thrown away."""
    a = w.start()
    one = a.first()
    a.send("echo do-not-lose-me\r", one)
    a.act("new_tab")
    a.saved()
    a.act("quit")
    a.ends()
    def full():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (0, resource.RLIM_INFINITY))
    b = w.start(before=full)
    b.shows("do-not-lose-me", one)
    assert len(b.panes()) == 2, b.panes()
    b.ends(signal.SIGKILL)
    c = w.start(before=full)  # still full
    c.shows("do-not-lose-me", one)
    resource.prlimit(c.p.pid, resource.RLIMIT_FSIZE, (resource.RLIM_INFINITY, resource.RLIM_INFINITY))
    c.act("new_tab")
    c.saved()
    c.ends(signal.SIGKILL)
    d = w.start()
    w.wait(lambda: len(d.panes()) == 3, "three tabs")
    d.shows("do-not-lose-me", one)
    d.act("quit")
    d.ends()
    records = [d for d in os.listdir(w.sessions) if os.path.exists(f"{w.sessions}/{d}/state.json")]
    assert len(records) == 1, records  # the old ones are gone in the end


def startsLight(w):
    """What nobody has opened yet is not read: neither the settings nor the parts of Qt that only they need. It would take longer until the window is there."""
    a = w.start()
    a.first()
    heavy = ("libqtquickdialogsplugin", "libqtquickcontrols2basicstyleplugin")
    has = lambda: [h for h in heavy if h in cat(f"/proc/{a.p.pid}/maps")]
    assert not has(), has()
    assert "graphicaleffects" not in cat(f"/proc/{a.p.pid}/maps").lower()  # of Qt 5, for the glow
    a.act("settings")
    w.wait(lambda: len(has()) == 2, "the settings")


def slowDisk(w):
    """A disk with a lot to do takes seconds for everything. Nobody has to wait for it, and nothing is lost."""
    a = w.start()  # with the first start Qt compiles the interface, and writes that down
    a.first()
    a.act("quit")
    a.ends()
    log = w.dir + "/waited"
    w.env.update(LD_PRELOAD=BUILD + "/libslowdisk.so", SLOW_DISK_MS="1200", SLOW_DISK_LOG=log)
    b = w.start()
    one = b.first()
    b.send(f"cd {w.work}; echo text-$((40+2))\r", one)
    b.shows("text-42", one)
    b.act("copy_last_output")
    b.act("new_tab")
    b.act("split_right")
    ids = {p["pane"] for p in b.panes()}
    assert len(ids) == 3, ids
    for size in range(12, 18):
        b.answer("option", name="font-size", value=size)
    w.wait(lambda: "font-size = 17" in cat(w.home + "/config"), "the setting on the disk", 20)
    b.act("close_tab")
    b.act("reopen_tab")
    b.act("new_window")
    b.act("close_window")
    b.act("reopen_window")
    ids = {p["pane"] for p in b.panes()}
    time.sleep(12)  # everything has got there
    b.act("new_tab")
    time.sleep(0.6)  # and this is on its way
    b.ends(signal.SIGKILL)
    c = w.start()
    w.wait(lambda: {p["pane"] for p in c.panes()} >= ids, "all of it")
    c.shows("text-42", one)
    time.sleep(6)
    began = time.time()
    c.act("restart_axeterm")
    c.ends()
    assert time.time() - began < 6, "the disk held up the restart"
    d = w.wait(lambda: [t for t in (Term(w, None, s) for s in w.sockets()) if {p["pane"] for p in t.panes()} >= ids], "the next one", 20)[0]
    d.shows("text-42", one)
    d.act("quit")
    time.sleep(1)
    waited = cat(log).splitlines()
    assert len(waited) > 8 and any("commands" in l or "folders" in l for l in waited), waited
    assert not [l for l in waited if l.startswith("main")], [l for l in waited if l.startswith("main")]


def elevenWindows(w):
    """All windows of one goodbye come back, however many. Of those closed long before, the last ten can be reopened."""
    a = w.start()
    one = a.first()
    a.send("echo never-lose-$((310+2))\r", one)
    a.shows("never-lose-312", one)
    for _ in range(12):
        a.act("new_window")
    w.wait(lambda: len(a.panes()) == 13, "the windows")
    ids = {p["pane"] for p in a.panes()}
    a.act("quit")
    a.ends()
    b = w.start()
    w.wait(lambda: {p["pane"] for p in b.panes()} == ids, "all of them")
    b.shows("never-lose-312", one)


def writeRetry(w):
    """A text that could not be written is written later, also if nothing more is printed."""
    unlimited = (resource.RLIM_INFINITY, resource.RLIM_INFINITY)
    a = w.start(before=lambda: signal.signal(signal.SIGXFSZ, signal.SIG_IGN))
    one = a.first()
    a.send("echo initial-$((6*7))\r", one)
    a.shows("initial-42", one)
    a.saved()
    resource.prlimit(a.p.pid, resource.RLIMIT_FSIZE, (0, resource.RLIM_INFINITY))
    a.send("echo updated-$((6*7))\r", one)
    a.shows("updated-42", one)
    a.saved()
    resource.prlimit(a.p.pid, resource.RLIMIT_FSIZE, unlimited)
    a.act("new_tab")
    time.sleep(5)
    a.ends(signal.SIGKILL)  # no goodbye that would write it after all
    b = w.start()
    w.wait(lambda: len(b.panes()) == 2, "both tabs")
    b.shows("updated-42", one)


def damaged(w):
    """Whatever is in the record: there is a terminal, and what is not damaged comes back."""
    a = w.start()
    one = a.first()
    a.send("echo still-here\r", one)
    a.act("split_right")
    a.act("new_float")
    a.act("new_tab")
    a.saved()
    a.act("quit")
    a.ends()
    d = [w.sessions + "/" + x for x in os.listdir(w.sessions) if x != "lock"][0]
    shutil.copytree(d, w.dir + "/good")
    with open(d + "/state.json") as f:
        good = f.read()
    def spoil(change):
        s = json.loads(good)
        change(s["windows"][0])
        return json.dumps(s)
    def tab(t, **with_):
        t["tabs"][0].update(with_)
    cases = [  # and whether the text of the first pane still has to be there
        (spoil(lambda x: x.update(size=[[[]], 660], at=None, id=7, current="x", folded={"a": 1}, used=[])), True),
        (spoil(lambda x: tab(x, title=5, tint=[1], group=None, floats=[None, {"pane": 3}, {"x": "a", "pane": {}}], order=3, current={}, zoomed="yes")), True),
        (spoil(lambda x: x["tabs"][0]["tree"].update(b=None, ratio="wide", across=[])), True),
        (spoil(lambda x: x["tabs"].insert(0, {"tree": {}})), True),
        (spoil(lambda x: x["tabs"][0]["tree"]["a"].update(cwd=9, font="big", type=[], givenTitle={}, profile=1e300, reports=3)), True),
        (spoil(lambda x: tab(x, tree=[])), False),
        (spoil(lambda x: x["tabs"][1].update(tree={"id": "../../../x"})), True),
        (spoil(lambda x: x.update(tabs={"0": 1})), False),
        (good[:len(good) // 2], False),
        ("[]", False),
    ]
    for i, (state, text) in enumerate(cases):
        shutil.rmtree(w.sessions)
        os.mkdir(w.sessions)
        shutil.copytree(w.dir + "/good", d)
        with open(d + "/state.json", "w") as f:
            f.write(state)
        b = w.start()
        pane = w.wait(b.panes, f"a terminal in case {i}")[0]["pane"]
        if text:
            b.shows("still-here", one)
        else:
            b.shows("box$", pane)
        b.act("new_tab")
        b.act("quit")
        b.ends()


def wrongDoor(w):
    """A program whose axeTerm was replaced finds its pane, although somebody else has the socket it knows."""
    a, b = w.start(), w.start()
    a.first()
    two = b.first()
    busy(b, two)
    def ctl(sock, *args, given=None):
        env = dict(w.env, AXETERM_PANE=two, AXETERM_SOCKET=sock)
        return subprocess.run([BUILD + "/axectl", *args], env=env, input=given, capture_output=True, text=True, timeout=10)
    for sock in (a.path, a.path + "-1", w.run_ + "/axeterm.sock"):  # another one, nobody, another one
        r = ctl(sock, "text")
        assert r.returncode == 0 and "box$" in r.stdout, r
        ctl(sock, "hook", "claude", given=json.dumps({"hook_event_name": "UserPromptSubmit", "prompt": "for " + sock[-3:]}))
        assert b.panes()[0]["agent"]["task"] == "for " + sock[-3:], b.panes()
    assert "agent" not in a.panes()[0] or not a.panes()[0]["agent"]
    r = subprocess.run([BUILD + "/axectl", "text", "nonsense"], env=w.env, capture_output=True, text=True, timeout=10)
    assert r.returncode == 1 and "no such pane" in r.stderr, r


def nowhere(w):
    """Without XDG_RUNTIME_DIR everybody still looks in the same place."""
    os.mkdir(w.dir + "/tmp")
    del w.env["XDG_RUNTIME_DIR"]
    w.env["TMPDIR"] = w.dir + "/tmp/"
    p = subprocess.Popen([BUILD + "/axeterm", "--config", w.home + "/config"], env=w.env, cwd="/", stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    w.started.append(p)
    ctl = lambda: subprocess.run([BUILD + "/axectl", "list"], env=w.env, capture_output=True, text=True)
    w.wait(lambda: ctl().returncode == 0, "axectl to find it")
    assert python(w, "print(len(await app.panes()))") == ["1"]


def reconnecting(w):
    """ssh after a lost connection starts with the same signals as the first one."""
    os.mkdir(w.home + "/bin")
    with open(w.home + "/bin/ssh", "w") as f:
        f.write("""#!/usr/bin/python3
import os, signal, sys, time
if "-G" in sys.argv:
    print("host fixture\\ncontrolpath none\\nrequesttty auto"); sys.exit(0)
print("signals", signal.getsignal(signal.SIGINT) is not signal.SIG_IGN, signal.getsignal(signal.SIGQUIT) is not signal.SIG_IGN, flush=True)
time.sleep(5.5)
sys.exit(255)
""")
    os.chmod(w.home + "/bin/ssh", 0o755)
    w.env["PATH"] = w.home + "/bin:" + w.env["PATH"]
    a = w.start()
    one = a.first()
    a.send(BUILD + "/axectl ssh fixture\r", one)
    a.shows("signals True True", one)
    a.shows("Enter connects again", one)
    a.send("\r", one)
    w.wait(lambda: a.text(one).count("signals True True") == 2, "the second one")
    w.wait(lambda: a.text(one).count("Enter connects again") == 2, "the end of it")
    a.send("\x03", one)
    w.wait(lambda: a.text(one).rstrip().endswith("box$"), "Ctrl+C to end it")


SCENARIOS = {f.__name__: f for f in (quitting, withoutWindow, withoutScreen, quietChanges, zoomedAway, jobsAreKnown, tmuxGoesOn, tmuxEndedMeanwhile, agreementsHold, fullScreenIsOver, wildNumbers, commandGoesOn, picturesComeBack, inTheMiddle, signsStay, noRoomForThreads, crashing, crashingAtOnce, backAtOnce, terminating, restarting, renewing, inAService, nextOneFails, noGapBetween, onHyprland, addresses, agentsEverywhere, listedEverywhere, foundEverywhere, allInOne, gatheredHalfway, addressesGo, killedInBetween, tabsChangeHands, programsInTabs, openedForAProgram, sameNumbers, several, leaving, dropDownFirst, dropDownLast, rightOneAnswers, withoutText, screens, fewLines, switchedOn, twoCrashes, quickRestart, longPaths, keeperGone, keeperIsSlow, fewerLines, programTwice, programAgain, staysAsSet, folded, arranged, outputEnds, goesOnWithoutText, picturesAgain, halfTheWayIn, arrangedAll, arrangedPatiently, arrangedInOrder, arrangedWhoever, arrangedFromOutside, switchedOff, programs, scripts, atOnce, fullDisk, slowDisk, startsLight, elevenWindows, writeRetry, damaged, wrongDoor, nowhere, reconnecting)}
if __name__ == "__main__":
    if len(sys.argv) < 3:
        print(" ".join(SCENARIOS))
    else:
        signal.signal(signal.SIGTERM, lambda *_: sys.exit(1))  # stopped by a timeout: clean up all the same
        world = World()
        try:
            SCENARIOS[sys.argv[2]](world)
        finally:
            world.end()
        print("fine")
