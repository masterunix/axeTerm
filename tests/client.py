#!/usr/bin/env python3
"""client.py: the Python module against a stream in memory, where the order of everything is known."""
import asyncio, json, os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../resources/python"))
import axeterm


class Writer:
    def __init__(self, reader):
        self.reader = reader

    def write(self, data):
        self.reader.feed_data(json.dumps({"id": json.loads(data)["id"], "result": {"ok": True}}).encode() + b"\n")

    async def drain(self):
        pass


def begin():
    reader = asyncio.StreamReader()
    app = axeterm.App(reader, Writer(reader))
    tell = lambda name, pane="one", **more: reader.feed_data(json.dumps({"event": name, "pane": pane, **more}).encode() + b"\n")
    return app, axeterm.Pane(app, {"pane": "one"}), reader, tell


async def outcome(what):
    try:
        return await asyncio.wait_for(what, 1)
    except StopAsyncIteration:
        return "over"
    except Exception as e:
        return type(e).__name__ + ": " + str(e)


async def after_the_end():
    app, pane, reader, tell = begin()
    await pane.send_line("true")
    waiting = asyncio.ensure_future(outcome(pane.wait_for("command_finished")))
    await asyncio.sleep(0)
    reader.feed_eof()
    await app._task
    ended = "Error: axeTerm has ended"
    assert await waiting == ended
    assert await outcome(pane.wait_for("command_finished")) == ended
    assert await outcome(anext(app.events("command_finished"))) == "over"
    assert await outcome(app.panes()) == ended


async def last_words():
    app, pane, reader, tell = begin()
    await pane.send_line("true")
    tell("command_finished", exit_code=4)
    reader.feed_eof()
    await app._task
    assert (await outcome(pane.wait_for("command_finished")))["exit_code"] == 4


async def bursts():
    for others in (0, 999, 1000, 5000):
        for pane_of_titles in ("one", "two"):
            for listening in (True, False):
                app, pane, reader, tell = begin()
                await pane.send_line("false")
                if listening:
                    task = asyncio.ensure_future(outcome(pane.wait_for("command_finished")))
                    await asyncio.sleep(0)
                tell("command_finished", exit_code=1)
                for i in range(others):
                    tell("title", pane_of_titles, title=str(i))
                tell("command_finished", exit_code=0)
                if not listening:
                    await asyncio.sleep(0.05)
                    task = asyncio.ensure_future(outcome(pane.wait_for("command_finished")))
                first = await task
                assert first["exit_code"] == 1, (others, pane_of_titles, listening, first)
                assert (await outcome(pane.wait_for("command_finished")))["exit_code"] == 0
                app._task.cancel()


async def closed():
    app, pane, reader, tell = begin()
    await pane.send_line("exit")
    task = asyncio.ensure_future(outcome(pane.wait_for("command_finished")))
    await asyncio.sleep(0)
    tell("pane_closed")
    for i in range(1000):
        tell("title", "two", title=str(i))
    assert await task == "Error: the pane is gone"
    app._task.cancel()


for test in (after_the_end, last_words, bursts, closed):
    asyncio.run(test())
print("fine")
