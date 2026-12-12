#include <algorithm>
#include <cmath>
#include <cctype>
#include <charconv>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>
#include <unordered_map>

#if __has_include(<hyprland/src/plugins/PluginAPI.hpp>)
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/layout/algorithm/Algorithm.hpp>
#include <hyprland/src/layout/space/Space.hpp>
#include <hyprland/src/layout/target/Target.hpp>
#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/values/types/StringValue.hpp>
#include <hyprland/src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#define WHATISFOCUS_HYPRLAND_INCLUDE_ROOT 1
#elif __has_include(<src/plugins/PluginAPI.hpp>)
#include <src/plugins/PluginAPI.hpp>
#include <src/layout/algorithm/Algorithm.hpp>
#include <src/layout/space/Space.hpp>
#include <src/layout/target/Target.hpp>
#include <src/config/ConfigValue.hpp>
#include <src/config/values/types/StringValue.hpp>
#include <src/layout/algorithm/tiled/dwindle/DwindleAlgorithm.hpp>
#define WHATISFOCUS_HYPRLAND_INCLUDE_ROOT 2
#else
#error "Hyprland headers not found. Install headers matching the running Hyprland build."
#endif

#if __has_include(<hyprland/src/desktop/view/window/Window.hpp>)
#include <hyprland/src/desktop/view/window/Window.hpp>
#define WHATISFOCUS_WINDOW_METADATA_API 1
#elif __has_include(<src/desktop/view/window/Window.hpp>)
#include <src/desktop/view/window/Window.hpp>
#define WHATISFOCUS_WINDOW_METADATA_API 1
#elif __has_include(<hyprland/src/desktop/view/Window.hpp>)
#include <hyprland/src/desktop/view/Window.hpp>
#define WHATISFOCUS_LEGACY_WINDOW_CLASS_API 1
#elif __has_include(<src/desktop/view/Window.hpp>)
#include <src/desktop/view/Window.hpp>
#define WHATISFOCUS_LEGACY_WINDOW_CLASS_API 1
#else
#error "Hyprland CWindow headers not found."
#endif

#ifndef WHATISFOCUS_CUSTOM_CLOSE
#define WHATISFOCUS_CUSTOM_CLOSE 0
#endif

namespace {

using Layout::ITarget;
using Layout::CSpace;
using Layout::Tiled::CDwindleAlgorithm;
using Layout::Tiled::SDwindleNodeData;

constexpr std::string_view LAYOUT_NAME = "whatisfocus";
constexpr std::string_view APP_PRIORITY_CONFIG = "plugin:whatisfocus:app-priorities";
constexpr int DEFAULT_APP_PRIORITY = 0;

// The config value is registered in PLUGIN_INIT and remains owned by Hyprland
// for the lifetime of the plugin. CStringValue::value() reflects the current
// parsed config, so priorities can be changed with a config reload.
SP<Config::Values::CStringValue> g_appPriorityConfig;

using TAppPriorities = std::unordered_map<std::string, int>;

std::string lower(std::string value);

std::string trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos)
        return {};

    const auto last = value.find_last_not_of(" \t\r\n");
    return std::string{value.substr(first, last - first + 1)};
}

TAppPriorities readAppPriorities() {
    TAppPriorities result;
    if (!g_appPriorityConfig)
        return result;

    const std::string raw = g_appPriorityConfig->value();
    std::size_t offset = 0;

    while (offset < raw.size()) {
        const auto separator = raw.find_first_of(",;", offset);
        const auto end = separator == std::string::npos ? raw.size() : separator;
        const auto entry = trim(std::string_view{raw}.substr(offset, end - offset));
        offset = separator == std::string::npos ? raw.size() : separator + 1;

        if (entry.empty())
            continue;

        const auto equals = entry.find('=');
        if (equals == std::string::npos)
            continue;

        const auto appID = lower(trim(std::string_view{entry}.substr(0, equals)));
        const auto priorityText = trim(std::string_view{entry}.substr(equals + 1));
        if (appID.empty() || priorityText.empty())
            continue;

        int priority = 0;
        const auto* begin = priorityText.data();
        const auto* endPtr = begin + priorityText.size();
        const auto [parsedEnd, error] = std::from_chars(begin, endPtr, priority);
        if (error != std::errc{} || parsedEnd != endPtr)
            continue;

        result.insert_or_assign(appID, priority);
    }

    return result;
}

enum class EQuadrant {
    TOP_LEFT,
    TOP_RIGHT,
    BOTTOM_RIGHT,
    BOTTOM_LEFT,
};

struct SCellCandidate {
    SP<SDwindleNodeData> node;
    CBox box;
};

struct SArrangeEntry {
    SP<ITarget> target;
    CBox box;
};

