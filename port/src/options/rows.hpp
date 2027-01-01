#pragma once

#include <functional>
#include <span>
#include <string>
#include <vector>

#include "platform/config.hpp"
#include "platform/window.hpp"

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

namespace options {

// iOS has no window to size, no mouse and no DualSense speaker: there the page leaves those rows out and is
// called APP SETTINGS.
#if defined(__SWITCH__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
inline constexpr bool kAppPage = true;
#else
inline constexpr bool kAppPage = false;
#endif
#ifdef __SWITCH__
inline constexpr const char *kPageTitle = "SWITCH SETTINGS";
#else
inline constexpr const char *kPageTitle = kAppPage ? "APP SETTINGS" : "PC SETTINGS";
#endif

inline constexpr const char *kFnfTitle = "FNF SETTINGS";

struct Row {
    std::string                                key;
    std::string                                label;
    std::string                                help;
    std::function<std::string(const Config &)> value;
    std::function<void(Config &, int)>         step;
    std::string                                action;
    bool                                       pad = false; /**< Selects the action's controller binding. */
    int                                        lane = -1;   /**< FNF lane, or kFnfReset, the row binds instead of a game action. */
};

struct Page {
    const char      *name;
    std::vector<Row> rows;
};

std::span<const Page> Pages();
/**
 * Returns the FNF SETTINGS pages, which are apart from the PC page's.
 */
std::span<const Page> FnfPages();
/**
 * Binds a key, mouse button or, with pad, a controller button to an FNF lane or kFnfReset. A lane left without any
 * takes the old ones; the reset button is left unbound instead.
 */
bool SetLaneBinding(Config &config, int lane, bool pad, std::string_view source);
/**
 * Restores the default keys or controller buttons of an FNF lane or kFnfReset, and of any other that one of them was
 * given to.
 */
void                  ResetLaneBinding(Config &config, int lane, bool pad);
bool                  StepRow(const Row &row, Config &config, int direction);
bool                  SetBinding(Config &config, std::string_view action, std::string_view key);
void                  ResetBinding(Config &config, std::string_view action);
/**
 * Binds a controller button to an action and swaps conflicting pad-button bindings.
 */
bool SetPadBinding(Config &config, std::string_view action, std::string_view button);
/**
 * Restores an action's default controller buttons and swaps conflicting pad-button bindings.
 */
void ResetPadBinding(Config &config, std::string_view action);
/**
 * Names a physical controller button using the configured glyph style.
 */
std::string                  PadButtonName(std::string_view button, const Config &config);
std::vector<DisplayModeSize> ResolutionList(std::span<const DisplayModeSize> modes, int width, int height);
void                         ListResolutions();
// Names for the PC page's prompts, including keyboard rebinding and forced controller families.
std::string ButtonName(std::string_view action, const Config &config);

} // namespace options
