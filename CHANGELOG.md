# What is new

## 0.1.4

- Transparency and the blur behind the window have a section of their own in the settings, under "Look", and names one can find in the command palette
- Questions such as "Close this tab?" can be answered from the keyboard: Y or N, or the arrows, Tab and Enter, and you see which button is chosen

## 0.1.3

- What runs in axeTerm goes on when it was started as a systemd service, as with `systemd-run --user axeterm`: after a restart, a crash or "Bring all windows together", systemd used to end everything in it
- `axeterm --tab -e program` opens a program as a tab of the window you used last. With `programs-in-tabs = true` every `axeterm -e` does
- On KDE Plasma, nothing of axeTerm stays in the window manager when it was restarted or has crashed, and axeTerm finds its way back when the window manager itself starts anew

## 0.1.2

- A new icon: an axe made of glowing pixels, its edge in the colors of the looks. It is drawn for every size by itself, and the window "About axeTerm" shows it too
- On a Mac, the icon in the Dock is as large as those of the other apps
- On a Mac, the Services menu works with the text you have selected, and what a service gives back is typed
- tmux takes axeTerm for what it is where the name of the language does not say UTF-8, as in "en_IN": lines and letters that were copied there no longer turn into _
- With a prompt of two lines, `ask-before` and the suggestions know what is typed
- A folder that a program calls "/usr/" is the same as "/usr"
- Saved windows: hidden tabs come along, an axeTerm that does not answer no longer costs you what was saved before, and `axeterm --save-arrangement` says whether it worked
- A hidden tab of a window that comes back no longer lies over the one in front
- Of several chosen tabs only those you see chosen are closed, moved or grouped
- Instant replay: a step back is a step back also while the program goes on, and nothing you type there ends up in a pane behind it
- Settings: what an editor saves in the same moment stays, and what could not be written is kept until it can
- Shortcuts, looks, colors and values that cannot be are refused with a reason. Clearing a shortcut also works for those of the main settings and of included files
- Files that the settings include, looks and themes are followed however your editor saves them
- Commands and their output are known exactly: with every space and line end, with bash's history switched off, and without what the shell or its prompt writes afterwards
- Folders with `#`, `?` or `%` in their names are called what they are called
- "Find in every tab" goes to the line you chose, and the reader understands table cells of several lines
- Blocks and wide characters can be selected in text that runs from right to left, and links are found however they are spelled
- With `restore-lines = 0`, a restart keeps commands, their exit codes and what programs switched on, still without writing down anything of the screen
- A log that cannot go on says so
- On Linux, a new shell starts without copying anything of axeTerm first, which takes a few milliseconds less for every window and tab
- New tabs and splits are on this computer, also from a tab that is logged in to a server. "New tab on the same server" is in the palette, and `ssh-splits = true` brings back how it was
- Tabs can be dragged into and out of windows that were opened for a program, such as `axeterm -e` or with `--title`
- With more tabs than there is room for, the tab bar scrolls: with the wheel, and with a tab that is dragged to its end
- Soft text also shows on screens at 100 %
- On KDE Plasma, windows come back where they were: the same place, size, desktop and screen, maximized or kept above others, after a restart, after quitting and after a crash
- `axeterm --restart` changes every window over to the axeTerm it is called with, also those that were started from another folder or a package
- What a tab says when the mouse is on it stays inside narrow windows
- Questions and messages no longer break words in the middle
- A smaller download of the source: what was left of cool-retro-term's own program is gone

## 0.1.1

- On a Mac, axeTerm stays in the Dock when its last window is closed, and a click there opens a new one
- `axeterm --version`, `--help`, `--restart` and `--action` work without a screen, for example over ssh
- The README says how to install it on Arch Linux so that pacman takes it

## 0.1.0

The first release. There is a tour of everything in the [README](https://github.com/masterunix/axeTerm#readme), and these are the big things:

- Tabs tell what your AI agents are doing, and one shortcut takes you to the one that needs you
- Eleven looks with a phosphor glow, every part of them adjustable, and a plain one without
- Tabs on any edge, groups, splits, floating panes, and all tabs at once
- Windows come back after a restart, and programs keep running through a crash
- Marks, times and folding for every command in bash, zsh and fish
- Questions about what is on the screen, answered by the AI program you already use
- Servers and tmux sessions as if they were here
- Plugins in any language, Python scripts, and an MCP server
- On a Mac, a complete menu bar
