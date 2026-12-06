#pragma once
#include "inline_hook.h"

namespace gd {
enum class AutoplayMode { Off, BuiltIn, External };
AutoplayMode detect_autoplay(bool requested);
InlineBridge prepare_autoplay_feedback(AutoplayMode mode);
} // namespace gd
