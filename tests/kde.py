#!/usr/bin/env python3
"""kde.py <build folder>: windows keep their place on KDE. In a KWin of its own that shows nothing, on a message bus of its own."""
import importlib.util, json, os, re, shutil, signal, subprocess, sys

if not all(map(shutil.which, ("kwin_wayland", "dbus-daemon", "gdbus"))):
    sys.exit(77)
spec = importlib.util.spec_from_file_location("restore", os.path.join(os.path.dirname(os.path.abspath(__file__)), "restore.py"))
restore = importlib.util.module_from_spec(spec)
spec.loader.exec_module(restore)

w = restore.World("look = plain\nwindow-width = 700\nwindow-height = 420\n")
bus = f"unix:path={w.dir}/bus"
w.env.update(DBUS_SESSION_BUS_ADDRESS=bus, WAYLAND_DISPLAY="axeterm-test", XDG_CURRENT_DESKTOP="KDE", XDG_CONFIG_HOME=w.dir + "/config", XDG_CACHE_HOME=w.dir + "/cache", XDG_DATA_HOME=w.dir + "/data")
del w.env["QT_QPA_PLATFORM"], w.env["QSG_RHI_BACKEND"]
said = w.dir + "/kwin.log"
helpers = []
count = 0
ids = []  # of the windows, when we last looked


def script(js):
    """Runs something in KWin and gives back what it printed as JSON."""
    global count, ids
    count += 1
    path = f"{w.dir}/{count}.js"
    with open(path, "w") as f:
        f.write("const l = workspace.windowList().filter(w => w.normalWindow);\n" + js + f'\nprint("SAID{count} " + JSON.stringify(l.map(w => {{ const g = w.frameGeometry; return [Math.round(g.x), Math.round(g.y), Math.round(g.width), Math.round(g.height), w.maximizeMode, w.keepAbove, w.desktops.map(d => d.name).join(), String(w.internalId)]; }})) + " END");')
    call = ["gdbus", "call", "--session", "--dest", "org.kde.KWin", "--object-path", "/Scripting", "--method", "org.kde.kwin.Scripting."]
    for method in (["loadScript", path, f"test{count}"], ["start"]):
        subprocess.run([*call[:-1], call[-1] + method[0], *method[1:]], env=w.env, check=True, capture_output=True, timeout=10)
    all_ = json.loads(w.wait(lambda: re.search(rf"SAID{count} (.*) END", restore.cat(said)), "KWin's script")[1])
    ids = [x.pop() for x in all_]
    return all_


def same(was, how):
    try:
        w.wait(lambda: sorted(script("")) == sorted(was), "", 8)
    except AssertionError:
        raise AssertionError(f"{how}: they were at {sorted(was)} and are at {sorted(script(''))}")


def alive():
    return [p for p in filter(str.isdigit, os.listdir("/proc")) if restore.cat(f"/proc/{p}/comm").strip() == "axeterm" and w.dir in restore.cat(f"/proc/{p}/environ")]


def nothing_left(how):
    """KWin keeps a script when its program is gone, so ours have to go by themselves."""
    def loaded(p):
        return "true" in subprocess.run(["gdbus", "call", "--session", "--dest", "org.kde.KWin", "--object-path", "/Scripting", "--method", "org.kde.kwin.Scripting.isScriptLoaded", f"axeterm-{p}"], env=w.env, capture_output=True, text=True, timeout=10).stdout
    now = alive()
    assert now and all(map(loaded, now)), "the script does not run"
    try:
        w.wait(lambda: not any(loaded(p) for p in seen if p not in now), "", 5)
    except AssertionError:
        raise AssertionError(f"{how}: our script is still in KWin")
    seen.update(now)