std::string lower(std::string value) {
    std::ranges::transform(value, value.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return value;
}

int appPriority(const SP<ITarget>& target, const TAppPriorities& priorities) {
    if (!target)
        return DEFAULT_APP_PRIORITY;

    const auto window = target->window();
    if (!window)
        return DEFAULT_APP_PRIORITY;

    std::string current;
    std::string initial;
#if defined(WHATISFOCUS_WINDOW_METADATA_API)
    current = lower(window->metadata().appID());
    initial = lower(window->metadata().initialAppID());
#elif defined(WHATISFOCUS_LEGACY_WINDOW_CLASS_API)
    current = lower(window->m_class);
    initial = lower(window->m_initialClass);
#endif

    if (const auto it = priorities.find(current); it != priorities.end())
        return it->second;
    if (const auto it = priorities.find(initial); it != priorities.end())
        return it->second;

    return DEFAULT_APP_PRIORITY;
}

EQuadrant quadrantAt(const Vector2D& point, const CBox& root) {
    const auto middleX = root.x + root.w / 2.0;
    const auto middleY = root.y + root.h / 2.0;

    const bool right  = point.x >= middleX;
    const bool bottom = point.y >= middleY;

    if (!right && !bottom)
        return EQuadrant::TOP_LEFT;
    if (right && !bottom)
        return EQuadrant::TOP_RIGHT;
    if (right && bottom)
        return EQuadrant::BOTTOM_RIGHT;
    return EQuadrant::BOTTOM_LEFT;
}

int quadrantRank(EQuadrant quadrant) {
    // Top-left proximity, with horizontal precedence at each subdivision:
    // right (TR) is considered before below (BL).
    switch (quadrant) {
        case EQuadrant::TOP_LEFT:     return 0;
        case EQuadrant::TOP_RIGHT:    return 1;
        case EQuadrant::BOTTOM_LEFT:  return 2;
        case EQuadrant::BOTTOM_RIGHT: return 3;
    }

    return 0;
}

// Recursive spatial comparison of top-left anchors. At every subdivision,
// cells are visited TL -> TR -> BL -> BR: closer to the top-left comes first,
// and horizontal displacement wins a tie against vertical displacement.
// This uses current Dwindle boxes, never stored slots or window history.
bool spatialBefore(const CBox& a, const CBox& b, const CBox& root) {
    double x0 = root.x;
    double y0 = root.y;
    double width = root.w;
    double height = root.h;

    for (int depth = 0; depth < 32; ++depth) {
        const double midX = x0 + width / 2.0;
        const double midY = y0 + height / 2.0;

        const Vector2D anchorA{a.x, a.y};
        const Vector2D anchorB{b.x, b.y};
        const auto qa = quadrantAt(anchorA, CBox{x0, y0, width, height});
        const auto qb = quadrantAt(anchorB, CBox{x0, y0, width, height});

        if (qa != qb)
            return quadrantRank(qa) < quadrantRank(qb);

        switch (qa) {
            case EQuadrant::TOP_LEFT:
                width /= 2.0;
                height /= 2.0;
                break;
            case EQuadrant::TOP_RIGHT:
                x0 = midX;
                width /= 2.0;
                height /= 2.0;
                break;
            case EQuadrant::BOTTOM_RIGHT:
                x0 = midX;
                y0 = midY;
                width /= 2.0;
                height /= 2.0;
                break;
            case EQuadrant::BOTTOM_LEFT:
                y0 = midY;
                width /= 2.0;
                height /= 2.0;
                break;
        }
    }

    // Deterministic fallback: horizontal position wins first.
    if (a.x != b.x)
        return a.x < b.x;
    if (a.y != b.y)
        return a.y < b.y;
    if (a.h != b.h)
        return a.h > b.h;
    return a.w > b.w;
}

#if WHATISFOCUS_CUSTOM_CLOSE
bool targetStillBelongsToSpace(const SP<CSpace>& space, const SP<ITarget>& target) {
    if (!space || !target)
        return false;

    for (const auto& weakTarget : space->targets()) {
        if (weakTarget.lock() == target)
            return true;
    }

    // CSpace::remove() erases the target from this list before invoking
    // ITiledAlgorithm::removeTarget(). A missing target therefore denotes
    // a real removal, while floating toggles / tree moves keep it listed.
    return false;
}

void collectLeafNodes(const SP<SDwindleNodeData>& node, std::vector<SP<SDwindleNodeData>>& out) {
    if (!node || !node->valid)
        return;

    if (!node->isNode) {
        if (node->pTarget.lock())
            out.push_back(node);
        return;
    }

    collectLeafNodes(node->children[0].lock(), out);
    collectLeafNodes(node->children[1].lock(), out);
}
#endif // WHATISFOCUS_CUSTOM_CLOSE

int priorityIndex(int priority, std::size_t count, const TAppPriorities& priorities) {
    if (count <= 1)
        return 0;

    // Unconfigured apps have priority 0, which is part of the range too.
    int minPriority = DEFAULT_APP_PRIORITY;
    int maxPriority = DEFAULT_APP_PRIORITY;
    for (const auto& [_, value] : priorities) {
        minPriority = std::min(minPriority, value);
        maxPriority = std::max(maxPriority, value);
    }

    if (minPriority == maxPriority)
        return 0;

    const auto valueRange = static_cast<long long>(maxPriority) - static_cast<long long>(minPriority);
    const auto valueOffset = static_cast<long long>(priority) - static_cast<long long>(minPriority);
    const double normalized = std::clamp(static_cast<double>(valueOffset) / static_cast<double>(valueRange), 0.0, 1.0);
    return static_cast<int>(std::lround(normalized * static_cast<double>(count - 1)));
}

} // namespace

