# WhatIsFocus

**Deterministic, geometry-aware dynamic tiling for Hyprland.**

WhatIsFocus is a C++ plugin that extends Hyprland's native Dwindle layout. It chooses where a new tiled window is inserted from the live geometry of existing windows, with optional per-application priorities.

## How it works

- **Opening:** choose an existing tile with the greatest `max(width, height)`. If several tiles tie, compare their positions using a recursive top-left-first spatial order.
- **Splitting:** divide the selected tile in half along its longer dimension. Squares split left/right. The new window always gets the first half: left or top.
- **Manual control:** Dwindle continues to handle manual resizing, moving, floating and fullscreen behavior. The updated geometry is used the next time a window opens.
- **Closing:** native Dwindle removal is enabled by default. An experimental custom removal mode can be enabled at build time.
- **Manual arrangement:** the `arrange` layout message explicitly rebuilds the current workspace using the same insertion rules.

<details>
<summary>Show implementation details</summary>

WhatIsFocus subclasses Hyprland's internal `CDwindleAlgorithm` and registers a tiled algorithm named `whatisfocus`. It does not implement a separate tiling tree or its own resize/drag system.

For insertion, the plugin inspects Dwindle's current leaf nodes and their live boxes. Candidate selection uses the greatest `max(width, height)`. Ties are ordered by recursively comparing top-left anchors inside the workspace area. Every subdivision uses `TL -> TR -> BL -> BR`, so horizontal displacement wins over downward displacement when those choices conflict. An application's configured integer priority maps the new window into the tied candidate range: lower values favor the top-left end, higher values favor the bottom-right end.

The selected leaf is split through Dwindle's own tree operations. WhatIsFocus supplies the split direction and focal point, then restores the user's `dwindle:use_active_for_splits` setting.

The plugin relies on internal Hyprland C++ classes. They are not a stable cross-version ABI. Build against the exact Hyprland version and a compatible compiler/toolchain.

</details>

## Install with hyprpm

Install it with:

```sh
hyprpm add https://github.com/SubOfTheDarkness/whatisfocus
hyprpm enable whatisfocus
hyprpm reload
hyprctl reload
```

`hyprpm` clones the source, runs the build commands from `hyprpm.toml`, and manages the resulting shared library in its own plugin cache. The final config reload makes sure the Lua config is parsed after the plugin has registered its own settings.

The manifest currently targets **Hyprland 0.57.2**. The CMake build checks that version exactly.

## Build

### Requirements

- Hyprland **0.57.2 development headers**, matching the running compositor.
- A C++26 compiler. Use the same compiler/toolchain as the Hyprland build where possible.
- CMake 3.30 or newer.
- `pkg-config` / `pkgconf`.
- Development headers for `pixman-1` and `libdrm`.

### Where dependencies come from

CMake discovers dependencies through `pkg-config`:

| pkg-config module | Provides |
|---|---|
| `hyprland=0.57.2` | Hyprland's exported include paths and compiler flags |
| `pixman-1` | Pixman headers such as `pixman.h` |
| `libdrm` | DRM headers such as `drm_fourcc.h` |

Hyprland's generated protocol headers (for example `color-management-v1.hpp`) must also be present in the installed Hyprland development-header tree. The `whatisfocus-header-check` target compiles the full header chain before the plugin target so missing development files are reported by the compiler early.

