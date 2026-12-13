#pragma once
#include "model.h"

namespace editor {
struct DisplayIssue {
    std::wstring kind, role, device, requested, suggested, desktop;
    bool operator==(const DisplayIssue&) const = default;
};
struct DisplayCheck {
    std::vector<DisplayIssue> issues;
    std::map<std::wstring, std::wstring> changes;
    bool blocked = false;
    bool fixable = true;
    bool operator==(const DisplayCheck&) const = default;
};
std::vector<Monitor> probe_displays();
// Called after model validation, with the same inventory used for conflicts.
DisplayCheck check_displays(const Model& model, const std::vector<Monitor>& displays);
} // namespace editor
