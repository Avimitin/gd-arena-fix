#pragma once
#include "note_diagnostics.h"
#include <span>
#include <unordered_map>

namespace gd::startup {
// A record contains the two outputs of the game's GGO_GRAY8_BITMAP calls.
// The offsets in the in-memory index are rebuilt, never read from disk.
struct Glyph {
    uint64_t font;
    uint32_t character, bytes;
    GLYPHMETRICS metrics;
};
struct GlyphKey {
    uint64_t font;
    uint32_t character;
    bool operator==(const GlyphKey&) const = default;
};
struct GlyphHash {
    size_t operator()(GlyphKey k) const {
        return k.font ^ (size_t(k.character) * 2654435761u);
    }
};
class Glyphs {
    std::vector<uint8_t> data;
    std::unordered_map<GlyphKey, size_t, GlyphHash> index;

  public:
    static constexpr size_t limit = 96 * 1024 * 1024;
    bool decode(std::vector<uint8_t> bytes);
    bool put(const Glyph& glyph, const void* pixels);
    bool get(GlyphKey key, GLYPHMETRICS& metrics, DWORD capacity, void* pixels, DWORD& result) const;
    std::span<const uint8_t> bytes() const {
        return data;
    }
};
void prefetch_fonts();
void configure_fonts(const target::Profile&, std::vector<DiagnosticHook>&, std::vector<InlineHook>&);
} // namespace gd::startup
