#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "dw3/digipool.h"
#include "dw3/disc_mod.h"
#include "dw3/forms_table.h"
#include "dw3/recomp.h"
#include "psxdisc/iso9660.h"
#include "game_disc.h"

using namespace dw3::host;

namespace {

struct FakeDisc : dw3::SectorSource {
    uint32_t count;
    explicit FakeDisc(uint32_t n) : count(n) {}
    uint32_t sector_count() const override { return count; }
    bool read_raw(uint32_t lba, uint8_t out[2352]) override {
        if (lba >= count) return false;
        std::memset(out, static_cast<int>(lba & 0xFF), 2352);
        return true;
    }
};

void put32(std::vector<uint8_t>& b, std::size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[o + i] = static_cast<uint8_t>(v >> (8 * i));
}
void put16(std::vector<uint8_t>& b, std::size_t o, uint16_t v) {
    b[o] = static_cast<uint8_t>(v);
    b[o + 1] = static_cast<uint8_t>(v >> 8);
}
uint32_t get32(const std::vector<uint8_t>& b, std::size_t o) {
    return uint32_t{b[o]} | uint32_t{b[o + 1]} << 8 | uint32_t{b[o + 2]} << 16 | uint32_t{b[o + 3]} << 24;
}
uint16_t get16(const std::vector<uint8_t>& b, std::size_t o) { return static_cast<uint16_t>(b[o] | b[o + 1] << 8); }

constexpr std::size_t kTable = kFileTableAddress - kExeLoadAddress + kExeHeaderSize;

}  // namespace

TEST(ModSectorSource, ServesTheDiscThenAddedFilesAsForm1Sectors) {
    FakeDisc disc(100);
    ModSectorSource src(disc, 100);
    std::vector<uint8_t> data(3000);
    for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<uint8_t>(i * 7);
    EXPECT_EQ(src.add(data), 100u);
    EXPECT_EQ(src.sector_count(), 102u);

    uint8_t raw[2352];
    ASSERT_TRUE(src.read_raw(5, raw));
    EXPECT_EQ(raw[100], 5);
    ASSERT_TRUE(src.read_raw(101, raw));
    EXPECT_EQ(raw[0], 0x00);
    EXPECT_EQ(raw[1], 0xFF);
    EXPECT_EQ(raw[15], 2);           // Mode 2
    EXPECT_EQ(raw[18], 0x08);        // data submode, Form 1
    uint8_t m, s, f;
    psxdisc::lba_to_msf(101, m, s, f);
    EXPECT_EQ(raw[12], m);
    EXPECT_EQ(raw[13], s);
    EXPECT_EQ(raw[14], f);
    EXPECT_EQ(std::memcmp(raw + 24, data.data() + 2048, 3000 - 2048), 0);
    EXPECT_EQ(raw[24 + 3000 - 2048], 0);  // padding
    EXPECT_FALSE(src.read_raw(102, raw));
}

TEST(DiscMod, PointsTheFileTableAtTheAddedSectorsAndPatchesTheExe) {
    std::vector<uint8_t> exe(kTable + 6 * kFileCount + 64, 0);
    put32(exe, kTable + 4 * 7, 1234);
    put16(exe, kTable + 4 * kFileCount + 2 * 7, 3);
    FakeDisc disc(500);
    ModSectorSource src(disc, 500);
    DiscMod mod;
    mod.files[9] = std::vector<uint8_t>(5000, 1);
    mod.exe_patches[kFileTableAddress + 6 * kFileCount] = {0xAB, 0xCD};
    ASSERT_EQ(apply_disc_mod(mod, exe, src), "");
    EXPECT_EQ(get32(exe, kTable + 4 * 9), 500u);
    EXPECT_EQ(get16(exe, kTable + 4 * kFileCount + 2 * 9), 3u);
    EXPECT_EQ(get32(exe, kTable + 4 * 7), 1234u);  // untouched entry
    EXPECT_EQ(exe[kTable + 6 * kFileCount], 0xAB);
    EXPECT_EQ(src.sector_count(), 503u);

    DiscMod bad;
    bad.files[kFileCount] = {1};
    EXPECT_NE(apply_disc_mod(bad, exe, src), "");
}

