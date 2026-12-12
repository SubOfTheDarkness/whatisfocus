// Compile-only verification of the full Hyprland 0.57.2 header dependency chain used by WhatIsFocus. This file is built as an object target before the plugin itself; errors are emitted directly by the compiler.

#include <drm_fourcc.h>
#include <pixman.h>
#include <color-management-v1.hpp>

#if __has_include(<hyprland/src/plugins/PluginAPI.hpp>)
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/layout/target/Target.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>
#include <hyprland/src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#elif __has_include(<src/plugins/PluginAPI.hpp>)
#include <src/plugins/PluginAPI.hpp>
#include <src/layout/algorithm/Algorithm.hpp>
#include <src/layout/space/Space.hpp>
#include <src/layout/target/Target.hpp>
#include <src/config/ConfigValue.hpp>
#include <src/config/values/types/StringValue.hpp>
#include <src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#else
#error "Hyprland PluginAPI headers are not available in the pkg-config include paths"
#endif

#if __has_include(<hyprland/src/desktop/view/window/Window.hpp>)
#include <hyprland/src/desktop/view/window/Window.hpp>
#elif __has_include(<src/desktop/view/window/Window.hpp>)
#include <src/desktop/view/window/Window.hpp>
#elif __has_include(<hyprland/src/desktop/view/Window.hpp>)
#include <hyprland/src/desktop/view/Window.hpp>
#elif __has_include(<src/desktop/view/Window.hpp>)
#include <src/desktop/view/Window.hpp>
#else
#error "Hyprland CWindow metadata headers are not available"
#endif

int whatisfocus_header_check_translation_unit = 0;
