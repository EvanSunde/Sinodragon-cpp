# Sinodragon

A layer-compositing RGB lighting daemon for Redragon keyboards, written in C++.

Effects are stacked like layers in an image editor, grouped into profiles, and
switched automatically by whichever window has focus. It runs as a background
daemon and is driven at runtime through a control socket, so lighting can be
bound to a key, changed from a script, or wired into CI.

```bash
sinodragon --daemon        # run it
sinoctl ui                 # open the configurator
sinoctl profile magma      # switch profiles
sinoctl brightness 40      # dim it
sinoctl game tetris start  # play something
sinoctl state build fail   # turn the F row red from a CI script
sinoctl chroma status      # what a Chroma-enabled game is showing
```

---

## Contents

- [Install](#install)
- [Running it](#running-it)
- [The configurator](#the-configurator)
- [Commands](#commands)
- [Configuration](#configuration)
- [Effects](#effects)
- [Games](#games)
- [System-state layers](#system-state-layers)
- [Temporary profiles](#temporary-profiles)
- [Chroma games](#chroma-games)
- [Shell completion](#shell-completion)
- [Architecture](#architecture)
  - [Compositors](#compositors)
- [Packet format](#packet-format)

---

## Install

Dependencies:

- A C++17 compiler and CMake ≥ 3.16
- `hidapi` (found via its CMake package or via pkg-config)
- `libevdev` — reactive effects, the shortcut overlay and the games
- `tomlplusplus`
- `libX11` — optional, only for the X11 window backend

```bash
# Arch
sudo pacman -S hidapi libevdev tomlplusplus cmake

# Debian / Ubuntu
sudo apt install libhidapi-dev libevdev-dev libtomlplusplus-dev cmake
```

Build and install:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
sudo cmake --install build
```

That installs `sinodragon`, `sinoctl`, the udev rules and a systemd user unit.

### Permissions

The daemon needs to open the keyboard's `hidraw` node, and — for reactive
effects, the shortcut overlay and the games — to read `/dev/input/event*`.
Both are root-only by default:

```bash
sudo cp packaging/70-sinodragon.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

The rules use `TAG+="uaccess"`, which grants access to the locally logged-in
user. That is deliberately *not* "add yourself to the `input` group" — group
membership would let every process you run read your keystrokes.

If your keyboard is not a `258a` device, change the vendor id in the rules
file; `lsusb` will tell you what it is.

### Autostart

```bash
mkdir -p ~/.config/systemd/user
cp packaging/sinodragon.service ~/.config/systemd/user/
systemctl --user daemon-reload
systemctl --user enable --now sinodragon
```

The unit is wanted by `graphical-session.target`. If you enabled an older copy
that was wanted by `default.target`, `systemctl --user reenable sinodragon`
moves it.

The daemon is built to be started early and left alone:

- **No compositor yet.** With `window_source = "auto"` it looks every second
  for a minute, then stays on `default_profile` and checks every 30 s. It
  finds the compositor's socket in `$XDG_RUNTIME_DIR` even when systemd started
  it before the compositor exported `NIRI_SOCKET` and friends.
- **No keyboard yet.** It starts anyway and opens the keyboard when it appears.
  `sinoctl status` shows `disconnected, retrying` meanwhile.
- **Broken config.** It reports the error and waits for the file to change
  instead of exiting into a systemd restart loop.
- **Unplug, replug, suspend.** The keyboard handle is reopened, the frame is
  re-sent (static profiles included), and input devices are rescanned every
  few seconds, so reactive effects, games and the shortcut overlay come back
  on their own.

---

## Running it

```
sinodragon [options] [config.toml]

  -c, --config <path>   Config file to load
  -d, --daemon          Run without the interactive prompt
  -p, --preview         Draw frames in the terminal instead of sending them
                        to the keyboard (implies --daemon)
  -s, --socket <path>   Control socket to listen on
      --no-socket       Do not listen for control commands
      --no-chroma       Do not serve the Chroma SDK REST API (port 54235)
      --no-ui           Do not serve the configurator (`sinoctl ui`)
      --lock <path>     Single-instance lock file (default: socket path + .lock)
      --no-lock         Allow more than one instance (not recommended)
  -h, --help            Show this help
  -v, --version         Show the version
```

With no config argument it looks for `$XDG_CONFIG_HOME/sinodragon/config.toml`,
then `~/.config/sinodragon/config.toml`, then `./configs/config.toml`.

Only one daemon runs at a time: a second one refuses to start (exit code 3)
rather than fighting the first over the keyboard. The lock is released
automatically when the daemon exits, crash included. To drive two keyboards
with two daemons, give each its own `--socket` (which gives each its own lock);
`--no-lock` disables the check entirely.

`--preview` renders each frame as coloured blocks laid out in the physical key
grid. It decodes the same bytes that would go to the device, so what you see
includes master brightness — useful for building effects with no keyboard
attached.

SIGINT and SIGTERM blank the keyboard and exit cleanly rather than leaving the
last frame frozen on it.

## The configurator

```bash
sinoctl ui
```

opens a configurator served by the daemon itself: no extra service, no
Electron, nothing to install. It opens in an app window of Chromium, Chrome,
Brave, Edge or Vivaldi if one is installed, and in your default browser
otherwise; `sinoctl ui --print` prints the address instead, and
`SINODRAGON_BROWSER=firefox sinoctl ui` picks the browser.

What it does:

- **Live board.** The on-screen keyboard mirrors the real one frame by frame.
  Hover a key for its label, keycode and the layer painting it. It says which
  profile is showing and why ("kitty is mapped to it", "title rule YouTube").
- **Profiles.** A gallery with animated previews rendered by the daemon with
  the real effects, search, categories and favourites. Duplicate, rename,
  delete (with undo), set as default, and import or export a profile as TOML:
  paste a snippet anywhere, or drop a `.toml` file on the page.
- **Layers.** Drag to reorder, hide, solo, blend mode and opacity, and target
  zones or keys picked on the board. Every effect setting has a control drawn
  from the effect's own description, a reset to its default, and an **ⓘ**
  that explains what it does visually, with its range, its default and a
  small "lower vs higher" preview. Randomize varies a layer within sensible
  ranges. Every reacting effect has the same *Reacting to typing* panel
  (style, colour, size, speed, decay, brightness, hold), with a **Press to
  test** button that fires a pretend keypress so you can see a reaction
  without typing.
- **Wallpaper colours.** Each layer has a *Colours from your wallpaper* panel:
  palettes generated from your wallpaper (matugen or pywal) in six harmonies
  (wallpaper, analogous, complementary, split, triad, mono), applied in one
  click, with **Shuffle** and the seed shown so a palette you like can be
  found again. *Follow the wallpaper* writes `theme = true` so the layer
  recolours itself when the wallpaper changes, and every colour picker has a
  row of `@accent`-style wallpaper colours. **Randomize** takes its colours
  from a fresh wallpaper palette. Settings shows the theme source and its LED
  colours.
- **Settings.** **Calibrate** walks you through LED correction by eye, with
  the keyboard showing each test as you go: make full white look white with
  two sliders (warmth and tint), move gamma until a grey ramp steps evenly,
  then check purple, orange, yellow, cyan, pink and a warm skin tone against
  swatches on screen. Esc cancels and puts the saved correction back. The raw
  red, green, blue and gamma sliders and the *Neutral*, *Tame blue* and
  *Budget keyboard* presets are there too, with white, grey-ramp and
  colour-bar test patterns. Also timing, hot reload, the wallpaper colours file, window
  switching and Chroma games. Each says whether it applies at once, on save,
  or after a restart. The keyboard's identity (vendor and product id, packet
  layout, layout files) is shown but never edited, so a slip cannot lose the
  keyboard.
- **Effects.** All 27 effects with live previews and descriptions; add one
  to a profile in one click.
- **Zones.** Paint named zones by clicking or dragging across keys.
- **Apps.** Every window you have focused, with one-click profile and shortcut
  assignment; title rules with a tester that follows the window you have open;
  shortcut overlays edited by clicking keys.
- **Games and tools.** Start and stop games, drive the pomodoro timer, test
  status lights and metrics, and switch the Chroma mode.

**Live check and live update.** Every edit is checked as you type (unknown
keys, values out of range, bad colours, labels not on the board), and the
daemon runs its real config loader over the result a moment later. Problems
show inline and in the badge at the top; nothing invalid is sent or saved.

With **Live** on, every slider drag or colour change is shown on the keyboard
at once: the profile you are editing is drawn in place of the window-driven
one (settings are retuned in place, so a simulation is not restarted by a
drag). It stays until you save, discard, or press *Resume automatic
switching*. With Live off, edits only show on screen until you press
**Apply** (or **Revert**). Either way nothing reaches your config files until
you press **Save** (Ctrl+S); undo and redo are Ctrl+Z and Ctrl+Shift+Z, and
Ctrl+K opens a command palette.

### Where it saves

Your hand-written `config.toml` is never rewritten, so its comments and
layout stay yours. The configurator writes only what differs from it, into
`profiles.d/` next to it:

```
~/.config/sinodragon/
  config.toml                   yours, never touched
  profiles.d/
    deepfocus.toml              a profile you changed or created in the UI
    ui.settings.toml            changed settings ([device] LED correction and
                                timing, [theme], [hypr], [chroma]), mappings,
                                title rules, zones, shortcut sets, and a
                                [remove] list of config.toml entries you deleted
  ui-state.json                 favourites
```

Every `*.toml` in `profiles.d/` is merged over `config.toml`: files you write
yourself first, then the ones the configurator manages (they start with a
`# Managed by the Sinodragon configurator` line), each in alphabetical order.
A profile, zone, mapping or shortcut set in a later file replaces the whole
entry of the same name. Delete a managed file to fall back to `config.toml`.
Hot reload watches `profiles.d/` too.

### Security

A server on localhost can be reached by any website you visit, so the
configurator only listens on 127.0.0.1 and every request must carry a random
token that changes each time the daemon starts. `sinoctl ui` gets it over the
control socket (mode 0600) and passes it once in the address; the page trades
it for an HttpOnly, SameSite=Strict cookie and removes it from the address
bar. Requests whose `Host` is not `127.0.0.1:<port>` or `localhost:<port>`
(DNS rebinding), whose `Origin` is another site, or that a browser marks as
cross-site are refused, POSTs must be JSON, and the page runs under a strict
Content Security Policy.

```toml
[ui]
  enabled = true   # set false to not serve it at all (or run with --no-ui)
  port = 54236     # loopback only; the next free port is used if it is taken
```

### Working on the UI

The UI is Svelte + Vite in `ui/`. Its build output (`ui/dist`, about 200 KB)
is committed and embedded into the daemon at CMake time, so building the
daemon never needs Node. After changing it:

```bash
npm --prefix ui ci
npm --prefix ui run build                         # then rebuild the daemon
npm --prefix ui run dev -- --mode mock            # fake data, no daemon needed
SINODRAGON_URL="$(sinoctl ui --print)" npm --prefix ui run dev   # against the daemon
```

---

## Commands

The same commands work at the interactive prompt and through `sinoctl`.

| Command | Description |
| --- | --- |
| `status` | Device, transport, active profile, brightness, running game |
| `list` | Presets, and which are currently drawn |
| `profiles` | Configured profiles |
| `profile <name>` | Activate a profile |
| `profile <name> for <30s\|5m\|1h>` | Hold a profile, then go back to the one the current window asks for |
| `brightness [0-100]` | Get or set master brightness |
| `frame <ms>` | Animation frame interval |
| `set <index> <key> <value>` | Change a preset parameter live |
| `toggle <index>` | Toggle one preset on or off |
| `game list` | Configured games |
| `game <name> <start\|stop>` | Run a game; `game stop` stops whichever is running |
| `metric <name> <0..1>` | Feed a value to a `system_meter` layer |
| `state <name> <value>` | Set a `status_light` state |
| `pomodoro <start\|pause\|reset\|skip\|status>` | Drive a `pomodoro` layer |
| `chroma [auto\|layer\|off\|status]` | What to do with Chroma SDK game lighting — see [Chroma games](#chroma-games) |
| `complete <profiles\|games\|commands>` | Names for shell completion |
| `reload` | Re-read the config in place |
| `watch <on\|off>` | Watch the config file for changes |
| `ui` | The configurator's address (`sinoctl ui` opens it) |
| `quit` | Shut the daemon down |

`sinoctl` exits non-zero when the daemon rejects a command, so scripts can
branch on it:

```bash
sinoctl profile "$1" || notify-send "no such profile: $1"
```

The socket lives at `$XDG_RUNTIME_DIR/sinodragon.sock`, mode 0600.

### Binding to a key

```bash
# Hyprland
bind = SUPER, F1, exec, sinoctl profile coding
bind = SUPER, F2, exec, sinoctl brightness 20
```

```kdl
// niri -- config.kdl. Each argument is its own string.
binds {
    Mod+F1 { spawn "sinoctl" "profile" "coding"; }
    Mod+F2 { spawn "sinoctl" "brightness" "20"; }
    Mod+F3 { spawn "sinoctl" "profile" "focus" "for" "25m"; }
}
```

---

## Configuration

One TOML file. See `configs/config.toml` for a full working example.

### `[device]`

| Key | Default | Meaning |
| --- | --- | --- |
| `name` | `"Unknown Device"` | Display name |
| `vendor_id`, `product_id` | `0` | USB ids |
| `packet_header` | `[]` | Bytes prepended to every report |
| `packet_length` | `0` | Total report size |
| `layout` | — | CSV of key labels, relative to the config file |
| `keycodes` | — | CSV of evdev names; without it reactive effects and games are inert |
| `transport` | `"hidapi"` | `hidapi`, `preview` or `logging` |
| `frame_interval_ms` | `33` | Animation tick |
| `reactive_frame_interval_ms` | `33` | Faster tick for a few seconds after a keypress on a reactive profile, and during crossfades; `0` disables |
| `min_send_interval_ms` | `33` | Shortest gap between two frames sent to the keyboard. Raise it if the keyboard ever drops off USB under load |
| `transition_ms` | `350` | Crossfade when the profile changes (window focus, `profile`, a hold ending). `0` cuts instantly; the shortcut overlay, games and Chroma always switch instantly |
| `color_balance` | `[1, 1, 1]` | Per-channel strength `[red, green, blue]`, 0-1, applied only to what the keyboard receives. Budget keyboards often have a blue channel that swamps the others -- white looks blue, purples overpower -- and `[1.0, 0.9, 0.7]` evens that out |
| `gamma` | `1.0` | Above 1 deepens mid tones on keyboards that drive their LEDs linearly, where colours look washed out. Try `1.8`-`2.2` |
| `brightness` | `100` | Master brightness, 0–100 |
| `config_watch_mode` | `false` | Watch the config file from startup |
| `preview_transpose` | auto | Override the preview's grid orientation |

### `[hypr]`

| Key | Default | Meaning |
| --- | --- | --- |
| `enabled` | `false` | Enables window watching and the shortcut overlay |
| `window_source` | `"auto"` | `auto`, `hyprland`, `niri`, `sway`, `x11` or `none` |
| `events_socket` | auto | Override the compositor socket path |
| `shortcuts_overlay_effect` | — | Inline effect drawn while a modifier is held |

### `[zones]`

Named sets of key labels, referenced by a layer's `zones`.

```toml
[zones]
  function = ["F1", "F2", "F3", "F4", "F5", "F6"]
  wasd = ["W", "A", "S", "D"]
```

Labels must match the layout CSV exactly.

### `[profiles.<name>]`

A profile is an ordered stack of layers, drawn bottom to top.

```toml
[[profiles.coding.layers]]
  type = "static_color"
  color = "#FFFF40"

[[profiles.coding.layers]]
  type = "rainbow_wave"
  speed = 0.8
  zones = ["function"]      # restrict to a zone
  blend = "screen"          # normal | add | multiply | screen
  opacity = 0.6             # 0.0 - 1.0
```

- `type` names the effect; everything else is passed to it as a parameter.
- `zones` and `keys` restrict which keys the layer touches. With neither, it
  covers the whole board and paints over everything below it.
- `blend` and `opacity` control how it combines with the layers below. The
  default — opaque `normal` — simply overwrites, which is the historical
  behaviour.

### `[apps]`

```toml
[apps]
  default_profile = "liquid_n"
  default_shortcut = "default"

[apps.mappings]
  Code = "coding"
  kitty = "maze"
  [apps.mappings.zen]
    profile = "food"
    shortcut = "zen"

# Title rules are checked before class mappings; first match wins.
[[apps.title_rules]]
  contains = "youtube"       # case-insensitive substring
  class = "firefox"          # optional, restricts the rule
  profile = "video"

# `class` may be a case-insensitive glob, and then `contains` is optional:
# Wine games are named after their .exe and Proton/umu games are
# steam_app_<id>, in whatever case the launcher picks.
[[apps.title_rules]]
  class = "*deadcells*"
  profile = "deadcells"

[[apps.title_rules]]
  class = "steam_app_*"      # umu runs everything as steam_app_default,
  contains = "Hades"         # so tell those apart by window title
  profile = "hades"

[[apps.title_rules]]
  class = "*.exe"            # any other Wine game
  profile = "game"
```

### `[shortcuts.<name>]`

```toml
[shortcuts.kitty]
  color = "#ff5500"
  ctrl = ["C", "D", "L", "Z"]
  ctrl_shift = ["C", "V", "T", "W"]
```

Modifier tokens joined with `_`, any order and case: `ctrl`, `shift`, `alt`,
`super`/`win`/`meta`. The overlay engages on an exact match, so `ctrl` and
`ctrl_shift` are separate entries.

### Hot reload

`reload`, or `config_watch_mode = true`, re-reads the config (and
`profiles.d/`) without dropping
the device handle or restarting the watchers. The active profile is kept if it
still exists. A config that fails to parse is rejected and the running one is
kept, so saving a half-written file will not black out your keyboard. Changing
the `[device]` section needs a new handle, so that one restarts the runtime.

---

## Effects

| Effect | Notes |
| --- | --- |
| `static_color` | `color` |
| `key_map` | Per-label colours (`key.<Label>`), `background` |
| `rainbow_wave` | A wave across the board. `speed`, `scale` (hue cycles per key), `angle` (degrees: 0 left to right, 90 top to bottom), `saturation`, `value`, `tint`, `tint_mix` |
| `star_matrix` | A twinkling starfield: stars flare at random and fade, each at its own brightness. `star`, `background`, `density` (share of keys lit), `speed` |
| `liquid_plasma` | Sine interference across the whole palette. `colors`, `scale`, `wave_complexity`, `contrast` (how strongly it reaches the palette's ends, default 1), `mix_mode` |
| `smoke` | fBm noise with wind. `octaves`, `persistence`, `lacunarity`, `drift_x/y`, `contrast` |
| `reaction_diffusion` | Gray-Scott. `feed`, `kill`, `du`, `dv`, `steps`, `zoom` |
| `doom_fire` | `cooling`, `spark_chance`, `spark_intensity`, `palette` |
| `reactive_ripple` | Rings from keystrokes. `wave_speed`, `decay_time`, `thickness` |
| `space_colonization` | Growing roots. `influence_dist`, `kill_dist`, `segment_len`, `lifespan` |
| `typing_heatmap` | Where you type. `half_life`, `gain`, `spread`, `palette` |
| `matrix_rain` | Falling code. `direction`, `speed`, `density`, `tail` |
| `lightning` | Forked bolts from keystrokes. `branch_chance`, `max_length`, `ambient_interval` |
| `fireworks` | Shells launched by keystrokes. `sparks`, `gravity`, `spark_life`, `palette` |
| `pomodoro` | Work/break timer as a bar — see below |
| `system_meter` | A value as a bar — see below |
| `status_light` | An externally driven state — see below |
| `chroma` | Frames from a Chroma-enabled game. `fill`, `map` — see [Chroma games](#chroma-games) |
| `aurora` | Northern-lights curtains drifting across the board, rays and a second hue at the top. `colors`, `crown`, `speed`, `width`, `curtains`, `brightness` |
| `pacifica` | Layered ocean swells with whitecaps where they meet. `colors`, `whitecap`, `speed`, `whitecaps` |
| `breathing` | A slow, natural pulse on Apple's `exp(sin)` curve, dimmed perceptually, never fully off, sweeping gently across the board. `colors` (one per breath), `rate` (per minute), `floor`, `sweep` |
| `metaballs` | Lava-lamp blobs that drift, merge and split. `colors`, `background`, `count`, `speed`, `size` |
| `flow` | Particles drifting on an invisible current, leaving trails; presses release bursts. `colors`, `background`, `count`, `speed`, `trail` |
| `web` | A press shoots strands of web in from several random directions to the key; holding keeps the web and spins cross-threads; release fades it. Any number of keys at once. `color`, `core`, `background`, `strands_min/max`, `reach`, `travel`, `decay`, `rings` |
| `audio` | What's playing: spectrum bars up the columns with falling peaks, or a pulse from the middle. `mode` (`bars`/`pulse`), `colors`, `background`, `peak`, `gain` |
| `screen` | Live screen ambience: each key takes the colour of the screen above it (`mirror`) or the whole board glows with its average (`average`). `fps`, `saturation`, `smoothing`, `brightness`, `output` |

`audio` and `screen` capture only while a layer using them is drawn, and stop
within three seconds of it leaving the board. Measured on a 1080p laptop:
`audio` (parec, 16 kHz mono, a 1024-point FFT every 32 ms) costs under 1% of a
core; `screen` (wlr-screencopy, about 3,000 sample points a frame) costs the
daemon under 1% and the compositor roughly 0.5% per fps for copying the frame
off the GPU, so 5% at the default 10 fps.

### Reacting to typing

Effects light up under your fingers. Every press lands, exactly once, in
physical key space, and the light is screen-blended so it shows on dark
palettes and bright ones alike. These keys work the same on every effect that
reacts:

| Key | Default | Meaning |
| --- | --- | --- |
| `reactive` | per effect | `false` turns all reaction off. Any `reactive_*` key implies `true` |
| `reactive_style` | per effect | `glow`, `ripple` (expanding ring), `splash` (glow + ring), `sparkle`, or `none` (keep only the effect's own reaction) |
| `reactive_color` | `auto` | `auto` (the effect's accent: its brightest colour), `rainbow` (a new hue each press), or `"#RRGGBB"` |
| `reactive_size` | ~1.3 | Reach in keys: glow radius, sparkle area, ring width |
| `reactive_speed` | ~10 | Ring speed, keys per second |
| `reactive_decay` | ~0.5 | Seconds for the light to fade to about a third |
| `reactive_intensity` | `1.0` | Brightness, `0` (off) to `2` |
| `reactive_hold` | `true` | A held key stays lit (WASD, modifiers) |

What each effect does out of the box:

| Effect | Reaction |
| --- | --- |
| `liquid_plasma` | Splash in its brightest colour; `reactive_displacement`, `reactive_phase_shift`, `reactive_turbulence` and friends also warp the liquid |
| `smoke` | Glow in `color_high`; `reactive_displacement` pushes the smoke |
| `rainbow_wave` | White ripple |
| `star_matrix` | A burst of sparkles around the key |
| `doom_fire` | The key catches fire and feeds flames that climb the board; a held key keeps burning |
| `matrix_rain` | A streak drops from the key |
| `reaction_diffusion` | Seeds the pattern at the key, with a soft glow |
| `space_colonization` | A press seeds a vine, or gives the growing one a new target to reach for |
| `reactive_ripple` | Rings, as before, now round and the right way up |
| `static_color`, `key_map` | Off by default; `reactive = true` for a glow |

While you type on a reactive profile the frame rate rises to
`reactive_frame_interval_ms` (`[device]`, default `33`, `0` to disable) for a
few seconds, so a slow ambient `frame_interval_ms` such as `100` does not make
reactions choppy. A keypress also wakes the renderer immediately.

### Night light and indicators

```toml
[night]
  mode = "auto"          # off | auto (sunset to sunrise) | on
  temperature = 3200     # kelvin at full night: candle-warm, never cold blue
  dim = 0.8              # brightness at full night
  fade_minutes = 45      # how long dusk and dawn take
  # latitude/longitude: read from hourbright's saved location when left out,
  # otherwise fixed hours (06:30 and 18:30) are used

[indicators]
  caps_lock = "@accent3"   # the Caps key lit while Caps Lock is on; "off" disables
  volume = true            # a bar on the F-row for a moment when the volume changes
  volume_color = "@accent"
  # volume_keys = ["F1", ..., "F12"]
```

Both sit after every effect and before the LED correction, so they apply to
whatever profile is showing. Caps Lock follows the keyboard's own LED. The
volume bar listens with one idle `pactl subscribe`, reads the level only when
the output volume or mute actually changes, and goes red when muted.
`sinoctl status` shows the night light's state and today's sun times.

### Wallpaper colours

The keyboard can wear your wallpaper's colours. matugen (or pywal) already
writes them out whenever the wallpaper changes; the daemon reads that file,
and when it changes the keyboard crossfades to the new colours on its own.

```toml
[theme]
  # Optional: found automatically at ~/.config/sinodragon/theme.json,
  # ~/.local/state/quickshell/user/generated/colors.json,
  # ~/.cache/matugen/colors.json or ~/.cache/wal/colors.json.
  source = "~/.local/state/quickshell/user/generated/colors.json"

[[profiles.wallpaper.layers]]
  type = "liquid_plasma"
  theme = true              # the best colour combination for this effect

[[profiles.wallpaper.layers]]
  type = "reactive_ripple"
  theme = "tertiary"        # the same, led by the wallpaper's other hue
  blend = "screen"

[[profiles.coding.layers]]
  type = "smoke"
  color_high = "@accent3"   # any colour setting can name a theme colour
```

Material You colours are pastels made for text on a screen; on an LED a pastel
reads as off-white. So alongside the file's own roles (`@primary`,
`@tertiary_container`, `@surface`, ...) there are LED versions that keep each
hue at full saturation:

| Token | What it is |
| --- | --- |
| `@accent`, `@accent2`, `@accent3` | Primary, secondary, tertiary, vivid |
| `@deep`, `@deep3` | Dark, saturated primary / tertiary: gradient bases |
| `@glow`, `@glow3` | Bright, lightly tinted: highlights, drop heads, sparks |
| `@bg` | Near-black with a hint of the primary |
| `@ink` | Black |

`theme = true` gives each effect a combination chosen for how it draws -- a
dark tinted base, the primary as the body, the tertiary (usually the
wallpaper's contrasting hue) as the highlight -- and anything the layer sets
itself still wins. Without a theme file the tokens use a built-in violet
palette, so a themed config always loads.

```bash
sinoctl theme                              # the colours and where they came from
sinoctl palette liquid_plasma              # a fresh palette, ready to paste
sinoctl palette liquid_plasma triad 42     # a specific harmony and seed
sinoctl palette 3 complementary            # try one on layer 3, live
```

`palette` builds colours from the wallpaper's hue with a colour-harmony rule
-- `wallpaper`, `analogous`, `complementary`, `split`, `triad`, `mono`, or
`random`. Smooth gradients (plasma, smoke, fire) only ever blend the lead hue
into a close neighbour; the contrasting hue is kept for things that land on a
few keys at a time (reactions, sparks, vine tips), so a palette blends rather
than breaking into blocks. Saturation follows the wallpaper's mood -- a muted
wallpaper gives soft colours, a vivid one vivid -- and `random` roams the
whole wheel half the time, so Randomize keeps its variety.

The daemon watches the colours file even when no layer uses it, so palettes
and the configurator's Randomize always start from the current wallpaper.

### Colour and motion

Palettes (`colors`, smoke's `color_low`/`color_high`, reaction-diffusion's
colours, the typing heatmap) blend through OKLab rather than raw RGB, so a
gradient between two hues stays saturated instead of passing through grey or
mud. Field effects are laid out on the physical board, so a ripple is round
and a wave runs straight. Rain and firework sparks are drawn between keys at
their exact position, so they glide at 10 fps instead of hopping.

`configs/config_preset_info.md` has the per-parameter detail for each effect.

---

## Games

Games take the keyboard over while they run and hand it back on stop.

```bash
sinoctl game list
sinoctl game tetris start
sinoctl game stop
```

Declare one as a layer in its own profile to make it available:

```toml
[[profiles.tetris_game.layers]]
  type = "tetris"
  step_interval = 0.4
```

| Game | Controls |
| --- | --- |
| `snake` | Arrows steer; Enter/Space restarts after a crash |
| `tetris` | Up/Down move, Space rotates, Left hard-drops |
| `pong` | Two players: left uses W/S, right uses Up/Down. First to `win_score` (7) wins. `opponent = "ai"` for solo |
| `life` | Press any key to toggle the cell under it |
| `connect4` | Two players; 1-7 drop a disc, Enter resets |
| `breakout` | Left/Right move the paddle, Space serves |
| `flappy` | Any key flaps |
| `simon` | Repeat the sequence on the A/S/D/F pads |
| `reaction` | Hit the key that lights, as fast as you can |

Tetris runs sideways: the board is six rows tall and sixteen wide, far too
short for pieces to fall down it, so gravity runs along the long axis and a
full *column* is what clears. Connect Four gets the opposite treatment — its
grid is 7x6, which fits as-is, so it is centred with a margin either side
rather than stretched.

Games need the `keycodes` CSV — that is how they read input.

---

## System-state layers

Layers driven by data instead of time.

```toml
[[profiles.sysmon.layers]]
  type = "system_meter"
  metric = "cpu"                    # cpu | memory | load | battery | <custom>
  bar_keys = ["F1", "F2", "F3", "F4", "F5", "F6"]
  blend = "add"
```

The bar fills `bar_keys` in the order listed. Meters paint their non-bar keys
black, so stack several with `blend = "add"` — otherwise each erases the one
below it.

Anything outside the daemon can drive a layer:

```toml
[[profiles.buildstatus.layers]]
  type = "status_light"
  signal = "build"
  keys = ["F1", "F2", "F3", "F4"]
  ok_timeout = 20.0
```

```bash
sinoctl state build busy     # amber sweep
make && sinoctl state build ok || sinoctl state build fail
sinoctl metric deploy 0.6    # feeds a system_meter with metric = "deploy"
```

`ok` fades out after `ok_timeout` so a green build does not stay lit all day.

The pomodoro timer works the same way — a layer you leave in a profile and
drive from outside:

```toml
[[profiles.focus.layers]]
  type = "pomodoro"
  work_minutes = 25.0
  short_break_minutes = 5.0
  bar_keys = ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0"]
```

```bash
sinoctl pomodoro start     # red bar draining across the number row
sinoctl pomodoro status    # work 12m41s remaining, round 2/4
sinoctl pomodoro skip
```

---

## Temporary profiles

`profile <name> for <duration>` holds a profile for a while and then goes back:

```bash
sinoctl profile focus for 25m
```

While the hold is up, switching windows does not change the lighting — it only
changes where the hold reverts *to*, so when it expires you get the profile for
whatever window you are actually looking at. `30s`, `5m` and `1h` all work, and
a bare number means seconds. `profile <name>` with no duration cancels a hold.

---

## Chroma games

Games with Razer Chroma support — Dead Cells, Dying Light and hundreds more —
light the keyboard themselves: health bars, damage flashes, ability cooldowns.
The daemon speaks the Chroma SDK REST API on `127.0.0.1:54235`, so that
lighting lands on this keyboard with no Razer software involved.

Two kinds of game reach it:

- **REST games** talk to port 54235 directly. Nothing to set up.
- **DLL games** link `RzChromaSDK64.dll`, which under Wine/Proton fails and
  disables their lighting. Drop the replacement from `tools/chroma-shim/` next
  to the game's `.exe` and it forwards the game's calls to the daemon. See
  [its README](tools/chroma-shim/README.md) for building it and for checking
  which kind a game is.

What a game sends is a picture, not data: Dead Cells paints a green bar along
the number row whose length is your health, on a pink background. Chroma
addresses a fixed 6×22 grid; each cell is mapped onto this board by evdev
keycode (from the `keycodes` CSV), then by layout label, so the same frame
lands on the right keys whatever the physical layout.

### Modes

```bash
sinoctl chroma auto     # default: a game sending frames takes the keyboard over
sinoctl chroma layer    # never take over; frames show only in a chroma layer
sinoctl chroma off      # games keep running, nothing is shown
sinoctl chroma status   # who is connected, frames received, what is showing
```

In `auto`, the first frame a game sends takes the keyboard over the same way a
built-in game does — the profile underneath is saved, window switches keep
updating it, and it comes back when the game leaves: when it unregisters on a
clean exit, or when it has sent neither a frame nor a heartbeat for `timeout`
seconds (a crash). A built-in game outranks a Chroma one, and the shortcut
overlay stays off while a Chroma game is showing — in a game you hold Shift
constantly.

Nothing polls. A frame arriving wakes the render thread, which draws it once;
with no game connected the server thread sleeps in `poll()` and the daemon
sends the keyboard nothing.

### Placing the frames yourself

To keep your own lighting and show the game only on some keys, put a `chroma`
layer in the profile for the game's window. When the active profile already has
one, `auto` leaves it alone instead of taking over:

```toml
[zones]
  numbers = ["Backtick", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "Minus", "Equal"]

[apps.mappings]
  # Proton games get the class steam_app_<id>; `hyprctl clients` (or xprop)
  # shows the real one.
  "steam_app_588650" = "deadcells"

[[profiles.deadcells.layers]]
  type = "liquid_plasma"

[[profiles.deadcells.layers]]
  type = "chroma"
  zones = ["numbers"]                # just the health bar
  blend = "screen"
```

### `[chroma]`

| Key | Default | Meaning |
| --- | --- | --- |
| `enabled` | `true` | Serve the REST API at all. Needs a restart to change |
| `mode` | `"auto"` | `auto`, `layer` or `off`; `chroma <mode>` changes it at runtime |
| `port` | `54235` | The port Chroma clients use. Change only for testing |
| `timeout` | `10.0` | Seconds of silence before a game is treated as gone |
| `fill` | `"dominant"` | Colour for keys with no Chroma cell: `dominant` (the frame's most common colour), `black`, or `"#RRGGBB"` |

`[chroma.map]` fixes keys the built-in table places wrongly on an unusual
board, as `label = "row,col"` or `label = "0xRRCC"` (an SDK `RZKEY` value):

```toml
[chroma.map]
  Del = "2,15"
  Fn  = "0x050C"
```

Only loopback is bound, and any request carrying an `Origin` header — what a
browser adds when a web page makes the request — is refused, so a website
cannot drive the keyboard. Any local program can, as with Razer's own server.

---

## Shell completion

Completions for bash, zsh and fish live in `packaging/completions/`. They ask
the running daemon for the real names, so a profile you added to your config
shows up without regenerating anything:

```bash
# bash
sudo install -m644 packaging/completions/sinoctl.bash \
  /usr/share/bash-completion/completions/sinoctl
# zsh
sudo install -m644 packaging/completions/_sinoctl /usr/share/zsh/site-functions/_sinoctl
# fish
install -m644 packaging/completions/sinoctl.fish \
  ~/.config/fish/completions/sinoctl.fish
```

With no daemon running they fall back to the static command list.

---

## Architecture

- **`Runtime`** owns the model, the transport, the engine and the single render
  thread, and is the only place commands are dispatched from. Every frontend —
  the interactive CLI, the control socket, the window watchers — goes through
  it, so there is one lock protecting the engine and one thread touching the
  device. Lock order is documented in `runtime.hpp`: the loop mutex may be
  taken before the engine mutex, never the reverse.
- **`EffectEngine`** composites layers into a frame: render each layer into a
  scratch buffer, then blend it through the layer's key mask, opacity and blend
  mode. The render thread parks on a condition variable when nothing is
  animating, so a static profile costs no frames per second.
- **`LightingPreset`** is the effect interface. Add one by subclassing it,
  implementing `render`, and registering it in `buildRegistry()` in `main.cpp`.
  `GamePreset` extends it for effects that take the keyboard over.
- **`DeviceTransport`** abstracts the device: `hidapi` for real hardware,
  `preview` for the terminal, `logging` for hex dumps. The hidapi transport
  reconnects on its own — three consecutive write failures close the handle and
  it re-enumerates on a backoff, so an unplug or a suspend/resume cycle
  recovers without a restart.
- **`WindowSource`** abstracts focus tracking, with Hyprland, niri, sway/i3
  and X11 backends chosen automatically. `auto` tries each compositor's own
  environment variable in turn and falls back to X11, so the same config works
  on a machine that switches between them.
- **`SystemState`** is the shared, cached source of `/proc` readings and of
  values pushed in over the socket.
- **`ChromaServer`** serves the Chroma SDK REST API from one `poll()` thread;
  **`ChromaState`** holds the latest frame; **`ChromaPreset`** maps it onto the
  board. The Runtime's Chroma takeover shares the save-and-restore slot that
  games and the shortcut overlay use.

### Compositors

| Backend | Detected by | Reports |
| --- | --- | --- |
| `hyprland` | `$HYPRLAND_INSTANCE_SIGNATURE` | Hyprland's event socket |
| `niri` | `$NIRI_SOCKET` | niri's JSON IPC event stream |
| `sway` / `i3` | `$SWAYSOCK`, `$I3SOCK` | the i3 IPC protocol |
| `x11` | `$DISPLAY` | `_NET_ACTIVE_WINDOW` |

All of them report the Wayland `app_id` (or the X11 class) as the window class
you match in `[apps.mappings]`, plus the title for `[apps.title_rules]`. Set
`window_source` to pin one; `events_socket` overrides the socket path for the
backend in use, which is occasionally useful when the daemon runs outside the
session's own environment.

niri is worth one note: it reports focus changes as a bare window id, so the
backend keeps its own table of open windows to resolve them. That table is
rebuilt from scratch whenever niri restarts, so restarting the compositor does
not need the daemon restarted with it.

The socket path itself is resolved on every reconnect: the environment
variable when it points at a live socket, otherwise the newest live
`niri.*.sock`, `hypr/*/.socket2.sock` or `sway-ipc.*.sock` in
`$XDG_RUNTIME_DIR`. That covers a daemon started before the compositor and a
compositor restarted under a new pid or instance signature.

### A note on KDE and GNOME

On Xorg they work through the X11 backend. On Wayland neither exposes a stable
active-window interface without a shell extension or a KWin script, so there is
no honest backend to ship. Drive `sinoctl profile` from your own key bindings
instead.

---

## Packet format

A 382-byte feature report: a 4-byte header, then RGB triplets for 96 keys, then
zero padding, sent with `hid_send_feature_report`.

```
vendor_id     = 0x258A
product_id    = 0x0049
packet_header = [0x08, 0x0A, 0x7A, 0x01]
packet_length = 382
```

The layout CSV lists keys in *packet* order, which on this keyboard runs down
the physical columns — 16 rows of 6 entries, where each CSV row is one physical
column of the board:

```
Esc,   Backtick, Tab,         Caps,       Shift, Ctrl
F1,    1,        Q,           A,          Z,     Win
F2,    2,        W,           S,          X,     Alt
...
Del,   Home,     End,         PgUp,       PgDn,  Right
```

A key's colour starts at byte `4 + index * 3`, where
`index = csv_row * 6 + csv_column`. `NAN` marks a position with no physical
key; it still occupies an index and is always sent as `00 00 00`.

The preview and the games both transpose this automatically, so "up" in a game
looks like up on the keyboard.

---

## Contributors

- @Evan (Lead Developer)
