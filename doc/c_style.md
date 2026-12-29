# C source style

`python3 tools/format.py` lays the source out. The style is Google's, with the changes in
[`.clang-format`](../.clang-format): 80 columns, and the body of a function always on its own lines.
`python3 tools/format.py --check` changes nothing and names the files that need it.

It needs clang-format 18.1.3 exactly, because even patch releases lay some lines out differently:

```bash
pip install clang-format==18.1.3
```

Run the script and not clang-format itself. It leaves alone the rows of arrays, which are laid out
by hand to be read as tables.

## Rules that the formatter does not apply

**Names.** Functions and types are `PascalCase`, variables and fields `lower_case`, globals
`g_name`, constants `kName`. Where the original's symbol is known, its name is kept, also where it
departs from this.

**Integers.** Keep the exact widths and the casts. The game depends on 16-bit arithmetic
([`sdl-port.md`](sdl-port.md), "Arithmetic").

**Files.** Each module has one header, which is its public interface and includes what it needs. A
`.c` includes its own header first, then the headers of the modules that it uses. Header guards are
`RETAL_<FILE>_H`. The order in a `.c` is the file comment, the includes, constants and types, data,
functions. There are no banners between them.

**Blank lines.** One between top-level items, one after the local declarations of a function, and
none after `{` or before `}`.

**Numbers.** Decimal for a quantity, such as a time, a distance or a screen position. Hexadecimal
for what consists of bits or is an address, such as a mask, a port, a scancode or an offset. A time
in whole seconds is `SECONDS(5)`. Name a number that is used in more than one place for the same
reason.

## Comments

They are for a C programmer who may have played the game and has not read this source.

- `//` for all of them, and `/* */` only inside a line of code.
- Each file starts with `// name: summary.`
- Above a function, say first what it is for, in the words of the game: what the player sees, or
  what the caller gets. Then say only what the code cannot, such as units and ranges, what must be
  called first, or what would break.
- Explain a trick at the trick, not above the function.
- Do not repeat what the statements say. No comment is better than one that does.
- Plain, formal sentences.

Some comments are tags. Keep them when you change the code:

| Tag | Meaning |
|---|---|
| `asm: NAME START..END` | the procedure of the original that this was translated from, and its addresses |
| `gap` | a difference from the original that is still to be closed |
| `settled` | a compromise that was accepted, and why |
| `deliberate` | a difference that is wanted |
| `port-only` | code with no counterpart in the original |
