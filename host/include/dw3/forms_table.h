#pragma once

// The game's forms table: one 88-byte record per Digimon a partner can be (the 8 rookies, then the 44 forms), with
// the id at +0 and the name index (into USDIGNAM) at +0x55. The executable has it at kOriginal; the recompiled code
// reads it at kTable instead (config/dw3.toml [[patch]]), in kernel RAM the HLE BIOS leaves unused, so that it can
// grow. The host copies the original there after the executable is loaded and after every save state load, followed
// by any extra forms, and answers the game's id lookups over the whole table.
//
// The digivolution conditions grow with it. After a battle, STFGTREP.PRO checks for each rookie a list of 44
// 16-byte conditions (form index + 1, up to two required forms with their levels, a stat requirement), found through
// a table of 8 pointers. The recompiled check reads the pointers at kDvPointers and kDvConditionCount entries per
// rookie instead; the host writes there the game's 44 (read from the disc), then the extra ones, then copies of the
// first entry as filler (a form already learned is skipped).

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include "dw3/machine.h"

namespace dw3::host::forms_table {

constexpr uint32_t kOriginal = 0x8003EB68u;
constexpr uint32_t kTable = 0x80002000u;
constexpr uint32_t kRecordSize = 88;
constexpr uint32_t kOriginalCount = 52;
constexpr uint32_t kMaxCount = 190;  // up to 0x80006150; the RAM after it is kept for the DV conditions
constexpr uint32_t kNameIndex = 0x55;

constexpr uint32_t kRookieCount = 8;
constexpr uint32_t kDvPointers = 0x80006150u;
constexpr uint32_t kDvConditions = 0x80006180u;
constexpr uint32_t kDvConditionSize = 16;
constexpr uint32_t kDvConditionCount = 178;  // per rookie (44 + room for 134 new forms); the lists end at 0x8000BA80
constexpr uint32_t kOriginalConditionCount = 44;
// STFGTREP.PRO: loaded at kOverlayBase, its pointer table at kDvPointerTable.
constexpr uint32_t kOverlayBase = 0x80082448u;
constexpr uint32_t kDvPointerTable = 0x80088728u;

// The game's lookups by id (called only through its function table): index of the record, or -1; and a pointer to
// the record, or 0.
constexpr uint32_t kLookupIndex = 0x80013484u;
constexpr uint32_t kLookupRecord = 0x800134C0u;

// The game's digivolution conditions from STFGTREP.PRO: kRookieCount x kOriginalConditionCount entries, rookie by
// rookie. Empty when the file does not look as expected.
std::vector<uint8_t> original_conditions(std::span<const uint8_t> stfgtrep);

// Learned forms. The game keeps, per partner (roster entry p, 0x3DC bytes from 0x80048C50), 44 slots of 20 bytes at
// +0x50: id s16, level s8 at +2, EXP u32 at +4, six techs u16 at +8 (the top bits are flags). The code touching them
// is six functions called through the table at 0x8004AC14; attach() replaces them. The game's own 44 forms stay in the
// game's slots. The new ones are kept here, as whole slots, outside the game's memory: its save has no room for them.
// Save states carry them (Host), and SavedForms keeps them for the game's own saves.
constexpr uint32_t kGameSlots = 44;
constexpr uint32_t kSlotSize = 20;
constexpr uint32_t kFirstNewForm = 0x200;  // ids of the new forms start here (digipool::form_id_for)
using FormSlot = std::array<uint8_t, kSlotSize>;
using LearnedForms = std::array<std::vector<FormSlot>, kRookieCount>;

// The new forms of the running game.
LearnedForms& learned();
std::vector<uint8_t> pack(const LearnedForms& forms);
LearnedForms unpack(std::span<const uint8_t> data);

// The new forms that belong to each save on the memory cards, in one file. A save is recognised by its content, so an
// imported card or another save never gets forms that are not its own; one without an entry has none.
class SavedForms {
public:
    static constexpr std::size_t kKeptPerPlace = 32;
    // An empty path keeps the entries in memory only.
    explicit SavedForms(std::filesystem::path file);
    // `place` says which save of which card is written; the file is written at once.
    void put(uint64_t key, uint32_t place, const LearnedForms& forms);
    LearnedForms get(uint64_t key) const;

private:
    struct Entry {
        uint64_t key;
        uint32_t place;
        LearnedForms forms;
    };
    std::filesystem::path file_;
    std::vector<Entry> entries_;  // oldest first
};

// Installs the overrides of the lookups on `machine` and remembers the extra records (whole 88-byte records) and the
// conditions (`original` from original_conditions(), `extra` per rookie). `saved` (may be null: nothing is kept with
// the game's saves) must outlive the machine. One machine per process, as with the other hooks.
void attach(Machine& machine, std::vector<uint8_t> extra_records, std::vector<uint8_t> original,
            const std::vector<uint8_t> (&extra)[kRookieCount], SavedForms* saved);
// Writes the table into RAM: the original records from the loaded executable, then the extra ones; and the
// conditions.
void install(Machine& machine);
// Number of records the lookups search.
uint32_t count();

}  // namespace dw3::host::forms_table
