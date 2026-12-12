#pragma once
#include "model.h"

namespace editor {
struct LaunchPlan {
    Path root;
    std::wstring command;
    std::wstring extra;
    std::wstring error, detail;
};
// Only accept a cabinet selector from WebView2. The native side owns both
// the executable path and the command shown in the preview.
LaunchPlan plan_game(const Model& model, const std::wstring& instrument);
bool game_running(const Path& root);
// The caller owns the returned process handle. Failure populates plan.error.
HANDLE start_game(LaunchPlan& plan);
} // namespace editor
