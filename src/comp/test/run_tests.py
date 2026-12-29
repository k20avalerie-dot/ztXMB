#!/usr/bin/env python3
"""Headless integration tests: run_tests.py BUILD_DIR [WORK_DIR]

Starts zrn-xmb-comp on the headless backend in its own XDG_RUNTIME_DIR and
drives it with zrn-xmb-comp-testclient. Never touches a running session.
"""
import atexit, os, re, shutil, signal, subprocess, sys, threading, time

build = os.path.abspath(sys.argv[1])
work = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else "testrun")
COMP = f"{build}/src/comp/zrn-xmb-comp"
CLIENT = f"{build}/src/comp/zrn-xmb-comp-testclient"
BG, BOTTOM, TOP, OVERLAY = range(4)
NONE, EXCLUSIVE, ON_DEMAND = range(3)
SUPER, ALT, CTRL, TAB, F4, BACKSPACE, VOLUP, KEY_A = 125, 56, 29, 15, 62, 14, 115, 30
failures = 0


def check(ok, what):
    global failures
    failures += not ok
    print(("  ok   " if ok else "  FAIL ") + what, flush=True)


class Lines:
    """Collects the lines of a stream in the background."""
    def __init__(self, stream, log):
        self.lines, self.log = [], open(log, "w")
        self.thread = threading.Thread(target=self.pump, args=(stream,), daemon=True)
        self.thread.start()

    def pump(self, stream):
        for l in stream:
            self.log.write(l)
            self.log.flush()
            self.lines.append(l.rstrip("\n"))

    def wait(self, pattern, start=0, timeout=8):
        end = time.time() + timeout
        while time.time() < end:
            for l in self.lines[start:]:
                m = re.search(pattern, l)
                if m:
                    return m
            time.sleep(0.01)
        return None