// A two-part model (a root and its child): offset table, header sub-file, geometry, one animation per part.
TEST(Digipool, ScalesOnlyTheRootPartsKeys) {
    std::vector<uint8_t> m(16 + 32 + 2 * 24 + 2 * 40, 0);
    uint32_t hdr = 16, geo = 48, anim_root = 72, anim_child = 112;
    put32(m, 0, hdr);
    put32(m, 4, geo);
    put32(m, 8, anim_root);
    put32(m, 12, anim_child);
    put32(m, hdr + 0, 0);  // texture sub-file
    put32(m, hdr + 4, 2);  // parts
    put32(m, hdr + 8, 0);  // root: parent 0, geometry 1, animation 2
    put32(m, hdr + 12, 1);
    put32(m, hdr + 16, 2);
    // second part: child of the root (parents are 1-based), its own animation
    put32(m, hdr + 20, 1);
    put32(m, hdr + 24, 1);
    put32(m, hdr + 28, 3);
    // geometry at 48: vertex range [8, 16) relative, one vertex (1000, -2000, 300)
    put32(m, geo + 0, 8);
    put32(m, geo + 4, 16);
    put16(m, geo + 8, 1000);
    put16(m, geo + 10, static_cast<uint16_t>(-2000));
    put16(m, geo + 12, 300);
    for (uint32_t a : {anim_root, anim_child}) {
        put32(m, a + 0, 16);  // translation keys [16, 24)
        put32(m, a + 4, 24);  // rotation keys [24, 24): none
        put32(m, a + 8, 24);  // scale keys [24, 32)
        put32(m, a + 12, 32);
        put16(m, a + 16, 100);
        put16(m, a + 18, static_cast<uint16_t>(-400));
        put16(m, a + 20, 50);
        put16(m, a + 24, 4096);
    }
    int extent = 0, root = 0;
    ASSERT_TRUE(digipool::model_extent(m, 0, extent, root));
    EXPECT_EQ(extent, 2000);
    EXPECT_EQ(root, 400);

    auto s = digipool::scale_model(m, 0, 0.5f);
    EXPECT_EQ(static_cast<int16_t>(get16(s, anim_root + 18)), -200);  // root translation halved
    EXPECT_EQ(get16(s, anim_root + 16), 50);
    EXPECT_EQ(get16(s, anim_root + 24), 2048);                         // root scale key (in [t2, t3)) halved
    EXPECT_EQ(static_cast<int16_t>(get16(s, anim_child + 18)), -400);  // child untouched
    EXPECT_EQ(get16(s, geo + 8), 1000);                                // geometry untouched
}

TEST(Digipool, BuildsPartnerFormsFromTheRealDisc) {
    DW3_REQUIRE_DISC();
    digipool::Build b;
    std::string error;
    ASSERT_TRUE(digipool::build(dw3test::game_cue().string(), b, error)) << error;
    EXPECT_EQ(b.forms.size(), 128u);
    for (const auto& f : b.forms) EXPECT_FALSE(f.enemy_id >= 0x1BA && f.enemy_id <= 0x1BF) << f.enemy_id;  // boss copies
    EXPECT_EQ(b.mod.extra_forms.size(), b.forms.size() * 88);
    ASSERT_TRUE(b.mod.files.count(446));  // SMDLDATA.PRO
    for (const auto& f : b.forms) {
        EXPECT_EQ(f.form_id, digipool::form_id_for(f.enemy_id));
        EXPECT_GT(f.name_index, 0u);
        EXPECT_TRUE(b.mod.files.count(f.model_file));
        EXPECT_GT(f.scale, 0.02f);
        EXPECT_LE(f.scale, 1.0f);
    }
    for (std::size_t i = 0; i < b.forms.size(); ++i) {
        const uint8_t* r = b.mod.extra_forms.data() + 88 * i;
        EXPECT_EQ(r[0] | r[1] << 8, b.forms[i].form_id);
        EXPECT_EQ(r[0x55], b.forms[i].name_index);
    }
}