On Arch-based systems, install the matching Hyprland development files plus `cmake`, `pkgconf`, `pixman` and `libdrm`. If the Hyprland package does not ship its headers, build/install headers from the **same Hyprland tag/commit** (for example with the project's `make installheaders` target where applicable).

### Configure and compile

```sh
cmake -S . -B build \
  -DHYPRLAND_REQUIRED_VERSION=0.57.2 \
  -DWHATISFOCUS_CUSTOM_CLOSE=OFF
cmake --build build --parallel
```

Build options:

| CMake option | Default | Description |
|---|---:|---|
| `HYPRLAND_REQUIRED_VERSION` | `0.57.2` | Exact Hyprland version required by pkg-config. Change only when porting and testing against another release. |
| `WHATISFOCUS_CUSTOM_CLOSE` | `OFF` | Use the experimental custom close redistribution instead of native Dwindle removal. |

### Possible build problems

- **`hyprland` pkg-config module not found:** development metadata for the matching Hyprland build is missing, or `PKG_CONFIG_PATH` does not include its `.pc` file.
- **`pixman.h` not found:** install Pixman's development headers and check `pkg-config --cflags pixman-1`.
- **`drm_fourcc.h` not found:** install libdrm development headers and check `pkg-config --cflags libdrm`.
- **`color-management-v1.hpp` or another generated protocol header not found:** install generated Hyprland protocol headers matching the compositor build.
- **C++ API/ABI errors after a Hyprland update:** rebuild against the exact installed headers and review source changes; internal Dwindle classes can change between releases.

Useful checks:

```sh
pkg-config --modversion hyprland
pkg-config --cflags pixman-1
pkg-config --cflags libdrm
```

The build creates `build/whatisfocus.so`. It does not install the library to a system directory.

## Usage

### Load the plugin

For a manual build, load the shared library by its absolute path:

```sh
hyprctl plugin load /absolute/path/to/build/whatisfocus.so
```

With hyprpm, use `hyprpm enable whatisfocus` and `hyprpm reload` instead.

**A manual build stays local.** The library remains at `build/whatisfocus.so` inside the repository; the build does not copy it anywhere. Copy it to any location you prefer if you want to load it from elsewhere. The hyprpm-managed copy is stored and updated by hyprpm.

After manually loading the plugin for the first time, reload the Hyprland config so its plugin settings are parsed now that the plugin has registered them:

```sh
hyprctl reload
```

### Select the layout

Set `whatisfocus` as the global layout in a Lua-based Hyprland config:

```lua
hl.config({
    general = {
        layout = "whatisfocus",
    },
})
```

The built-in `dwindle` remains registered and available. You can also assign `whatisfocus` only to selected workspaces using your normal workspace-layout configuration.

### Configure application priorities

Priorities are read from a plugin-owned Hyprland config value; application IDs and priority numbers are no longer hardcoded in the source.

Add this to your Lua config:

```lua
hl.config({
    plugin = {
        whatisfocus = {
            app_priorities = "firefox=100, chromium=100",
        },
    },
})
```

The option accepts a comma- or semicolon-separated list of `app_id=integer` entries. You can use any integer values; their relative order determines the preference. Invalid entries are ignored, and if an app ID appears more than once, the last entry wins.

- **Lower values** favor candidates nearer the top-left.
- **Higher values** favor candidates nearer the bottom-right.
- **Equal values** produce the same spatial preference.
- Applications not listed use priority `0`.

Matching is case-insensitive and checks the window's current app ID first, then its initial app ID. Use the app IDs reported by Hyprland for your applications. Reload the config after changing the value.

### Force a full arrangement

The `arrange` layout message deliberately rebuilds the current workspace using its current spatial order and the same insertion rules. This resets manual sizes and positions on that workspace, so it only runs when explicitly requested.

Example Lua binding:

```lua
hl.bind("SUPER + SHIFT + G", hl.dsp.layout("arrange"))
```

### Close behavior

Native Dwindle removal is enabled by default and is generally the more balanced option.

The alternative `WHATISFOCUS_CUSTOM_CLOSE=ON` enables an experimental donor-selection mechanism. It is **not recursive** and can produce uneven results in more complicated layouts. It is kept for comparison and experimentation; native Dwindle removal (`OFF`) is recommended.

## AI-assisted development

WhatIsFocus is a human-directed, AI-assisted project.

The concept, design goals, behavior specification, and architectural decisions were defined by the project author. The implementation, including the C++ plugin, build system, and documentation, was developed primarily with the assistance of OpenAI ChatGPT.
