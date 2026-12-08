# nyuGUI-tui

A terminal port of `nyuGUI-cpp`. It keeps the widget/class style of the
original library, but draws into a cell buffer and talks to the terminal with
ANSI escape sequences instead of SDL.

- No external libraries (no ncurses, no SDL).
- ANSI truecolor output.
- SGR mouse input: click, release, hover, drag, and wheel.
- UTF-8 text and wide-character aware layout.
- Alternate screen and raw mode are restored on exit.
- Header-only: copy `nyuGUI.hpp` into your project.

## Build and run

```sh
make -C nyuGUI-tui
./nyuGUI-tui/main
```

For a pseudo-terminal smoke test:

```sh
script -qfec './nyuGUI-tui/main' /tmp/nyu.log
```

A real TTY with truecolor and SGR mouse support is required. Most modern
terminals (kitty, WezTerm, Alacritty, foot, GNOME Terminal, Konsole, iTerm2,
Windows Terminal) qualify.

## What changed from the SDL version

The public widget names and chainable setters are preserved:

```cpp
Root app;
app.setTitle("Demo").setWidth(Dim{1.0f, 0}).setHeight(Dim{1.0f, 0});

TextButton button;
button.setSize(Dim{0.4f, 0}, Dim{0.0f, 3})
      .setPosition(Dim{0.3f, 0}, Dim{0.5f, 0})
      .setText("Click Me!")
      .setParent(&app);

button.setOnClick([] { /* ... */ });
app.run();
```

Important differences:

- **Units are terminal cells**, not pixels. A height of `Dim{0.0f, 3}` means
  three rows; a width of `Dim{0.5f, 0}` means half the parent width in columns.
- **The terminal controls the root size.** `Root` follows `TIOCGWINSZ` and
  calls `setOnResize` when the terminal is resized. `setSize` only sets a
  fallback for non-TTY/headless construction.
- **Fonts are cell-based.** `setFontSize`, `setFontFile`, and `setFont` remain
  for source compatibility but are no-ops.
- **Images use half-block graphics.** `ImageLabel` supports binary PPM (`P6`),
  ASCII PPM (`P3`), PGM (`P5`/`P2`), and uncompressed 24/32-bit BMP. PNG and
  JPEG are not decoded internally; unsupported files render a small
  `[image]` placeholder.
- **Default cell-oriented values** are used for sizes that were pixels in the
  SDL version, for example `TextInput` padding defaults to 1 cell, slider track
  height to 1 row, and scrollbar thickness to 1 column.

## Input

- Mouse: click buttons, focus text inputs, drag sliders and scrollbars, drag
  the wheel over scrolling frames. Hover states are updated continuously.
- Keyboard: printable UTF-8 text, arrows, Home/End, Delete, Backspace, Enter.
- Tab / Shift-Tab cycles focus through visible `TextInput` widgets.
- Escape clears focus.
- Ctrl-C or Ctrl-Q exits.
- Terminal paste works through bracketed paste.

`setOnKeyPress` receives a platform-independent `KeyEvent` instead of
`SDL_KeyboardEvent`. `setOnMouseMove` still uses `(float, float)` cell
coordinates. `setOnResize` receives `(columns, rows)`.

## Layout and drawing

`Widget`, `TextLabel`, `TextButton`, `TextInput`, `Slider`, `ScrollingFrame`,
and `ImageLabel` all draw through the same `Screen` cell buffer. Drawing is
diff-based: only changed cells are emitted each frame, so idle animations and
the text cursor stay cheap.

Colors use `HexColor` and the same helpers as the original:

```cpp
widget.setBackgroundColor(fromHexRGB(0x1F6FEB));
label.setTextColor(fromHexRGB(0xE6EDF3));
```

Alpha is blended into the existing cell background.

## Files

- `nyuGUI.hpp` — header-only TUI library.
- `main.cpp` — demo with scrolling list, text input, button, slider, and image.
- `assets/nyu.ppm` — tiny PPM image used by the demo.
