#pragma once
#include "model.h"

namespace editor {
using DiagnosticFacts = std::map<std::wstring, std::wstring>;
DiagnosticFacts diagnose(const Path& ini, const Path& selected_spice_log);
} // namespace editor
