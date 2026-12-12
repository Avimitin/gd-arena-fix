#pragma once
#include <windows.h>
#include <array>
#include <string>
#include <string_view>

namespace gd::navigation {
enum Key : unsigned {
    Left = 1,
    Right = 2,
    Accept = 4,
    Back = 8,
    Up = 16,
    Down = 32,
    PreviousTab = 64,
    NextTab = 128,
    ExitChord = 256,
    VolumeKey = 1024,
    Restart = 2048,
    EndSong = 4096
};
struct BindingSpec {
    Key action;
    const wchar_t* name;
    const wchar_t* fallback;
};
inline constexpr BindingSpec bindings[]{
    {Left, L"KeyLeft", L"Left"},     {Right, L"KeyRight", L"Right"},      {Up, L"KeyUp", L"Up"},
    {Down, L"KeyDown", L"Down"},     {Accept, L"KeyAccept", L"Enter"},    {Back, L"KeyBack", L"Backspace"},
    {VolumeKey, L"KeyVolume", L"V"}, {ExitChord, L"PremiumExit", L"S+H"}, {Restart, L"KeyRestart", L"R+T"},
    {EndSong, L"KeyEndSong", L"J+K"}};
struct KeyName {
    int code;
    const wchar_t* name;
};
inline constexpr KeyName named_keys[]{{VK_LEFT, L"Left"},     {VK_RIGHT, L"Right"},   {VK_UP, L"Up"},
                                      {VK_DOWN, L"Down"},     {VK_RETURN, L"Enter"},  {VK_BACK, L"Backspace"},
                                      {VK_SHIFT, L"Shift"},   {VK_SPACE, L"Space"},   {VK_HOME, L"Home"},
                                      {VK_END, L"End"},       {VK_PRIOR, L"PageUp"},  {VK_NEXT, L"PageDown"},
                                      {VK_INSERT, L"Insert"}, {VK_DELETE, L"Delete"}, {VK_TAB, L"Tab"}};
inline std::wstring key_name(int code) {
    if (code >= VK_F1 && code <= VK_F12)
        return L"F" + std::to_wstring(code - VK_F1 + 1);
    for (auto [vk, name] : named_keys)
        if (code == vk)
            return name;
    return std::wstring(1, static_cast<wchar_t>(code));
}
inline int key_code(std::wstring_view token) {
    if (token.size() == 1) {
        auto c = token.front();
        if (c >= L'a' && c <= L'z')
            return c - L'a' + 'A';
        if ((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9'))
            return c;
    }
    std::wstring name(token);
    for (auto [code, label] : named_keys)
        if (!_wcsicmp(label, name.c_str()))
            return code;
    for (int i = VK_F1; i <= VK_F12; i++)
        if (!_wcsicmp(key_name(i).c_str(), name.c_str()))
            return i;
    return 0;
}
struct Binding {
    int first = 0, second = 0;
    bool conflicts(Binding other) const {
        if (!first || !other.first)
            return false;
        if (second && other.second)
            return (first == other.first && second == other.second) || (first == other.second && second == other.first);
        return first == other.first || first == other.second || second == other.first;
    }
    std::wstring label() const {
        if (!first)
            return L"Off";
        return second ? key_name(first) + L"+" + key_name(second) : key_name(first);
    }
};
inline Binding parse_binding(std::wstring_view value) {
    auto sep = value.find(L'+');
    int first = key_code(value.substr(0, sep));
    if (!first || sep == value.npos)
        return {first};
    int second = key_code(value.substr(sep + 1));
    return second && second != first ? Binding{first, second} : Binding{};
}
struct KeyMap {
    std::array<Binding, std::size(bindings)> values{};
    Binding operator[](Key key) const {
        for (size_t i = 0; i < values.size(); i++)
            if (bindings[i].action == key)
                return values[i];
        return {};
    }
    template <class F> unsigned sample(F down) const {
        unsigned result = 0;
        for (size_t i = 0; i < values.size(); i++) {
            auto [a, b] = values[i];
            if (a && down(a) && (!b || down(b)))
                result |= bindings[i].action;
        }
        return result;
    }
};
} // namespace gd::navigation
