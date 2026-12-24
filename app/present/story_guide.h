// The story guide (gameplay.story_guide): a line in the field that says where the story goes next, from the start of
// the game through the first leader. It only reads the game's RAM, so saves and the story itself are untouched. Where
// the progress is not one of the known steps it shows nothing rather than a guess. No SDL dependency.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "osd.h"

namespace dw3app {

// RAM layout (USA). The chapter is one word that every main story event moves on; it is part of the memory card save
// and 0 until a game is loaded. Within a chapter the game's scripts set step flags, bit n of an array of bytes.
inline constexpr uint32_t kStoryChapter = 0x8004AB24;
inline constexpr uint32_t kStoryFlags = 0x8004AB5F;
inline constexpr int kFlagToldOfRuins = 0x0F;      // Repeating Tom has said where the Seiryu Leader is
inline constexpr int kFlagMetLeader = 0x10;        // the Leader has asked for a win against MasterTyranno
inline constexpr int kFlagFoughtTyranno = 0x11;    // set as the fight with MasterTyranno starts
// Word that is 1 while a scripted event, a dialogue or a map title runs in the field.
inline constexpr uint32_t kFieldEventBusy = 0x80099114;

// The next story step, read through `read32` (an aligned 32-bit read), or empty when there is none to show.
std::string_view story_hint(const std::function<uint32_t(uint32_t)>& read32);

// `text` broken at spaces into lines of at most `columns` characters (a longer word gets a line of its own).
std::vector<std::string> wrap_words(std::string_view text, int columns);

class StoryGuide {
public:
    // The box for `hint`, as wide as its text needs and at most `max_width` pixels, with `scale` font pixels per glyph
    // pixel; null when the hint is empty or there is no room. Redrawn only when something changed; `serial()` changes
    // whenever the pixels do.
    const OsdImage* frame(std::string_view hint, int max_width, int scale);
    uint64_t serial() const { return serial_; }

private:
    std::string drawn_;
    int drawn_width_ = -1, drawn_scale_ = 0;
    OsdImage image_;
    uint64_t serial_ = 0;
};

}  // namespace dw3app
