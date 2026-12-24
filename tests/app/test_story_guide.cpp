// The story guide: the next step chosen from the chapter word and the step flags of a fake RAM, nothing shown where
// the progress is not covered, and the box wrapped to the width it gets.

#include <gtest/gtest.h>

#include <map>

#include "present/story_guide.h"

using dw3app::StoryGuide;
using dw3app::story_hint;

namespace {

struct Story {
    std::map<uint32_t, uint8_t> bytes;
    explicit Story(uint8_t chapter) { bytes[dw3app::kStoryChapter] = chapter; }
    Story& flag(int n) {
        bytes[dw3app::kStoryFlags + static_cast<uint32_t>(n / 8)] |= static_cast<uint8_t>(1u << (n % 8));
        return *this;
    }
    std::string hint() const {
        return std::string(story_hint([&](uint32_t a) {
            EXPECT_EQ(a % 4, 0u);
            uint32_t v = 0;
            for (uint32_t k = 0; k < 4; ++k)
                if (auto it = bytes.find(a + k); it != bytes.end()) v |= static_cast<uint32_t>(it->second) << (8 * k);
            return v;
        }));
    }
};

bool mentions(const std::string& hint, const char* words) { return hint.find(words) != std::string::npos; }

}  // namespace

TEST(StoryGuide, FollowsTheStepsToTheFirstLeader) {
    EXPECT_TRUE(mentions(Story(2).hint(), "Main Lobby"));
    Story s(4);
    EXPECT_TRUE(mentions(s.hint(), "Repeating Tom"));
    s.flag(dw3app::kFlagToldOfRuins);
    EXPECT_EQ(s.bytes[0x8004AB60], 0x80);  // where the game was seen to set it
    EXPECT_TRUE(mentions(s.hint(), "Protocol Ruins"));
    s.flag(dw3app::kFlagMetLeader);
    EXPECT_EQ(s.bytes[0x8004AB61], 0x01);
    EXPECT_TRUE(mentions(s.hint(), "Tyranno Valley"));
    s.flag(dw3app::kFlagFoughtTyranno);
    EXPECT_EQ(s.bytes[0x8004AB61], 0x03);
    EXPECT_TRUE(mentions(s.hint(), "challenge the Seiryu Leader"));
}

TEST(StoryGuide, SaysNothingWhereItDoesNotKnow) {
    // The title screen, the scenes that run by themselves, and everything after the first leader.
    for (int chapter = 0; chapter < 256; ++chapter) {
        if (chapter == 2 || chapter == 4) continue;
        Story s(static_cast<uint8_t>(chapter));
        s.flag(dw3app::kFlagToldOfRuins).flag(dw3app::kFlagMetLeader).flag(dw3app::kFlagFoughtTyranno);
        EXPECT_EQ(s.hint(), "") << "chapter " << chapter;
    }
}

TEST(StoryGuide, WrapsAtSpaces) {
    EXPECT_EQ(dw3app::wrap_words("go east to the city", 8), (std::vector<std::string>{"go east", "to the", "city"}));
    EXPECT_EQ(dw3app::wrap_words("a Seiryu", 4), (std::vector<std::string>{"a", "Seiryu"}));
    EXPECT_TRUE(dw3app::wrap_words("", 8).empty());
}

TEST(StoryGuide, DrawsABoxAndRedrawsOnlyOnChange) {
    StoryGuide guide;
    EXPECT_EQ(guide.frame("", 600, 2), nullptr);
    EXPECT_EQ(guide.frame("Go east.", 100, 2), nullptr);  // no room for readable lines
    const std::string hint = Story(4).hint();
    const dw3app::OsdImage* image = guide.frame(hint, 600, 2);
    ASSERT_NE(image, nullptr);
    EXPECT_LE(image->w, 600);
    const int narrow = image->h;
    const uint64_t serial = guide.serial();
    guide.frame(hint, 600, 2);
    EXPECT_EQ(guide.serial(), serial);
    EXPECT_LT(guide.frame(hint, 2000, 2)->h, narrow);
    EXPECT_NE(guide.serial(), serial);
}