class CWhatIsFocusDwindle final : public CDwindleAlgorithm {
  public:
    void newTarget(SP<ITarget> target) override {
        if (!target) {
            CDwindleAlgorithm::newTarget(std::move(target));
            return;
        }

        const auto space = currentSpace();
        if (!space) {
            CDwindleAlgorithm::newTarget(std::move(target));
            return;
        }

        const auto root = space->workArea();
        std::vector<SCellCandidate> candidates;
        double longestSide = -1.0;

        for (const auto& weakTarget : space->targets()) {
            const auto existing = weakTarget.lock();
            if (!existing || existing == target || existing->floating())
                continue;

            const auto window = existing->window();
            if (!window)
                continue;

            const auto node = getNodeFromWindow(window);
            if (!node || !node->valid || node->isNode || node->pTarget.lock() != existing)
                continue;

            const double candidateLength = std::max(node->box.w, node->box.h);
            const double tolerance = std::max({std::abs(candidateLength), std::abs(longestSide), 1.0}) * 1e-7;

            if (candidateLength > longestSide + tolerance) {
                longestSide = candidateLength;
                candidates.clear();
                candidates.push_back({node, node->box});
            } else if (std::abs(candidateLength - longestSide) <= tolerance) {
                candidates.push_back({node, node->box});
            }
        }

        if (candidates.empty()) {
            CDwindleAlgorithm::newTarget(std::move(target));
            return;
        }

        std::stable_sort(candidates.begin(), candidates.end(), [&](const auto& a, const auto& b) {
            return spatialBefore(a.box, b.box, root);
        });

        const auto priorities = readAppPriorities();
        const auto priority = appPriority(target, priorities);
        const auto selectedIndex = static_cast<std::size_t>(priorityIndex(priority, candidates.size(), priorities));
        const auto selected = candidates.at(selectedIndex);

        // New windows always take the first half: left for a vertical split,
        // top for a horizontal split. The selected tile's screen position is
        // irrelevant. Squares are split left/right.
        const bool splitLeftRight = selected.box.w >= selected.box.h; // square -> left/right
        const std::string direction = splitLeftRight ? "left" : "up";

        // On an active workspace Dwindle normally prioritizes the mouse hit-test
        // unless use_active_for_splits is true. Temporarily enable that branch so
        // the native movedTarget() path honors our focal point, then restore the
        // user's setting immediately. No persistent config change is made.
        CDwindleAlgorithm::layoutMsg(std::string{"preselect "} + direction);
        const Vector2D focalPoint{selected.box.x + selected.box.w / 2.0, selected.box.y + selected.box.h / 2.0};
        static CConfigValue<Config::BOOL> useActiveForSplits{"dwindle:use_active_for_splits"};
        struct CRestoreBool {
            Config::BOOL* value;
            Config::BOOL previous;
            explicit CRestoreBool(Config::BOOL* p) : value(p), previous(*p) { *value = true; }
            ~CRestoreBool() { *value = previous; }
        };
        {
            CRestoreBool restoreUseActive{useActiveForSplits.ptr()};
            CDwindleAlgorithm::movedTarget(target, focalPoint);
        }
        CDwindleAlgorithm::layoutMsg("preselect reset");

        // Override only this newly-created split's ratio and axis. All future
        // resize / move / recalculation behavior remains Dwindle's own code.
        const auto insertedNode = getNodeFromWindow(target->window());
        if (insertedNode && insertedNode->valid) {
            if (const auto parent = insertedNode->pParent.lock()) {
                parent->splitRatio = 1.0F;
                parent->recalcSizePosRecursive(false, splitLeftRight, !splitLeftRight);
            }
        }
    }

