#include "story_guide.h"

#include <algorithm>

#include "hud_canvas.h"

namespace dw3app {

namespace {

using namespace hud;

constexpr uint32_t kGuideBox = rgba(16, 24, 48, 200);
constexpr uint32_t kGuideLabel = rgba(255, 210, 80);
constexpr std::string_view kLabel = "NEXT ";
constexpr int kMinColumns = 12;

}  // namespace

std::string_view story_hint(const std::function<uint32_t(uint32_t)>& read32) {
    const auto flag = [&](int n) {
        const uint32_t addr = kStoryFlags + static_cast<uint32_t>(n / 8);
        return ((read32(addr & ~3u) >> ((addr & 3u) * 8 + static_cast<uint32_t>(n % 8))) & 1u) != 0;
    };
    switch (read32(kStoryChapter)) {
        case 2: return "Get your partner Digimon at the counter in the Main Lobby.";
        case 4:
            if (flag(kFlagFoughtTyranno)) return "Go back to Seiryu City and challenge the Seiryu Leader.";
            if (flag(kFlagMetLeader)) return "Beat MasterTyranno in Tyranno Valley, northeast of Seiryu City.";
            if (flag(kFlagToldOfRuins)) return "Find the Seiryu Leader in the Protocol Ruins, northwest of Seiryu City.";
            return "Go east to Seiryu City and talk to Repeating Tom in Seiryu Tower.";
        default: return {};
    }
}

std::vector<std::string> wrap_words(std::string_view text, int columns) {
    std::vector<std::string> lines;
    const std::size_t room = static_cast<std::size_t>(std::max(1, columns));
    while (!text.empty()) {
        const std::size_t end = std::min(text.find(' '), text.size());
        const std::string_view word = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        if (word.empty()) continue;
        if (lines.empty() || lines.back().size() + 1 + word.size() > room) lines.emplace_back(word);
        else lines.back().append(" ").append(word);
    }
    return lines;
}

const OsdImage* StoryGuide::frame(std::string_view hint, int max_width, int scale) {
    if (hint.empty() || scale < 1) return nullptr;
    const int glyph = kOsdGlyph * scale, pad = 4 * scale, line = glyph + 3 * scale;
    const int label = static_cast<int>(kLabel.size()) * glyph;
    const int columns = (max_width - 2 * pad - label) / glyph;
    if (columns < kMinColumns) return nullptr;
    if (hint == drawn_ && max_width == drawn_width_ && scale == drawn_scale_) return &image_;
    drawn_ = hint;
    drawn_width_ = max_width;
    drawn_scale_ = scale;

    const std::vector<std::string> lines = wrap_words(hint, columns);
    std::size_t longest = 0;
    for (const std::string& l : lines) longest = std::max(longest, l.size());
    image_.w = std::min(max_width, 2 * pad + label + static_cast<int>(longest) * glyph);
    image_.h = 2 * pad + static_cast<int>(lines.size()) * line - 3 * scale;
    image_.rgba.assign(static_cast<std::size_t>(image_.w) * static_cast<std::size_t>(image_.h), 0u);
    Canvas c(image_);
    c.rounded(0, 0, image_.w, image_.h, static_cast<float>(pad), kGuideBox);
    c.text(std::string(kLabel), pad, pad, scale, kGuideLabel);
    for (std::size_t i = 0; i < lines.size(); ++i) c.text(lines[i], pad + label, pad + static_cast<int>(i) * line, scale, kName);
    ++serial_;
    return &image_;
}

}  // namespace dw3app