TEST(FormsTable, ReadsTheGameDigivolutionConditions) {
    DW3_REQUIRE_DISC();
    auto disc = psxdisc::Disc::open(dw3test::game_cue().string());
    ASSERT_TRUE(disc);
    auto root = psxdisc::read_root(*disc);
    ASSERT_TRUE(root);
    std::vector<uint8_t> exe;
    for (const auto& f : psxdisc::walk(*disc, root->lba, root->size))
        if (f.path == "SLUS_014.36") exe = disc->read_file(f.lba, f.size);
    auto idx = game_file_index(*disc, exe, "AAA/PRO/STFGTREP.PRO");
    ASSERT_TRUE(idx);
    auto c = forms_table::original_conditions(read_game_file(*disc, exe, *idx));
    ASSERT_EQ(c.size(), forms_table::kRookieCount * forms_table::kOriginalConditionCount * forms_table::kDvConditionSize);
    for (uint32_t r = 0; r < forms_table::kRookieCount; ++r)
        for (uint32_t i = 0; i < forms_table::kOriginalConditionCount; ++i) {
            uint32_t index = get32(c, (r * forms_table::kOriginalConditionCount + i) * forms_table::kDvConditionSize);
            EXPECT_GE(index, 9u);   // form records 8..51, plus one
            EXPECT_LE(index, 52u);
        }
}

// ---- Learned forms -------------------------------------------------------------------------------------------------

namespace {

using forms_table::LearnedForms;
using forms_table::SavedForms;

constexpr uint32_t kRoster = 0x80048C50u, kGet = 0x800176B8u, kPut = 0x80017750u, kAdd = 0x800175C0u, kList = 0x80017534u,
                   kEquipped = 0x80017348u;
constexpr uint32_t kBuffer = 0x80060000u, kCallback = 0x80070000u;
constexpr uint16_t kOwnForm = 0x103, kNewForm = 0x208;

// A machine with the forms table, one of the game's forms and the new form 0x208 in it (or not: More Digimon off).
struct FormsMachine {
    dw3::Machine m{std::span<const RecompSegment>{}};
    explicit FormsMachine(bool more_digimon = true, SavedForms* saved = nullptr) {
        std::vector<uint8_t> extra(more_digimon ? forms_table::kRecordSize : 0, 0);
        if (more_digimon) put16(extra, 0, kNewForm);
        const std::vector<uint8_t> none[forms_table::kRookieCount];
        forms_table::attach(m, extra, {}, none, saved);
        dw3_write16(&m.ctx(), forms_table::kOriginal + 10 * forms_table::kRecordSize, kOwnForm);
        forms_table::install(m);
        m.override_function(kCallback, [](RecompContext*) {});
        dw3_write32(&m.ctx(), 0x8005C448u, kCallback);
    }
    uint32_t call(uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0) {
        RecompContext& c = m.ctx();
        c.r[4] = a0;
        c.r[5] = a1;
        c.r[6] = a2;
        dw3_call(&c, fn);
        return c.r[2];
    }
};

}  // namespace

