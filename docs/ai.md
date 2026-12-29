# Working with AI

## Agents in tabs

Run Claude Code, Codex or another agent in a tab, and the tab tells you about it:

- It takes the name of the task.
- A spinner means it is working, **?** that it waits for you, **✓** that it is done, **!** that it failed. The signs for "done" and
  "failed" go away once you have looked.
- Pointing at the tab shows the current step, such as "Edits login.ts". Vertical tabs show it all the time.
- You get a notification when an agent you are not looking at needs you or finishes.

Ctrl+Shift+L lists the agents of every tab and window, also when each window was started by itself, with what is changed (git) in the folder of each; D shows those changes. Ctrl+Shift+J goes to the one that needs you most.

Claude Code tells axeTerm by itself whether it works, waits for you, is done, or still has something running in the background. There is
nothing to set up. It uses the [program status protocol](https://www.superlogical.com/rex/docs/build/program-status) (OSC 7501), which works
over ssh as well and is open to every program, such as a build or a deploy.

**Connect Claude Code** in Settings, AI, to see each step, too, such as "Edits login.ts", and what it said last. This installs a small plugin
with Claude Code's own `claude plugin` command. It does nothing in other terminals and takes about two milliseconds a step.

For agents that say nothing, and for Claude Code inside tmux, axeTerm goes by the title they set and by their output, which shows working and
done but not waiting. Scripts can report with `axectl status working "Runs the tests"`, then `axectl status done`.

## Asking

Ctrl+Shift+Y opens the panel. The command palette and the menu of the right mouse button also have:

- **Explain with AI**: the selection, or the output of the last command.
- **Fix the last command with AI**
- **Describe a command to AI**

An answer with a command has a button that puts it at your prompt. Enter in the empty box does the same. It is never run for you.

The first time you choose who answers. axeTerm starts that program on your computer, so it uses the account you are signed in to
there, and axeTerm itself stores no keys. For a local model, set `ai-command = ollama run llama3.2`.

**What is sent:** your question, the text it is about, the name of the folder and of the operating system, and the conversation so far.
Nothing is sent before you ask. What looks like a password or key is replaced by `[removed]`; that is a safety net and no guarantee.
`claude` and `codex` are started without tools or in a read-only sandbox, because text on a screen can come from anybody.

To ask from anywhere, bind a key of your desktop to `axeterm --action ai_ask`.

## Letting AI apps look into the terminal

axeTerm comes with an [MCP](https://modelcontextprotocol.io) server, `axeterm-mcp`. An app that is connected can list panes, read one,
get the last command with its output, and put a command at the prompt. It cannot run anything.

Set `api = true` first ("Scripts may control panes" in Settings, AI). Then, for example:

```sh
claude mcp add axeterm -- axeterm-mcp
codex mcp add axeterm -- axeterm-mcp
```

Apps with a settings file take this:

```json
{ "mcpServers": { "axeterm": { "command": "axeterm-mcp" } } }
```

On a Mac the program is inside the app. Shells in axeTerm find it by themselves; an app that is started from elsewhere needs the whole path,
`/Applications/axeterm.app/Contents/MacOS/axeterm-mcp`.

**ChatGPT's "Work with Apps" on macOS** reads terminals through the system's accessibility interface, but only those on a list that
OpenAI keeps: Terminal, iTerm, Warp and Prompt. axeTerm offers its text through that interface, so nothing is missing on this side, but it
is not on the list.

## Colors on the tabs

A stripe on each tab shows what goes on in it, for agents and for ordinary commands: blue works, yellow waits for you, green is done, red
failed. What you have already looked at steps back. `tab-status-colors = false` turns it off. Codex needs no setup: axeTerm follows the title
Codex gives its terminal, so leave its `terminal_title` setting on.