seen = set()  # every axeTerm there was
try:
    # A bus that starts nobody: the portals and wallets of the real KDE would come, find no screen, and fill the list of crashes
    with open(w.dir + "/bus.conf", "w") as f:
        f.write(f"""<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>{bus}</listen><auth>EXTERNAL</auth>
<policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>""")
    helpers.append(subprocess.Popen(["dbus-daemon", "--nofork", "--config-file=" + w.dir + "/bus.conf"], env=w.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL))
    w.wait(lambda: os.path.exists(w.dir + "/bus"), "a message bus")
    with open(said, "w") as f:
        wm = {k: v for k, v in w.env.items() if k != "WAYLAND_DISPLAY"}
        helpers.append(subprocess.Popen(["kwin_wayland", "--virtual", "--width", "1600", "--height", "1000", "--socket", "axeterm-test", "--no-lockscreen", "--no-global-shortcuts"], env=wm, stdout=f, stderr=f))
    try:
        w.wait(lambda: os.path.exists(w.run_ + "/axeterm-test"), "KWin")
        w.wait(lambda: subprocess.run(["gdbus", "introspect", "--session", "--dest", "org.kde.KWin", "--object-path", "/Scripting"], env=w.env, capture_output=True, timeout=10).returncode == 0, "KWin's scripts")
    except AssertionError as e:
        print(f"KWin does not run here: {e}")
        sys.exit(77)
    t = w.start()
    for n in (2, 3):
        t.act("new_window")
        w.wait(lambda: len(script("")) == n, f"{n} windows")
    for _ in range(8):  # KWin moves new ones back
        script("""const put = (w, x, y, width, height) => { w.frameGeometry = { x: x, y: y, width: width, height: height }; };
put(l[0], 33, 71, 620, 420); put(l[1], 300, 400, 500, 300); l[2].setMaximize(true, true); workspace.activeWindow = l[0];""")
        restore.time.sleep(0.5)
        if [p[:5] for p in script("")] == [[33, 71, 620, 420, 0], [300, 400, 500, 300, 0], [0, 0, 1600, 1000, 3]]:
            break
    else:
        raise AssertionError(f"the windows did not move: {script('')}")
    # Not before: a window that is not seen does not take another size
    script('workspace.createDesktop(1, "Second"); l[0].keepAbove = true; l[1].desktops = [workspace.desktops[1]];')
    restore.time.sleep(1)  # until axeTerm has written that down
    was = script("")
    assert was[0][5] and was[1][6] == "Second", was

    # Going from one window to another of some other program is nothing for us to write down. That program is an axeTerm with a record of its own.
    state = lambda: [os.stat(os.path.join(d, "state.json")).st_mtime_ns for d, _, fs in os.walk(w.sessions) if "state.json" in fs]
    mine = w.env["XDG_STATE_HOME"]
    w.env["XDG_STATE_HOME"] = w.dir + "/other"
    other = w.start()
    w.env["XDG_STATE_HOME"] = mine
    other.act("new_window")
    w.wait(lambda: len(script("")) == 5, "the other program")
    kept = None
    while kept != state():  # it looks at the places once more three seconds after a change
        kept = state()
        restore.time.sleep(4)
    for n in (3, 4, 3, 4):
        script(f"workspace.activeWindow = l[{n}];")
        restore.time.sleep(0.5)
    restore.time.sleep(1)
    assert kept and state() == kept, "every switch between windows is written to the disk"
    other.p.kill()
    w.wait(lambda: len(script("workspace.activeWindow = l[0];")) == 3, "the other program to be gone")
    restore.time.sleep(1)
    for turn in (1, 2, 3):  # KWin moved a new window back in one of three
        before = set(ids)
        seen.update(alive())
        t.act("restart_axeterm")
        w.wait(lambda: len(script("")) == 3 and not before & set(ids), "the windows of the next one", 20)
        t = restore.Term(w, None, w.run_ + "/axeterm.sock")
        restore.time.sleep(1.2)
        same(was, f"restart {turn}")
        nothing_left(f"restart {turn}")
    t.act("quit")
    w.wait(lambda: not script(""), "the end")
    t = w.start()
    same(was, "started again")
    nothing_left("quitting")
    t.p.send_signal(signal.SIGKILL)
    t.p.wait(10)  # or it would still count as there
    w.wait(lambda: not script(""), "the crash")
    w.start()
    same(was, "after a crash")
    nothing_left("a crash")
    assert not [f for f in os.listdir(w.run_) if f.startswith("axeterm-kwin-") and f.split("-")[2] not in alive()], os.listdir(w.run_)
    print("fine")
finally:
    w.end()
    for p in reversed(helpers):
        p.terminate()
        p.wait(10)
    shutil.rmtree(w.dir, ignore_errors=True)
