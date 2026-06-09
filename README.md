# patmind ✦

A terminal-based note-taking app where notes are **stars** and links are **constellations**.

Inspired by the aesthetics of star-chart software.

```
 ✦ PATMIND
 ─────────────────
  Stars: 5
 ─────────────────
  O ideas          │    . . · · ✦ ideas · · .
  o todo           │         ·    ·   ·
  . meeting        │   · ✦ todo · · · · · · ·
                   │         ·    ·
                   │    · · · ✦ meeting · · ·
```

---

## Build

```bash
# Requires: gcc, libncurses-dev
sudo apt install libncurses-dev   # Debian/Ubuntu
make
./patmind
```

---

## Controls

| Key | Action |
|-----|--------|
| `SPACE` | Create a new star (note) — you'll be prompted for a name |
| `ENTER` | Open editor for selected star |
| `TAB` | Cycle through stars (centers view on each) |
| `← → ↑ ↓` | Pan the star map |
| `D` / `Del` | Delete selected star |
| `R` | Reload all notes from disk |
| `Q` | Quit |
| `Ctrl+S` / `ESC` | Save & exit the editor |

---

## Linking Stars (Constellations)

Inside any note, write `[[star_name]]` to create a constellation line between two stars — just like Obsidian's graph view.

Example note content:
```
This idea connects to [[project_alpha]] and also to [[big_dream]].
```

Lines will be drawn between the stars automatically on save.

---

## Star Size & Brightness

- The more words in a note → the **larger** and **brighter** the star
- Each star gets a **random color** from a cosmic palette (warm whites, reds, blues, teals, golds…)

---

## Storage

All notes are plain `.txt` files stored in `./patmind_notes/`.

Each file has a one-line header comment for position/color metadata:
```
#patmind x=45 y=12 color=3
Your note content here...
```

You can edit them with any text editor — patmind will reload them with `R`.

---

## Dependencies

- `libncurses` (ncurses-dev on Debian/Ubuntu)
- Linux terminal with 256-color support (most modern terminals work)
