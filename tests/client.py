#!/usr/bin/env python3
"""client.py: the Python module against a stream in memory, where the order of everything is known."""
import asyncio, json, os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../resources/python"))
import axeterm


class Writer:
    def __init__(self, reader):
        self.reader, self.panes = reader, None

    def write(self, data):
        self.reader.feed_data(json.dumps({"id": json.loads(data)["id"], "result": {"ok": True, **({"panes": self.panes} if self.panes else {})}}).encode() + b"\n")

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


async def many_panes():
    """What is kept is for who sent something, and not for every pane there ever was."""
    app, pane, reader, tell = begin()
    await pane.send_line("true")
    for i in range(3000):
        tell("pane_opened", str(i))
        tell("command_finished", str(i), exit_code=0)
        tell("pane_closed", str(i))
    await asyncio.sleep(0.2)
    assert len(app._recent) == 1, len(app._recent)
    # Nor for all that something was sent to. The latest can still be asked about.
    for i in range(1000):
        other = axeterm.Pane(app, {"pane": f"x{i}"})
        await other.send_line("exit 3")
        tell("command_finished", other.id, exit_code=3)
        tell("pane_closed", other.id)
    await asyncio.sleep(0.2)
    assert len(app._recent) <= 200 and len(app._since) <= 200, (len(app._recent), len(app._since))
    assert (await outcome(other.wait_for("command_finished")))["exit_code"] == 3
    assert await outcome(other.wait_for("command_finished")) == "Error: the pane is gone"
    tell("command_finished", exit_code=0)
    assert (await outcome(pane.wait_for("command_finished")))["exit_code"] == 0
    assert not app._listeners
    app._task.cancel()


async def gone_before():
    """Nobody waits for ever for a pane that is not there."""
    app, pane, reader, tell = begin()
    app._writer.panes = [{"pane": "two"}]
    assert await outcome(pane.wait_for("command_finished")) == "Error: the pane is gone"
    app._writer.panes = [{"pane": "one"}]
    task = asyncio.ensure_future(outcome(pane.wait_for("command_finished")))
    await asyncio.sleep(0.05)
    tell("command_finished", exit_code=5)
    assert (await task)["exit_code"] == 5
    app._task.cancel()


for test in (after_the_end, last_words, bursts, closed, many_panes, gone_before):
    asyncio.run(test())
print("fine")
