"""Control axeTerm from Python. Needs nothing but the standard library.

    import axeterm

    async def main(app):
        pane = await app.new_tab()
        await pane.send_line("make test")
        done = await pane.wait_for("command_finished")
        await app.say("Tests passed" if done["exit_code"] == 0 else "Tests failed")

    axeterm.run(main)

Put such a file in ~/.config/axeterm/scripts and it is in the command palette; in
scripts/autostart it starts with axeTerm. Anything else needs "api = true".
"""
import asyncio
import collections
import json
import os
import sys

__all__ = ["run", "connect", "App", "Window", "Tab", "Pane", "Error"]


OFTEN = ("title", "folder", "process", "bell", "focus", "agent") # only the latest of these matter


class Error(Exception):
    """What axeTerm answered when it would not do something."""


def _socket_path():
    path = os.environ.get("AXETERM_SOCKET")
    if path:
        return path
    # Where axeTerm listens: what Qt calls the runtime location.
    if sys.platform == "darwin":
        return os.path.expanduser("~/Library/Application Support/axeterm.sock")
    base = os.environ.get("XDG_RUNTIME_DIR")
    if not base or not os.path.isdir(base):
        import pwd
        base = os.path.join(os.environ.get("TMPDIR") or "/tmp", "runtime-" + pwd.getpwuid(os.geteuid()).pw_name)
    return os.path.join(base, "axeterm.sock")


class Pane:
    """One terminal. Its fields are as of the last time it was listed; see update()."""

    def __init__(self, app, info):
        self.app, self.info, self.id = app, info, info["pane"]

    title = property(lambda self: self.info.get("title", ""))
    folder = property(lambda self: self.info.get("folder", ""))
    process = property(lambda self: self.info.get("process", ""))
    running = property(lambda self: self.info.get("running", False))
    agent = property(lambda self: self.info.get("agent") or None)

    def __repr__(self):
        return f"<Pane {self.id} {self.title!r}>"

    def __eq__(self, other):
        return isinstance(other, Pane) and other.id == self.id

    def __hash__(self):
        return hash(self.id)

    async def update(self):
        for pane in await self.app.panes():
            if pane.id == self.id:
                self.info = pane.info
                return self
        raise Error("the pane is gone")

    async def send(self, text):
        """Type text, exactly as it is."""
        await self.app._send(self.id, text=text)

    async def send_line(self, text):
        await self.send(text + "\r")

    async def paste(self, text):
        await self.app._send(self.id, text=text, paste=True)

    async def text(self, what="all"):
        """What it shows: "all" with the scrollback, "screen", or "selection"."""
        return (await self.app.call("text", pane=self.id, what=what))["text"]

    async def last_run(self):
        """The last command: command, output, exit_code, running."""
        return await self.app.call("last_run", pane=self.id)

    async def focus(self):
        await self.app.call("focus", pane=self.id)

    async def perform(self, action):
        """Any action from the configuration guide. Returns the pane it made, or the one in front afterwards."""
        return await self.app.perform(action, self)

    async def split(self, down=False, before=False):
        """A new pane beside this one."""
        return await self.perform(("split_up" if before else "split_down") if down else "split_left" if before else "split_right")

    async def close(self):
        await self.app.call("action", pane=self.id, action="close_pane")

    async def set_title(self, text):
        await self.app.call("title", pane=self.id, text=text)

    async def set_badge(self, text):
        await self.app.call("badge", pane=self.id, text=text)

    async def set_color(self, color):
        await self.app.call("tab_color", pane=self.id, text=color)

    async def notify(self, body, title="axeTerm"):
        await self.app.call("notify", pane=self.id, title=title, body=body)

    async def wait_for(self, *events):
        """The next such event about this pane. After send() that is the first one since then,
        even if it came before you asked: a quick command may be done by now."""
        app, wanted = self.app, set(events)
        seen, gone = app._position(self.id), False
        queue = asyncio.Queue()
        entry = (queue, wanted | {"pane_closed"} if wanted else wanted)
        app._listeners.append(entry)

        def fits(number, event):
            if number <= seen or event.get("pane") != self.id:
                return False
            if not wanted or event["event"] in wanted:
                if self.id in app._since:
                    app._since[self.id] = number
                return True
            if event["event"] == "pane_closed":
                raise Error("the pane is gone")
            return False

        try:
            if not app._ended:
                await app._subscribe()
                if self.id not in app._since: # nothing is known about it, and one that is gone would never say anything
                    panes = (await app.call("list")).get("panes")
                    gone = panes is not None and all(p["pane"] != self.id for p in panes)
            # What came before we listened, and what came since, each once and in order.
            recent = app._recent.get(self.id, {})
            for name, (kept, lost) in recent.items():
                if lost > seen and name not in OFTEN and (not wanted or name in wanted): # the next one would not be the next one
                    if self.id in app._since:
                        app._since[self.id] = lost
                    raise Error(f"more came than could be kept: some of {name} are missing")
            past = {number: event for kept, _ in recent.values() for number, event in kept}
            over = app._ended
            while not queue.empty():
                item = queue.get_nowait()
                if item is None:
                    over = True
                else:
                    past[item[0]] = item[1]
            for number in sorted(past):
                if fits(number, past[number]):
                    return past[number]
            if gone or self.id in app._closed: # somebody may have been told already
                raise Error("the pane is gone")
            while not over:
                item = await queue.get()
                if item is None:
                    break
                if fits(*item):
                    return item[1]
            raise Error("axeTerm has ended")
        finally:
            app._listeners.remove(entry)