TEST(LearnedForms, NewFormsKeepTheirWholeSlot) {
    FormsMachine f;
    EXPECT_EQ(f.call(kAdd, 2, kNewForm), 1u);
    EXPECT_EQ(f.call(kAdd, 2, kNewForm), 0u);  // already learned
    ASSERT_EQ(forms_table::learned()[2].size(), 1u);
    EXPECT_EQ(static_cast<int32_t>(f.call(kGet, 1, kNewForm, kBuffer)), -1);  // another partner's

    // Level, EXP past one byte and a learned tech must come back: the results screen repeats "Learned Tech" otherwise.
    dw3_write8(&f.m.ctx(), kBuffer + 2, 9);
    dw3_write16(&f.m.ctx(), kBuffer, kNewForm);
    dw3_write32(&f.m.ctx(), kBuffer + 4, 123456);
    dw3_write16(&f.m.ctx(), kBuffer + 18, 0x8123);
    EXPECT_EQ(f.call(kPut, 2, kNewForm, kBuffer), 44u);
    for (uint32_t i = 0; i < 20; ++i) dw3_write8(&f.m.ctx(), kBuffer + i, 0xEE);
    EXPECT_EQ(f.call(kGet, 2, kNewForm, kBuffer), 44u);
    EXPECT_EQ(dw3_read8(&f.m.ctx(), kBuffer + 2), 9);
    EXPECT_EQ(dw3_read32(&f.m.ctx(), kBuffer + 4), 123456u);
    EXPECT_EQ(dw3_read16(&f.m.ctx(), kBuffer + 18), 0x8123);
}

TEST(LearnedForms, OwnFormsUseTheGameSlotsAndTheListHoldsBoth) {
    FormsMachine f;
    EXPECT_EQ(f.call(kAdd, 0, kNewForm), 1u);
    EXPECT_EQ(f.call(kAdd, 0, kOwnForm), 1u);
    EXPECT_EQ(dw3_read16(&f.m.ctx(), kRoster + 0x50), kOwnForm);
    EXPECT_EQ(f.call(kList, 0, kBuffer), 2u);
    EXPECT_EQ(dw3_read16(&f.m.ctx(), kBuffer), kOwnForm);
    EXPECT_EQ(dw3_read16(&f.m.ctx(), kBuffer + 2), kNewForm);
}

TEST(LearnedForms, AreHiddenButKeptWhileMoreDigimonIsOff) {
    FormsMachine f(false);
    forms_table::FormSlot s{0x08, 0x02, 5};
    forms_table::learned()[0].push_back(s);
    dw3_write16(&f.m.ctx(), kRoster + 0x48, kNewForm);  // equipped
    EXPECT_EQ(f.call(kEquipped, 0, kBuffer), 0u);
    EXPECT_EQ(dw3_read16(&f.m.ctx(), kBuffer), 0xFFFF);
    EXPECT_EQ(f.call(kList, 0, kBuffer), 0u);
    EXPECT_EQ(f.call(kAdd, 0, kNewForm), 0u);
    EXPECT_EQ(forms_table::learned()[0].size(), 1u);
}

TEST(LearnedForms, EachSaveGetsItsOwnBack) {
    const auto file = std::filesystem::temp_directory_path() / "dw3_saved_forms_test.forms";
    std::filesystem::remove(file);
    LearnedForms a, b;
    a[0].push_back({0x08, 0x02, 7});
    a[7].push_back({0x09, 0x02, 1});
    b[3].push_back({0x0A, 0x02, 2});
    {
        SavedForms saved(file);
        saved.put(1, 0, a);
        saved.put(2, 1, b);
        saved.put(3, 2, {});
    }
    SavedForms saved(file);
    EXPECT_EQ(saved.get(1), a);
    EXPECT_EQ(saved.get(2), b);
    EXPECT_EQ(saved.get(3), LearnedForms{});
    EXPECT_EQ(saved.get(4), LearnedForms{});  // a save it never saw
    // Saving over and over in one place never drops what belongs to another.
    for (uint64_t k = 100; k < 100 + 2 * SavedForms::kKeptPerPlace; ++k) saved.put(k, 1, b);
    EXPECT_EQ(saved.get(1), a);
    EXPECT_EQ(saved.get(100), LearnedForms{});
    EXPECT_EQ(saved.get(99 + 2 * SavedForms::kKeptPerPlace), b);
    std::ofstream(file, std::ios::binary | std::ios::trunc) << "DW3F garbage";
    EXPECT_EQ(SavedForms(file).get(1), LearnedForms{});
    std::filesystem::remove(file);
}
