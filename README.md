# Jot

Offline notes for Omarchy. One window, plain text, nothing to configure.

![Jot](docs/screenshot.png)

Every note is a UTF-8 `.txt` file in `~/.local/share/jot/`. Jot never talks
to the network, and your notes stay readable by any editor, backup tool, or
sync daemon. The first line of a note is its title and the row in the list;
saving is automatic a beat after you stop typing, written atomically so a
full disk or a read-only folder fails the save instead of truncating a note.
Jot watches the folder: a note added or edited elsewhere appears a beat
later, and a note you have not changed follows that edit; a note holding
unsaved typing keeps your typing, which its next save writes.

Opening Jot when notes are already there starts a blank one, cursor in
it, so the first paste has a place to land. Bringing a running Jot
forward leaves that note where it is. Opening any other note puts the
cursor on a new line at the bottom and scrolls that line into view. A
note that already ended on its own line is left as it was, and a blank
note stays blank.

The window follows the desktop's Omarchy theme and language live, including
right-to-left layouts, and its corners match Hyprland's rounding.

Jot's launcher icon follows the theme too. Install its hook once:

```sh
omarchy hook install theme-set hooks/theme-set.d/20-jot-icon
```

It redraws the icon (accent square, sheet in the theme's surface) under
`~/.local/share/icons` whenever the theme changes, where it shadows any
installed copy — so a reinstall of Jot restores the default icon until
the next theme change, or until you run the hook's script again. The
app picker picks the new drawing up when it reloads its icons.

When Omarchy has a default coding agent, a **Send to agent** button appears
under the editor: it hands the whole note to that agent as its opening
prompt, through Omarchy's own prompt channel and as an argument rather than
a copy, so the clipboard stays yours. It arrives framed: a steady
introduction tells the agent the note is a day's thoughts rather than a
list of orders, and asks it to read the room, mark its guesses, and let
you lead. The note rides inside a per-send random tag so nothing in its
own text — not even a quoted `</note>` — can break it out of the frame. Jot itself stays offline; the agent
chooses what to do with the text from there. Off Omarchy the button hides
itself.

## Shortcuts

| Key | Action |
| --- | --- |
| `Ctrl+N` | New note |
| `Ctrl+F` | Search notes (Escape clears) |
| `Alt+Up` / `Alt+Down` | Previous / next note |
| `Ctrl+Delete` | Delete the note (asks; Enter confirms, Escape keeps it) |
| `Ctrl+S` | Save now (saving is automatic) |
| `Ctrl+Enter` | Send the whole note to the default coding agent (the button does the same) |
| `F1` or `Ctrl+?` | Show or hide the shortcuts |
| `Ctrl+Q` / `Ctrl+W` | Quit / close (the last keystrokes are saved first) |

Because Jot is an app you type into, every shortcut carries a modifier and
the editor keeps all the bare keys. The shortcut list also opens itself once
over a fresh, empty install, and hides behind the `?` in the status row for
anyone who never guesses the key.

## Install

```sh
git clone https://github.com/InTheoryTV/jot ~/.local/src/jot
cd ~/.local/src/jot
bin/build                                # cmake into build/
cmake --install build --prefix ~/.local  # puts Jot in the launcher (Super + Space)
```

Or tell your agent: install jot.

## Update

Nothing updates by itself — Jot installs no daemon and no schedule. Say
*update jot* to your agent, or run `jot-update`: it checks out the newest
version tag, rebuilds, and reinstalls for you. The clone you installed
from is the update channel, and if you deleted it, `jot-update` clones it
back to `~/.local/src/jot` first.

## Building from source

```sh
bin/build   # cmake into build/
bin/test    # builds, then runs the tests offscreen
```

## License

MIT — see [LICENSE](LICENSE).
