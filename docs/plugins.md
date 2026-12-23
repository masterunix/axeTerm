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
| `list` | | All panes |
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

With `api = true`, `axectl list`, `text`, `send`, `action`, `events` and `call` reach every pane. The socket is only open to your own user.
