# Changelog

## 0.1.2 — 2026-12-24

- Opening Jot when notes already exist starts a blank one, cursor in it,
  so a paste has a place to land. Bringing a running Jot forward leaves
  that note where it is.
- Opening any other note puts the cursor on a new line at the bottom and
  scrolls that line into view. A note that already ended on its own line
  is left as it was, and a blank note stays blank.

## 0.1.1 — 2026-12-16

- Send-to-agent framing rewritten: the agent is told the note is a day's
  thoughts to read, sort only if it looks like sorting, and leave alone if
  it looks like material — the user leads.
- The note now rides inside a per-send random tag (`<note-xxxx>`), chosen
  so the note cannot contain either side of it; a quoted `</note>` can no
  longer close the frame early. Send path unchanged.

## 0.1.0 — 2026-12-16

First release.

- One window, offline plain-text notes: every note a UTF-8 `.txt` file in
  `~/.local/share/jot/`, first line the title, atomic autosave a beat after
  you stop typing.
- Search, `Ctrl+N`, `Alt+Up/Down`, delete with confirmation; `F1` for the
  shortcuts — which open on their own over a fresh, empty install, and hide
  behind a `?` in the status row for anyone who never guesses the key.
- Follows the Omarchy theme (colors, light/dark, Hyprland corner rounding),
  language (including right-to-left), and the launcher icon on every theme
  change with the shipped `theme-set` hook.
- **Send to agent** (`Ctrl+Enter`): the whole note goes to the Omarchy
  default coding agent through `omarchy-agent-prompt`, framed as shared
  context rather than a command; no clipboard, nothing over the network by
  Jot.
- The notes folder is watched: clean notes follow edits made elsewhere,
  unsaved typing is never overruled by the disk.
- `jot --version`, `jot --help`.