    void removeTarget(SP<ITarget> target) override {
#if !WHATISFOCUS_CUSTOM_CLOSE
        // Comparison mode: use Hyprland's unmodified Dwindle removal path.
        CDwindleAlgorithm::removeTarget(std::move(target));
        return;
#else
        if (!target) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        const auto space = currentSpace();
        if (!space || targetStillBelongsToSpace(space, target)) {
            // Floating-mode changes, manual tree moves, and layout switches
            // use removeTarget too. Preserve native Dwindle semantics there.
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        const auto window = target->window();
        const auto closingNode = window ? getNodeFromWindow(window) : nullptr;
        if (!closingNode || !closingNode->valid || closingNode->isNode) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        const auto parent = closingNode->pParent.lock();
        if (!parent) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        const auto firstChild = parent->children[0].lock();
        const auto sibling = firstChild == closingNode ? parent->children[1].lock() : firstChild;
        if (!sibling || !sibling->valid) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        // Dwindle's native removal collapses the removed leaf's parent and
        // promotes its sibling. By swapping the target bindings first, the
        // selected donor window takes the closing window's leaf, while the
        // donor's old sibling branch expands into the donor's former region.
        std::vector<SP<SDwindleNodeData>> donorLeaves;
        collectLeafNodes(sibling, donorLeaves);
        if (donorLeaves.empty()) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        const auto root = space->workArea();
        // Prefer the bottom-right-most donor. This is the reverse of the
        // top-left-first ordering used when choosing insertion candidates.
        std::stable_sort(donorLeaves.begin(), donorLeaves.end(), [&](const auto& a, const auto& b) {
            return spatialBefore(b->box, a->box, root);
        });

        const auto donor = donorLeaves.front();
        if (!donor || donor == closingNode || !donor->valid || donor->pTarget.expired()) {
            CDwindleAlgorithm::removeTarget(std::move(target));
            return;
        }

        std::swap(closingNode->pTarget, donor->pTarget);
        CDwindleAlgorithm::removeTarget(std::move(target));
#endif // WHATISFOCUS_CUSTOM_CLOSE
    }

    Config::ErrorResult layoutMsg(const std::string_view& message) override {
        if (message == "arrange") {
            arrangeCurrentSpace();
            return {};
        }

        return CDwindleAlgorithm::layoutMsg(message);
    }

  private:
    SP<CSpace> currentSpace() const {
        const auto parent = m_parent.lock();
        return parent ? parent->space() : nullptr;
    }

    void arrangeCurrentSpace() {
        const auto space = currentSpace();
        if (!space)
            return;

        std::vector<SArrangeEntry> entries;
        for (const auto& weakTarget : space->targets()) {
            const auto target = weakTarget.lock();
            if (!target || target->floating() || !target->window())
                continue;

            const auto node = getNodeFromWindow(target->window());
            if (!node || !node->valid || node->isNode || node->pTarget.lock() != target)
                continue;

            entries.push_back({target, node->box});
        }

        if (entries.size() < 2)
            return;

        const auto root = space->workArea();
        std::stable_sort(entries.begin(), entries.end(), [&](const auto& a, const auto& b) {
            return spatialBefore(a.box, b.box, root);
        });

        // Use the base implementation explicitly: arrange is a deliberate full
        // rebuild, not a series of close events and therefore not cyclic shifts.
        for (const auto& entry : entries)
            CDwindleAlgorithm::removeTarget(entry.target);

        for (const auto& entry : entries)
            newTarget(entry.target);
    }
};

APICALL EXPORT std::string PLUGIN_API_VERSION() {
    return HYPRLAND_API_VERSION;
}

APICALL EXPORT PLUGIN_DESCRIPTION_INFO PLUGIN_INIT(HANDLE handle) {
    g_appPriorityConfig = makeShared<Config::Values::CStringValue>(
        APP_PRIORITY_CONFIG.data(),
        "Comma-separated application priorities in app_id=integer format",
        Config::STRING{});

    if (!HyprlandAPI::addConfigValueV2(handle, g_appPriorityConfig)) {
        g_appPriorityConfig.reset();
        return {
            .name = "WhatIsFocus",
            .description = "Failed to register plugin:whatisfocus:app-priorities",
            .author = "WhatIsFocus",
            .version = "0.3.0",
        };
    }

    const bool registered = HyprlandAPI::addTiledAlgo(
        handle,
        std::string{LAYOUT_NAME},
        &typeid(CWhatIsFocusDwindle),
        [] { return makeUnique<CWhatIsFocusDwindle>(); });

#if WHATISFOCUS_CUSTOM_CLOSE
    constexpr const char* description = "Dwindle with deterministic split selection and bottom-right close redistribution";
#else
    constexpr const char* description = "Dwindle with deterministic split selection and native Dwindle close behavior";
#endif
    return {
        .name = "WhatIsFocus",
        .description = registered ? description : "Failed to register whatisfocus tiled algorithm",
        .author = "WhatIsFocus",
        .version = "0.3.0",
    };
}

APICALL EXPORT void PLUGIN_EXIT() {
    g_appPriorityConfig.reset();
}
