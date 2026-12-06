#pragma once
#include "diagnose.h"
#include <string_view>

namespace editor {
// Spice prints one option per line, with any lower-priority alternatives
// beneath the winning value. Conflict messages identify the winning source.
class SpiceLaunchOptions {
  public:
    void read(std::string_view line, DiagnosticFacts& facts);

  private:
    bool in_arguments = false;
};
} // namespace editor
