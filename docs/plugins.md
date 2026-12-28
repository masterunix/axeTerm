# Plugins and scripts

## Plugins

A plugin is a program in any language. Put it into `~/.config/axeterm/plugins`, either as an executable file or as a folder with an
executable called `main` (or `main.py`, `main.sh`...), and turn it on in Settings, AI, or with `plugin = name`.

It runs as long as axeTerm does. Each line on its standard input is an event, each line it prints is a request, both as JSON:

```python
#!/usr/bin/env python3
import json, sys

def ask(method, **params):
    print(json.dumps({"method": method, "params": params}), flush=True)

for line in sys.stdin:
    event = json.loads(line)
    if event["event"] == "hello":
        ask("command", id="hi", title="Say hello")          # in the command palette
    elif event["event"] == "command":
        ask("say", text="Hello from a plugin")
    elif event["event"] == "command_finished" and event["exit_code"]:
        ask("badge", pane=event["pane"], text="failed")
```

[`examples/plugins/pomodoro`](../examples/plugins/pomodoro) is a complete one. What a plugin writes to its standard error goes to axeTerm's.
One that ends is started again twice.

A plugin that is on can read and type in every pane, so treat it like any program you install.

### Events

| Event | Fields besides `pane` |
|---|---|
| `hello` | `version` `name` `folder`; the first one, without `pane` |
| `pane_opened` `pane_closed` `focus` `bell` | |
| `title` `folder` `process` | a field of the same name |
| `command_started` | `command` |
| `command_finished` | `command` `exit_code` `seconds` |
| `agent` | `agent`: `name` `state` `task` `detail` `message` `since` `helpers` |
| `command` | `id`; somebody chose your entry in the command palette |

### Requests

Give a request an `id` and it is answered with `{"id", "result"}` or `{"id", "error"}`.

| Method | Parameters | |
|---|---|---|
| `title` `badge` `tab_color` | `pane` `text` | Empty text takes it back |
| `status` | `pane` `state` `text` `task` | `idle` `working` `waiting` `done` `failed` `none` |
| `notify` | `pane` `title` `body` | |
| `list` | | All panes, in the order of windows, tabs and splits |
| `text` | `pane` `what` | `all` (default), `screen` or `selection` |
| `last_run` | `pane` | `command` `output` `exit_code` `running` |
| `send` | `pane` `text` `paste` | Types it. `paste: true` pastes, so that it waits at the prompt |
| `focus` | `pane` | |
| `action` | `action` `pane` | Any action from [configuration.md](configuration.md#shortcuts) |
| `say` | `text` | A short message in the window |
| `command` | `id` `title` | Plugins only: an entry in the command palette |
| `status_bar` | `text` | Plugins only: text in the status bar, where `plugins` is among its items |

## Scripts

`axectl` does the same from a shell. What runs in a pane may set that pane's title, badge, color and status:

```sh
axectl status working "Uploads the build"
axectl title "Release 2.0"
axectl notify "Release" "Uploaded"
```

With `api = true`, `axectl list`, `text`, `send`, `action` and `call` reach every pane, also those of windows that are an axeTerm of their own; `events` are those of the axeTerm around it. The socket is only open to your own user.

## Python scripts

Files in `~/.config/axeterm/scripts` are in the command palette, those in `scripts/autostart` start with axeTerm. They use the module
`axeterm`, which comes along and needs nothing but Python 3. No setting is needed: axeTerm trusts the scripts it starts itself.

```python
import axeterm

async def main(app):
    pane = await app.new_tab()
    await pane.send_line("make test")
    done = await pane.wait_for("command_finished")
    await app.say("Tests passed" if done["exit_code"] == 0 else "Tests failed")

axeterm.run(main)
```

- `app`: `panes()`, `pane()` (the one in use), `windows()`, `new_tab()`, `new_window()`, `perform(action)`, `get(option)`, `set(option, value)`,
  `say(text)`, `events(...)`, and `call(method, ...)` for everything above.
- A pane: `title`, `folder`, `process`, `running`, `agent`, `send(text)`, `send_line(text)`, `paste(text)`, `text("all" | "screen" | "selection")`,
  `last_run()`, `split()`, `focus()`, `close()`, `perform(action)`, `set_title()`, `set_badge()`, `set_color()`, `notify()`, `wait_for(event)`.

`wait_for` after `send_line` finds the end of the command even if it was over before you asked: it looks at everything since the text was sent.
Text that was refused does not count. It raises `Error` when the pane is gone, or when more came than could be kept.

Two more methods: `windows` lists windows with their tabs and panes: of each tab the title, whether a command runs in it (`running`), and what you have not seen yet (`news`: `output`, `done` or `failed`). `option` reads an option (`name`) or sets it (`value`). `action` answers
with the pane it made, or with the one in front afterwards. `focus` and `action` bring back a hidden tab first. `send` fails if the pane is read-only or its program has ended.