class Comp:
    def __init__(self, name, shell="", outputs=1, conf="", env=None):
        print(f"[{name}]", flush=True)
        self.dir = f"{work}/{name}"
        shutil.rmtree(self.dir, ignore_errors=True)
        os.makedirs(self.dir + "/bin")
        os.makedirs(self.dir + "/run", mode=0o700)
        with open(self.dir + "/comp.conf", "w") as f:
            f.write(conf)
        with open(self.dir + "/bin/dbus-update-activation-environment", "w") as f:
            f.write(f'#!/bin/sh\necho "$@ / $XDG_CURRENT_DESKTOP" >> {self.dir}/dbus\n')
        os.chmod(f.name, 0o755)
        self.fifo = self.dir + "/fifo"
        os.mkfifo(self.fifo)
        self.env = {k: v for k, v in os.environ.items() if k not in (
            "WAYLAND_DISPLAY", "DISPLAY", "DBUS_SESSION_BUS_ADDRESS", "WAYLAND_SOCKET")}
        self.env.update(XDG_RUNTIME_DIR=self.dir + "/run", WLR_BACKENDS="headless",
            WLR_LIBINPUT_NO_DEVICES="1", WLR_HEADLESS_OUTPUTS=str(outputs),
            XDG_CONFIG_HOME=self.dir + "/config", ZRN_XMB_COMP_TEST=self.fifo,
            PATH=self.dir + "/bin:" + os.environ["PATH"],
            ASAN_OPTIONS="detect_leaks=1:abort_on_error=0", UBSAN_OPTIONS="print_stacktrace=1",
            LSAN_OPTIONS=f"suppressions={work}/lsan.supp:print_suppressions=0")
        self.env.setdefault("WLR_RENDERER", "pixman")
        self.env.update(env or {})
        self.p = subprocess.Popen([COMP, "-d", "-c", self.dir + "/comp.conf", "-s", shell],
            env=self.env, stderr=subprocess.PIPE, stdin=subprocess.DEVNULL, text=True,
            errors="replace")
        atexit.register(lambda p=self.p: p.poll() is None and p.kill())
        self.log = Lines(self.p.stderr, self.dir + "/comp.log")
        m = self.log.wait(r"running on (\S+)", timeout=20)
        if not m:
            print("\n".join(self.log.lines[-20:]))
            raise SystemExit("compositor did not start")
        self.env["WAYLAND_DISPLAY"] = m[1]
        self.clients = []

    def client(self):
        c = Client(self, len(self.clients))
        self.clients.append(c)
        return c

    def hook(self, line):
        with open(self.fifo, "w") as f:
            f.write(line + "\n")
        time.sleep(0.15)

    def x11(self, *cmd):
        d = self.log.wait(r"Xwayland on (:\d+)")
        return subprocess.Popen(cmd, env=dict(self.env, DISPLAY=d[1]),
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def finish(self, sig=signal.SIGTERM):
        if sig:
            self.p.send_signal(sig)
        try:
            code = self.p.wait(15)
        except subprocess.TimeoutExpired:
            self.p.kill()
            code = "hang"
        self.log.thread.join(3)
        for c in self.clients:
            c.p.kill()
            c.p.wait()
        bad = [l for l in self.log.lines if re.search(
            r"runtime error|AddressSanitizer|LeakSanitizer|Assertion", l)]
        check(code == 0 and not bad, f"clean exit (code {code}) {bad[:2]}")


class Client:
    def __init__(self, comp, n):
        self.p = subprocess.Popen([CLIENT], env=comp.env, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, text=True)
        self.out = Lines(self.p.stdout, f"{comp.dir}/client{n}.log")
        self.comp, self.n, self.mark = comp, 0, 0
        self.do()

    def do(self, *cmds, settle=0.08):
        """Send commands; return the events that they caused."""
        self.mark = len(self.out.lines)
        self.n += 1
        text = "".join(c + "\n" for c in cmds)
        self.p.stdin.write(text)
        self.p.stdin.flush()
        time.sleep(settle)
        self.p.stdin.write(f"sync {self.n}\n")
        self.p.stdin.flush()
        if not self.out.wait(rf"^synced {self.n}$", self.mark, 15):
            check(False, f"client answers after {cmds}")
        return self.out.lines[self.mark:]

    def tap(self, *codes):
        return self.do(*[f"key {c} 1" for c in codes],
                       *[f"key {c} 0" for c in reversed(codes)])

    def pixels(self, output, *points, cursor=0):
        path = f"{self.comp.dir}/shot.ppm"
        if not any(l == "shot ok" for l in self.do(f"shot {path} {output} {cursor}")):
            return None
        data = open(path, "rb").read()
        w, h = map(int, data.split(b"\n", 3)[1].split())
        px = data.split(b"\n", 3)[3]
        self.size = (w, h)
        return [px[(y * w + x) * 3:(y * w + x) * 3 + 3].hex() for x, y in points]


def has(lines, pattern):
    return any(re.search(pattern, l) for l in lines)


def last(lines, prefix):
    return next((l for l in reversed(lines) if l.startswith(prefix)), "")


def test_globals():
    s = Comp("globals")
    c = s.client()
    out = subprocess.run(["wlr-randr"], env=s.env, capture_output=True, text=True).stdout
    check("HEADLESS-1" in out and "1280x720" in out, "wlr-randr lists the output")
    for g in ("wl_compositor", "xdg_wm_base", "zwlr_layer_shell_v1", "zxdg_decoration_manager_v1",
              "zxdg_output_manager_v1", "wp_viewporter", "wp_fractional_scale_manager_v1",
              "wp_presentation", "wp_cursor_shape_manager_v1", "zwp_relative_pointer_manager_v1",
              "zwp_pointer_constraints_v1", "zwp_idle_inhibit_manager_v1", "ext_idle_notifier_v1",
              "zwlr_data_control_manager_v1", "ext_data_control_manager_v1",
              "zwlr_screencopy_manager_v1", "zwlr_gamma_control_manager_v1",
              "zwlr_output_manager_v1", "zrn_xmb_manager_v1", "xwayland_shell_v1"):
        if not has(c.out.lines, rf"^global {g} "):
            # xwayland_shell_v1 is only shown to Xwayland itself
            check(g == "xwayland_shell_v1", f"global {g}")
    check(has(c.out.lines, r"^app_state 0 '' '' 0$"), "app_state on bind")
    dbus = s.dir + "/dbus"
    time.sleep(0.3)
    text = open(dbus).read() if os.path.exists(dbus) else ""
    check("--systemd WAYLAND_DISPLAY XDG_CURRENT_DESKTOP" in text and "/ zrn-xmb" in text,
          "session environment is exported")
    s.finish(signal.SIGINT)


def test_apps():
    s = Comp("apps")
    c = s.client()
    ev = c.do("key 1 1", "key 1 0", "win red ffff0000 0 0 0")
    check(has(ev, r"^configure red 1280 720 -.*fullscreen"), "app is fullscreen, 1280x720")
    check(has(ev, "^decoration red server"), "server-side decoration")
    check(has(ev, "^kb_enter red"), "app gets the keyboard")
    check(has(ev, r"^app_state 1 'red' 'red'"), "app_state 1")
    check(c.pixels("HEADLESS-1", (5, 5), (1275, 715)) == ["ff0000"] * 2, "app covers the output")

    ev = c.do("win dlg ff00ff00 400 200 0 red")
    check(has(ev, r"^configure dlg 0 0 -(?!.*fullscreen)"), "dialog picks its size")
    check(has(ev, r"^app_state 2 'dlg'"), "dialog is the active window")
    check(c.pixels("HEADLESS-1", (640, 360), (445, 265), (430, 360), (835, 455)) ==
          ["00ff00", "00ff00", "ff0000", "00ff00"], "dialog is centred on its parent")
    ev = c.do("popup pop dlg ff0000ff 380 190 300 100")
    m = [l for l in ev if l.startswith("configure pop")]
    check(m == ["configure pop 300 100 at 380 190"], f"popup that fits keeps its place {m}")
    ev = c.do("destroy pop", "popup pop dlg ff0000ff 700 400 300 300")
    m = [l for l in ev if l.startswith("configure pop")]
    check(m == ["configure pop 300 300 at 540 160"], f"popup slides onto the output {m}")
    ev = c.do("destroy pop", "destroy dlg")
    check(has(ev, "^kb_enter red") and has(ev, r"^app_state 1 'red'"), "parent gets focus back")

    c.do("win fix ff0000ff 200 100 1")
    check(c.pixels("HEADLESS-1", (640, 360), (5, 5)) == ["0000ff", "ff0000"],
          "fixed-size window is centred")
    c.do("destroy fix")
    ev = c.do("unfullscreen red")
    check(has(ev, r"^configure red 1280 720 -.*maximized"), "app can leave fullscreen")
    ev = c.do("fullscreen red")
    check(has(ev, r"^configure red 1280 720 -.*fullscreen"), "and go back")
    c.do("win small ffffff00 300 200 0")
    check(c.pixels("HEADLESS-1", (640, 360), (5, 5)) == ["ffff00", "000000"],
          "fullscreen app that is too small is centred on black")
    ev = c.do("destroy small")

    ev = c.do("title red " + "\u00e9" * 1500)
    m = last(ev, "app_state").split()
    check(m and m[-1] == "1024", "long title is cut")
    ev = c.do("unmap red")
    check(has(ev, r"^app_state 0 '' ''"), "unmap counts as closed")
    ev = c.do("remap red")
    check(has(ev, r"^app_state 1 ") and has(ev, "^kb_enter red"), "and it can map again")
    c.do("destroy red", "win red ffff0000 0 0 0")
    c2 = s.client()
    c2.do("win other ff123456 0 0 0", "win odlg ff654321 100 100 0 other", "popup p odlg ff111111 0 0 10 10")
    c2.p.kill()
    c2.p.wait()
    time.sleep(0.2)
    ev = c.do()
    check(has(c.out.lines, r"^app_state 3 ") and last(c.out.lines, "app_state").startswith(
          "app_state 1 'red'"), "killed client leaves nothing behind")
    s.finish()


def test_focus():
    s = Comp("focus")
    shell, app = s.client(), s.client()
    shell.do("key 1 1", "key 1 0", "pointer")
    ev = shell.do(f"layer menu zrn-xmb HEADLESS-1 {BG} {EXCLUSIVE} -1 0 ff202020")
    check(has(ev, "^configure menu 1280 720") and has(ev, "^kb_enter menu"),
          "background menu has the keyboard when no app is open")
    ev = app.do("win a ffff0000 0 0 0")
    check(has(ev, "^kb_enter a"), "app beats the background menu")
    shell.do()
    check(last(shell.out.lines, "app_state").startswith("app_state 1 'a'"), "shell is told")
    ev = shell.do(f"lset menu {OVERLAY} {EXCLUSIVE}")
    check(has(ev, "^kb_enter menu"), "overlay menu takes the keyboard")
    check(shell.pixels("HEADLESS-1", (5, 5)) == ["202020"], "and is drawn above the app")
    check(not has(app.do(), r"^configure a .*-$"), "app stays activated under the menu")
    mark = len(app.out.lines)
    shell.do("zrn focus_app")
    check(not app.out.wait("kb_enter a", mark, 0.3), "focus_app cannot beat an exclusive overlay")
    shell.do(f"lset menu {BG} {NONE}")
    check(app.out.wait("kb_enter a", mark, 1), "hidden menu gives it back")
    shell.do("zrn close_active")
    check(app.out.wait("^close a", mark, 1), "close_active asks the app")

    app.do("win org.x.Web ff00ff00 0 0 0", "title org.x.Web Steam news - a")
    app.do("win b ff0000ff 0 0 0")
    for args, why in (("steam steam", "a title is no match"), ("web x.web", "nor is part of an id"), ("- -", "nor nothing")):
        ev = shell.do("match " + args)
        check(has(ev, "^focus_result 0"), why)
    mark = len(app.out.lines)
    ev = shell.do("match - ORG.X.WEB")
    check(has(ev, "^focus_result 1") and app.out.wait("kb_enter org.x.Web", mark, 1), "the whole id is, in any case")
    ev = shell.do("match b other")
    check(has(ev, "^focus_result 1"), "so is the class")
    app.do("destroy org.x.Web", "destroy b")

    app.do(f"layer top x HEADLESS-1 {TOP} {EXCLUSIVE} 0 50 ff00ff00")
    check(last(app.out.lines, "kb_enter").startswith("kb_enter top"), "exclusive on top layer")
    ev = app.do(f"lset top {TOP} {NONE}")
    check(has(ev, "^kb_enter a"), "none gives it up")
    ev = app.do(f"lset top {TOP} {ON_DEMAND}")
    check(not has(ev, "kb_enter"), "on-demand waits for a click")
    ev = app.do("rel -3000 -3000", "rel 20 20", "button 1", "button 0")
    check(has(ev, "^kb_enter top") and has(ev, "^button"), "click focuses it")
    ev = app.do("rel 0 300", "button 1", "button 0")
    check(has(ev, "^kb_enter a"), "click on the app focuses the app")
    app.do("rel 0 -3000", "button 1", "button 0")
    ev = app.do("destroy top")
    check(has(ev, "^kb_enter a"), "focus returns when the surface goes")

    ev = app.do("unfullscreen a", f"layer bar x HEADLESS-1 {TOP} {NONE} 40 40 ff0000ff")
    check(last(ev, "configure a").startswith("configure a 1280 680 "),
          "exclusive zone shrinks a maximized app")
    check(app.pixels("HEADLESS-1", (5, 5), (5, 45)) == ["0000ff", "ff0000"], "bar is above, app below")
    ev = app.do("popup lp bar ff00ffff 1200 10 200 100")
    check(has(ev, "^configure lp 200 100 at 1080 10"), "layer popup stays on the output")
    ev = app.do("destroy lp", "destroy bar")
    check(last(ev, "configure a").startswith("configure a 1280 720 "), "and the space comes back")
    s.finish()


def test_keys():
    s = Comp("keys", conf=f"volume_up = echo up >> {work}/keys/vol\nrepeat_rate=30\nrepeat_delay = 300\n"
             "window_state = maximized\n")
    c = s.client()
    c.do("pointer")
    ev = c.tap(SUPER)
    check(has(ev, "^menu_toggle"), "Super alone toggles the menu")
    ev = c.do("win a ffff0000 0 0 0")
    check(has(ev, r"^configure a 1280 720 -.*maximized"), "window_state = maximized")
    ev = c.tap(KEY_A)
    check(has(ev, "^key 30 1") and has(ev, "^key 30 0"), "plain keys reach the app")
    ev = c.tap(SUPER, KEY_A)
    check(not has(ev, "menu_toggle") and has(ev, "^key 30"), "Super+A is not a tap")
    check(not has(ev, "^key 125"), "apps do not see Super")
    ev = c.do("key 125 1", "button 1", "button 0", "key 125 0")
    check(not has(ev, "menu_toggle"), "Super+click is not a tap")
    c.do("key 125 1")
    time.sleep(1.1)
    check(not has(c.do("key 125 0"), "menu_toggle"), "a long press is not a tap")

    c.do("win b ff00ff00 0 0 0")
    c.do("win d ff0000ff 0 0 0")
    ev = c.do("key 125 1", "key 15 1", "key 15 0")
    check(last(ev, "kb_enter") == "kb_enter b keys=0", "Super+Tab: previous app")
    ev = c.do("key 15 1", "key 15 0")
    check(last(ev, "kb_enter").startswith("kb_enter a"), "again: the one before")
    check(c.pixels("HEADLESS-1", (5, 5)) == ["ff0000"], "and it is on top")
    ev = c.do("key 15 1", "key 15 0", "key 15 1", "key 15 0")
    check(last(ev, "kb_enter").startswith("kb_enter b"), "wraps around")
    c.do("key 125 0")
    ev = c.tap(SUPER, TAB)
    check(last(ev, "kb_enter").startswith("kb_enter d"), "order was updated on release")
    ev = c.do("key 56 1", "key 15 1", "key 15 0", "key 56 0")
    check(last(ev, "kb_enter").startswith("kb_enter b"), f"Alt+Tab cycles to previous app ({last(ev, 'kb_enter')})")
    ev = c.do("key 56 1", "key 15 1", "key 15 0", "key 56 0")
    check(last(ev, "kb_enter").startswith("kb_enter d"), f"Alt+Tab toggles back ({last(ev, 'kb_enter')})")
    ev = c.tap(ALT, F4)
    check(has(ev, "^close d") and not has(ev, "^key 62"), "Alt+F4 closes the active app")

    c.do(f"key {VOLUP} 1")
    time.sleep(0.62)
    c.do(f"key {VOLUP} 0")
    n = len(open(f"{work}/keys/vol").readlines())
    time.sleep(0.3)
    check(3 <= n <= 6 and n == len(open(f"{work}/keys/vol").readlines()),
          f"volume key runs its command and repeats while held ({n})")
    check(not has(c.do(f"key {CTRL} 1", f"key {ALT} 1", "key 59 1", "key 59 0", f"key {ALT} 0",
          f"key {CTRL} 0"), "^key 59"), "Ctrl+Alt+F1 is taken")
    c.p.stdin.write("".join(f"key {k} 1\n" for k in (CTRL, ALT, BACKSPACE)))
    c.p.stdin.flush()
    s.finish(None)  # Ctrl+Alt+Backspace must end it


def test_pointer():
    s = Comp("pointer", conf="cursor_hide_ms = 400\n")
    c = s.client()
    c.do("key 1 1", "key 1 0", "pointer")
    c.do("win a ffff0000 0 0 0")
    ev = c.do("rel -3000 -3000", "rel 100 100")
    check(last(ev, "ptr_motion") == "ptr_motion 100 100", "pointer moves")
    ev = c.do("button 1", "rel 3000 0", "button 0")
    check(has(ev, "^button 272 1") and has(ev, "^button 272 0"), "button")
    c.do("rel -3000 -3000", "rel 100 100")
    near = [(x, y) for x in range(95, 115) for y in range(95, 115)]
    shown = lambda: len(set(c.pixels("HEADLESS-1", *near, cursor=1))) > 1
    c.do("rel 1 0")
    check(shown(), "cursor is drawn")
    time.sleep(0.6)
    check(not shown(), "and hidden after a while")
    c.do("rel -1 0")
    check(shown(), "and back when it moves")
    c.do(f"layer menu zrn-xmb HEADLESS-1 {OVERLAY} {EXCLUSIVE} -1 0 ff202020", "rel 1 0", "rel -1 0")
    check(not shown(), "but not over the menu")
    c.do("destroy menu")
    ev = c.do("lock a")
    check(has(ev, "^locked"), "pointer lock")
    check(not has(c.do("rel 50 50"), "ptr_motion"), "no motion while locked")
    ev = c.do(f"layer menu zrn-xmb HEADLESS-1 {OVERLAY} {EXCLUSIVE} -1 0 ff202020")
    check(has(ev, "^unlocked") and has(ev, "^ptr_enter menu 100 100"), "menu breaks the lock")
    ev = c.do("destroy menu")
    check(has(ev, "^locked"), "and the game gets it back")
    s.finish()


def test_shell_supervision():
    d = work + "/shell"
    s = Comp("shell", shell=f"date +%s.%N >> {d}/starts; exit 3")
    time.sleep(4.5)
    n = [float(x) for x in open(d + "/starts")]
    gaps = [round(b - a, 1) for a, b in zip(n, n[1:])]
    check(4 <= len(n) <= 6 and gaps == sorted(gaps), f"restarts with backoff {gaps}")
    c = s.client()
    time.sleep(4)
    check(len(open(d + "/starts").readlines()) <= 7, "backoff keeps growing")
    c.p.stdin.write("".join(f"key {k} 1\n" for k in (CTRL, ALT, BACKSPACE)))
    c.p.stdin.flush()
    s.finish(None)

    s = Comp("shell2", shell="exec sleep 300")
    pid = int(s.log.wait(r"shell: .* pid (\d+)")[1])
    time.sleep(0.5)  # let it get past exec
    os.kill(pid, signal.SIGSEGV)
    check(s.log.wait("killed by signal 11"), "crash is noticed")
    m = None
    end = time.time() + 5
    while time.time() < end and (not m or int(m[-1]) == pid):
        m = re.findall(r"shell: .* pid (\d+)", "\n".join(s.log.lines))
        time.sleep(0.05)
    check(int(m[-1]) != pid, "and the shell comes back")
    c = s.client()
    c.p.stdin.write("zrn quit_session\n")
    c.p.stdin.flush()
    s.finish(None)
    time.sleep(0.2)
    check(not os.path.exists(f"/proc/{m[-1]}"), "the shell ends with the session")


def test_outputs():
    s = Comp("outputs", outputs=0)
    s.hook("add eDP-1 1920 1080")
    c = s.client()
    c.do("key 1 1", "key 1 0")
    check(has(c.out.lines, "^output eDP-1"), "internal panel alone is used")
    c.do(f"layer menu zrn-xmb eDP-1 {BG} {EXCLUSIVE} -1 0 ff202020",
         f"layer osd other eDP-1 {TOP} {NONE} 0 30 ff00ff00")
    ev = c.do("win a ffff0000 0 0 0")
    check(has(ev, "^configure a 1920 1080"), "app at panel size")
    mark = len(c.out.lines)
    s.hook("add HDMI-A-1 1366 768")
    c.do()
    ev = c.out.lines[mark:]
    check(has(ev, "^output HDMI-A-1") and has(ev, "^output_gone eDP-1"), "TV replaces the panel")
    check(has(ev, "^configure a 1366 768"), "app moves to the TV")
    check(has(ev, "^closed menu") and has(ev, "^configure osd 1366 30"),
          "menu surface is closed, other layer surfaces move")
    check(c.pixels("HDMI-A-1", (5, 5), (1360, 760)) == ["00ff00", "ff0000"], "TV shows them")
    r = subprocess.run(["wlr-randr", "--output", "eDP-1", "--on"], env=s.env,
                       capture_output=True, text=True)
    check(r.returncode != 0, "a tool cannot switch the panel on next to the TV")
    r = subprocess.run(["wlr-randr", "--output", "HDMI-A-1", "--off"], env=s.env,
                       capture_output=True, text=True)
    check(r.returncode != 0, "or switch the last output off")
    c.do("destroy menu")
    mark = len(c.out.lines)
    s.hook("remove HDMI-A-1")
    c.do()
    ev = c.out.lines[mark:]
    check(has(ev, "^output eDP-1") and has(ev, "^configure a 1920 1080"), "unplug: back on the panel")
    check(c.pixels("eDP-1", (1900, 1000)) == ["ff0000"], "panel shows the app")
    mark = len(c.out.lines)
    s.hook("add HDMI-A-1 1366 768")
    c.do()
    check(has(c.out.lines[mark:], "^configure a 1366 768"), "replug: on the TV again")
    s.hook("add DP-1 1280 1024")
    ev = c.do("win b ff0000ff 0 0 0")
    check(has(ev, "^configure b 1366 768"), "new app opens on the output with focus")
    c.do("rel 3000 0")
    ev = c.do("win d ffffff00 0 0 0")
    check(has(ev, "^configure d 1280 1024"), "or on the one with the pointer")
    check(c.pixels("HDMI-A-1", (5, 500)) == ["0000ff"] and c.pixels("DP-1", (5, 500)) == ["ffff00"],
          "two externals show different apps")
    s.hook("remove HDMI-A-1")
    s.hook("remove DP-1")
    s.hook("remove eDP-1")
    ev = c.do("win late ff00ffff 0 0 0")
    check(has(ev, "^app_state 4 'late'"), "app opens with no output at all")
    mark = len(c.out.lines)
    s.hook("add eDP-1 1920 1080")
    c.do()
    check(has(c.out.lines[mark:], "^configure late 1920 1080"), "and is laid out when one comes")
    check(c.pixels("eDP-1", (5, 500)) == ["00ffff"], "and shown")
    s.finish()

    # Both there at start: the panel must never be enabled.
    s = Comp("outputs2", outputs=0)
    with open(s.fifo, "w") as f:
        f.write("add eDP-1 1920 1080\nadd HDMI-A-1 1366 768\n")
    c = s.client()
    time.sleep(0.3)
    c.do()
    check(has(c.out.lines, "^output HDMI-A-1") and not has(c.out.lines, "^output eDP-1")
          and not has(s.log.lines, "eDP-1: .*in use"), "start with a TV: panel stays dark")
    s.finish()

    s = Comp("outputs3", outputs=0)
    with open(s.fifo, "w") as f:
        f.write("add eDP-1 1920 1080\nadd HDMI-A-1 1366 768\nfail HDMI-A-1\n")
    c = s.client()
    time.sleep(0.3)
    c.do()
    check(has(c.out.lines, "^output eDP-1") and not has(c.out.lines, "^output HDMI-A-1"),
          "TV that refuses every mode: panel is used")
    s.finish()


# Stands in for zrn-xmb-log. Writes what happens to it to $LOG_TRACE.
FAKE_LOG = """#!/bin/sh
say() { echo "$(date +%s%N) $*" >> "$LOG_TRACE"; }
[ "$1" = --restore-backlight ] && { rm "$XDG_RUNTIME_DIR/zrn-xmb-log.backlight"; say restore; exit; }
trap 'say term; [ -e "$LOG_TRACE.stubborn" ] || { rm -f "$XDG_RUNTIME_DIR/zrn-xmb-log.state"; sleep 0.3; say end; exit 0; }' TERM
touch "$XDG_RUNTIME_DIR/zrn-xmb-log.state"
say "start $1 $(readlink /proc/$$/fd/$2) $$"
while :; do sleep 0.02; done
"""


def test_log_screen():
    path = f"{work}/fakelog.sh"
    trace = f"{work}/logscreen/trace"
    with open(path, "w") as f:
        f.write(FAKE_LOG)
    os.chmod(path, 0o755)

    def events():
        return [l.split(" ", 1)[1] for l in open(trace)] if os.path.exists(trace) else []

    def wait(n, timeout=6):
        """Wait for event number n and return it without the pid."""
        end = time.time() + timeout
        while time.time() < end and len(events()) <= n:
            time.sleep(0.01)
        return events()[n].strip() if len(events()) > n else "nothing"

    started = r"^start --lease-fd /dev/null \d+$"
    s = Comp("logscreen", outputs=0, env=dict(ZRN_XMB_COMP_TEST_LOG=path, LOG_TRACE=trace))
    state, note = (f"{s.dir}/run/zrn-xmb-log.{x}" for x in ("state", "backlight"))
    s.hook("add eDP-1 1920 1080")
    c = s.client()
    c.do("win a ffff0000 0 0 0")
    check(not events(), "panel alone: no log screen")
    s.hook("add HDMI-A-1 1366 768")
    check(re.match(started, wait(0)), "TV plugged in: the program gets the lease")
    c.do()
    check(has(c.out.lines, "^output_gone eDP-1"), "panel is no output any more")

    mark, seen = len(s.log.lines), len(c.out.lines)
    s.hook("remove HDMI-A-1")
    lit = s.log.wait("eDP-1: .*in use", mark)
    check(lit and events()[1:] == ["term\n", "end\n"], "TV gone: panel used after the program has ended")
    c.do()
    check(has(c.out.lines[seen:], "^configure a 1920 1080"), "app is back on the panel")
    check(c.pixels("eDP-1", (5, 500)) == ["ff0000"], "panel shows it")

    s.hook("add HDMI-A-1 1366 768")
    check(re.match(started, wait(3)), "TV back: leased again")
    mark = len(s.log.lines)
    s.hook("add DP-1 1280 1024")
    check(wait(5) == "end" and re.match(started, wait(6)), "second TV: lease ends, then a new one")
    lines = "\n".join(s.log.lines[mark:])
    check(re.search("program ended(.|\n)* DP-1: .*in use(.|\n)*pid", lines),
          "second TV is lit in between")
    s.hook("remove DP-1")
    s.hook("sleep HDMI-A-1")
    time.sleep(0.2)
    check(len(events()) == 7, "TV unplugged next to another, or asleep: lease stays")
    s.hook("wake HDMI-A-1")
    check(wait(8) == "end" and re.match(started, wait(9)), "TV wakes up without a lease in the way")

    # Crashes: growing pauses, and the state file does not stay.
    open(note, "w").close()
    mark = len(s.log.lines)
    os.kill(int(events()[9].split()[-1]), signal.SIGKILL)
    check(s.log.wait("failure 1, again in 1000 ms", mark), "crash is noticed")
    check(not os.path.exists(state), "state file is removed for it")
    check(re.match(started, wait(10)), "program is restarted")
    os.kill(int(events()[10].split()[-1]), signal.SIGKILL)
    check(s.log.wait("failure 2, again in 2000 ms", mark), "second crash, longer pause")
    check(re.match(started, wait(11)), "and restarted again")
    s.hook("remove HDMI-A-1")
    check(wait(14) == "restore" and not os.path.exists(note), "panel in use: brightness is put back")

    # A program that does not listen.
    s.hook("add HDMI-A-1 1366 768")
    check(re.match(started, wait(15)), "leased")
    open(trace + ".stubborn", "w").close()
    mark, t = len(s.log.lines), time.time()
    s.hook("remove HDMI-A-1")
    ok = s.log.wait("eDP-1: .*in use", mark)
    t = time.time() - t
    check(ok and 1.3 < t < 2.5, f"program that does not end is killed ({t:.1f} s)")
    os.unlink(trace + ".stubborn")
    s.hook("add HDMI-A-1 1366 768")
    check(re.match(started, wait(17)), "and started anew")
    s.finish()
    check(events()[-1] == "end\n", "end of the session: the program may clean up")
    check(not os.path.exists(state), "nothing is left behind")

    s = Comp("logscreen2", outputs=0, env=dict(ZRN_XMB_COMP_TEST_LOG="/nonexistent", LOG_TRACE=trace))
    s.hook("add eDP-1 1920 1080\nadd HDMI-A-1 1366 768")
    check(s.log.wait("failure 2"), "program not installed: tried again")
    c = s.client()
    check(has(c.do("win a ffff0000 0 0 0"), "^configure a 1366 768"), "session works")
    check(not has(s.log.lines, "eDP-1: .*in use"), "panel stays dark")
    s.finish()


def test_renderer_lost(renderer="pixman"):
    s = Comp("lost-" + renderer, env={"WLR_RENDERER": renderer})
    c = s.client()
    c.do("win a ffff0000 0 0 0")
    check(c.pixels("HEADLESS-1", (5, 5)) == ["ff0000"], f"{renderer} draws")
    for _ in range(3):
        s.hook("lost")
        c.do("win b ff00ff00 0 0 0")
        check(c.pixels("HEADLESS-1", (5, 5)) == ["00ff00"], "new window after a GPU reset")
        c.do("destroy b")
    check(s.log.wait("renderer replaced"), "renderer was replaced")
    s.finish()


def test_gamepad():
    s = Comp("gamepad")
    c = s.client()
    path = s.dir + "/pad"
    os.mkfifo(path)
    s.hook("gamepad " + path)
    import struct
    ev = lambda code, val: struct.pack("llHHi", 0, 0, 1, code, val)
    with open(path, "wb") as f:
        f.write(ev(0x130, 1) + ev(0x130, 0))
    check(not has(c.do(), "menu_toggle"), "other buttons do nothing")
    mark = len(c.out.lines)
    with open(path, "wb") as f:
        f.write(ev(0x13C, 1) + ev(0x13C, 0))
    time.sleep(0.1)
    c.do()
    check(c.out.lines[mark:].count("menu_toggle") == 1, "Guide toggles the menu once")
    s.finish()


def test_xwayland():
    if not shutil.which("Xwayland") or not shutil.which("xterm"):
        print("[xwayland] skipped")
        return
    s = Comp("xwayland")
    c = s.client()
    c.do("key 1 1", "key 1 0", "pointer")
    p = s.x11("xterm", "-bg", "#aa5500", "-title", "hello", "-e", "sleep", "100")
    check(c.out.wait("^app_state 1 'XTerm' 'hello'", timeout=20), "xterm opens")
    time.sleep(0.7)
    got = c.pixels("HEADLESS-1", (1200, 600))
    check(got == ["aa5500"], f"and fills the output {got}")
    q = s.x11("xeyes")
    check(c.out.wait("^app_state 2 'XEyes'", timeout=10), "second X11 app")
    mark = len(c.out.lines)
    c.tap(ALT, F4)
    check(c.out.wait("^app_state 1 'XTerm'", mark, 5), "Alt+F4 closes it")
    mark = len(c.out.lines)
    c.do("rel -3000 -3000", "rel 300 300", f"key {CTRL} 1", "button 1", settle=0.6)
    check(not has(c.out.lines[mark:], "app_state"), "override-redirect menu is not an app")
    menu = c.pixels("HEADLESS-1", *[(x, 420) for x in range(205, 400)])
    check(menu and len(set(menu)) > 1, "and is drawn at the pointer")
    c.do("button 0", f"key {CTRL} 0")
    p.kill()
    check(c.out.wait("^app_state 0", mark, 5), "killed X11 client")
    r = s.x11("xterm", "-e", "sleep", "100")
    time.sleep(1)
    s.finish()  # with a live X11 client
    for x in (p, q, r):
        x.kill()
        x.wait()


def test_stress():
    import random
    seed = int(os.environ.get("SEED", "1"))
    rnd = random.Random(seed)
    s = Comp("stress")
    s.hook("add HDMI-A-1 1366 768")
    outs, clients = ["HEADLESS-1", "HDMI-A-1"], [s.client(), s.client()]
    names = [[], []]
    n = 0
    end = time.time() + 25
    while time.time() < end and s.p.poll() is None:
        i = rnd.randrange(2)
        c, mine = clients[i], names[i]
        if c.p.poll() is not None or rnd.random() < 0.02 or len(mine) > 20:
            c.p.kill()
            c.p.wait()
            clients[i], names[i] = s.client(), []
            continue
        n += 1
        w = f"w{n}"
        wins = [x for x, k in mine if k == "win"]
        layers = [x for x, k in mine if k == "layer"]
        op = rnd.randrange(12)
        cmds = []
        if op < 2:
            cmds, kind = [f"win {w} ff{n % 256:02x}4080 0 0 0"], "win"
        elif op == 2 and wins:
            cmds, kind = [f"win {w} ff112233 200 100 0 {rnd.choice(wins)}"], "win"
        elif op == 3 and wins + layers:
            cmds, kind = [f"popup {w} {rnd.choice(wins + layers)} ff998877 5 5 50 50"], "popup"
        elif op == 4:
            cmds = [f"layer {w} {rnd.choice(['zrn-xmb', 'x'])} {rnd.choice(outs)} {rnd.randrange(4)} "
                    f"{rnd.randrange(3)} {rnd.choice([-1, 0, 30])} 30 ff00ff00"]
            kind = "layer"
        elif op == 5 and layers:
            cmds, kind = [f"lset {rnd.choice(layers)} {rnd.randrange(4)} {rnd.randrange(3)}"], None
        elif op == 6 and mine:
            x = mine.pop(rnd.randrange(len(mine)))
            cmds, kind = [f"destroy {x[0]}"], None
        elif op == 7:
            cmds, kind = [f"rel {rnd.randrange(-900, 900)} {rnd.randrange(-900, 900)}",
                          "button 1", "button 0"], None
        elif op == 8:
            cmds, kind = ["key 125 1", "key 15 1", "key 15 0", "key 125 0"], None
        elif op == 9 and wins:
            cmds, kind = [f"{rnd.choice(['unfullscreen', 'fullscreen', 'unmap'])} {rnd.choice(wins)}"], None
        elif op == 10 and rnd.random() < 0.4:
            o = rnd.choice(["HDMI-A-1", "DP-1", "eDP-1"])
            s.hook(f"remove {o}" if o in outs else f"add {o} 1024 600")
            (outs.remove if o in outs else outs.append)(o)
            outs = outs or ["none"]
            continue
        elif op == 11 and rnd.random() < 0.2:
            s.hook("lost")
            continue
        if not cmds:
            continue
        if kind:
            mine.append((w, kind))
        try:
            c.p.stdin.write("\n".join(cmds) + "\n")
            c.p.stdin.flush()
        except BrokenPipeError:
            pass
        time.sleep(0.004)
    check(s.p.poll() is None, f"survives {n} random operations (seed {seed})")
    s.finish()


def test_idle():
    s = Comp("idle")
    c = s.client()
    c.do("pointer", "rel 5 5", "win a ffff0000 0 0 0")
    ticks = lambda: sum(map(int, open(f"/proc/{s.p.pid}/stat").read().rsplit(")", 1)[1].split()[11:13]))
    time.sleep(0.5)
    t = ticks()
    time.sleep(2)
    t = ticks() - t
    check(t <= 4, f"no work when nothing happens ({t * 10} ms CPU in 2 s)")
    s.finish()


os.makedirs(work, exist_ok=True)
with open(work + "/lsan.supp", "w") as f:
    f.write("leak:libfontconfig\nleak:libGLX\nleak:libEGL\nleak:libgallium\nleak:libnvidia\n")
tests = [test_globals, test_apps, test_focus, test_keys, test_pointer, test_shell_supervision,
         test_outputs, test_renderer_lost, lambda: test_renderer_lost("gles2"), test_gamepad,
         test_xwayland, test_stress, test_idle, test_log_screen]
only = os.environ.get("ONLY")
for i, t in enumerate(tests):
    if not only or str(i) in only.split(","):
        t()
print("RESULT:", "all passed" if not failures else f"{failures} FAILED")
sys.exit(failures != 0)