class Tab:
    def __init__(self, title, current, panes):
        self.title, self.current, self.panes = title, current, panes


class Window:
    def __init__(self, active, tabs):
        self.active, self.tabs = active, tabs


class App:
    def __init__(self, reader, writer):
        self._reader, self._writer = reader, writer
        self._next, self._answers, self._listeners, self._events = 0, {}, [], None
        # Events, numbered, for every pane and every kind by itself, with the number of the last one that was dropped:
        # many new titles must not push out the end of a command, and one busy pane not what happened in another.
        # And the number at which something was sent to a pane, for those that take it and while that is not known yet.
        # Only for panes that something was sent to, and of those that are closed for the latest hundred.
        self._recent, self._count, self._since, self._asked, self._closed = {}, 0, {}, {}, collections.deque()
        self._ended = False
        self._task = asyncio.ensure_future(self._read())

    async def _read(self):
        try:
            while line := await self._reader.readline():
                message = json.loads(line)
                if "event" in message:
                    self._count += 1
                    pane = message.get("pane")
                    if pane in self._recent:
                        kept, lost = self._recent[pane].get(message["event"]) or (collections.deque(), 0)
                        kept.append((self._count, message))
                        if len(kept) > (200 if message["event"] in OFTEN else 1000):
                            lost = kept.popleft()[0]
                        self._recent[pane][message["event"]] = kept, lost
                        if message["event"] == "pane_opened" and pane in self._closed: # brought back
                            self._closed.remove(pane)
                        if message["event"] == "pane_closed":
                            self._closed.append(pane)
                            if len(self._closed) > 100:
                                old = self._closed.popleft()
                                self._recent.pop(old, None)
                                self._since.pop(old, None)
                    for queue, wanted in self._listeners:
                        if not wanted or message["event"] in wanted:
                            queue.put_nowait((self._count, message))
                elif (waiting := self._answers.pop(message.get("id"), None)) and not waiting.done():
                    if "error" in message:
                        waiting.set_exception(Error(message["error"]))
                    else:
                        waiting.set_result(message.get("result", {}))
        finally:
            self._ended = True
            for waiting in self._answers.values():
                if not waiting.done():
                    waiting.set_exception(Error("axeTerm has ended"))
            for queue, _ in self._listeners:
                queue.put_nowait(None)

    async def call(self, method, **params):
        """Any method from docs/plugins.md."""
        if self._ended:
            raise Error("axeTerm has ended")
        self._next += 1
        waiting = self._answers[self._next] = asyncio.get_running_loop().create_future()
        self._writer.write(json.dumps({"id": self._next, "method": method, "params": params}).encode() + b"\n")
        await self._writer.drain()
        return await waiting

    async def _subscribe(self):
        """Once for all listeners. All of them hear if it is refused, and the next one asks again."""
        if self._events is None:
            self._events = asyncio.ensure_future(self.call("subscribe", events=[]))
        asked = self._events
        try:
            await asyncio.shield(asked)
        except Error:
            if self._events is asked:
                self._events = None
            raise

    def _position(self, pane):
        """What came up to here is known. While something is being sent, that already counts."""
        return max([*self._asked.get(pane, ()), *([self._since[pane]] if pane in self._since else [])], default=self._count)

    async def _send(self, pane, **what):
        await self._subscribe()
        # Listen first: the command may be over before we hear that it was typed. If it is refused, nothing has begun.
        at = self._count
        self._recent.setdefault(pane, {})
        self._asked.setdefault(pane, []).append(at)
        taken = True
        try:
            await self.call("send", pane=pane, **what)
        except Error:
            taken = self._ended
            raise
        finally:
            asked = self._asked[pane]
            asked.remove(at)
            if not asked:
                del self._asked[pane]
            if taken:
                self._since[pane] = max(at, self._since.get(pane, -1))
            elif pane not in self._since and not asked:
                self._recent.pop(pane, None)

    async def events(self, *names):
        """Events as they happen: async for event in app.events("bell", "agent")"""
        if self._ended:
            return
        queue = asyncio.Queue()
        entry = (queue, set(names))
        self._listeners.append(entry)
        try:
            await self._subscribe()
            while not (self._ended and queue.empty()) and (item := await queue.get()) is not None:
                yield item[1]
        finally:
            self._listeners.remove(entry)

    async def panes(self):
        return [Pane(self, p) for p in (await self.call("list"))["panes"]]

    async def pane(self, pane_id=None):
        """The one with this id, or the one you used last."""
        panes = await self.panes()
        if pane_id:
            return next((p for p in panes if p.id == pane_id), None)
        return max(panes, key=lambda p: (p.info.get("focused", False), p.info.get("last_focus", 0)), default=None)

    async def windows(self):
        known = {p.id: p for p in await self.panes()}
        return [Window(w["active"], [Tab(t["title"], t["current"], [known[i] for i in t["panes"] if i in known]) for t in w["tabs"]])
                for w in (await self.call("windows"))["windows"]]

    async def perform(self, action, pane=None):
        answer = await self.call("action", action=action, **({"pane": pane.id} if pane else {}))
        return await self.pane(answer["pane"]) if answer.get("pane") else None

    async def new_tab(self, command=None):
        return await self.perform("run:" + command if command else "new_local_tab")

    async def new_window(self):
        return await self.perform("new_window")

    async def get(self, option):
        """The value of an option in the configuration."""
        return (await self.call("option", name=option))["value"]

    async def set(self, option, value):
        await self.call("option", name=option, value=value)

    async def say(self, text):
        """A short message at the bottom of the window."""
        await self.call("say", text=text)


async def connect():
    try:
        reader, writer = await asyncio.open_unix_connection(_socket_path(), limit=64 << 20)
    except OSError as why:
        raise Error("axeTerm is not running") from why
    app = App(reader, writer)
    if cookie := os.environ.pop("AXETERM_COOKIE", None):
        await app.call("hello", cookie=cookie)
    return app


def run(main):
    """Connects, runs main(app), and ends with it."""
    async def go():
        return await main(await connect())
    try:
        return asyncio.run(go())
    except KeyboardInterrupt:
        return None
