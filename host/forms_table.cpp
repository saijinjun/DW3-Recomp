#include "dw3/forms_table.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#include "dw3/recomp.h"

namespace dw3::host::forms_table {

namespace {

std::vector<uint8_t> g_extra;
uint32_t g_count = kOriginalCount;
std::vector<uint8_t> g_conditions;  // kRookieCount x kDvConditionCount entries, ready to copy

uint32_t rd32(std::span<const uint8_t> b, std::size_t o) {
    return uint32_t{b[o]} | uint32_t{b[o + 1]} << 8 | uint32_t{b[o + 2]} << 16 | uint32_t{b[o + 3]} << 24;
}

uint32_t phys(uint32_t addr) { return addr & 0x1FFFFFu; }

int32_t find(RecompContext* ctx, uint16_t id) {
    for (uint32_t i = 0; i < g_count; ++i)
        if (dw3_read16(ctx, kTable + kRecordSize * i) == id) return static_cast<int32_t>(i);
    return -1;
}

// Both are leaves in the game (no calls, no stack use beyond their own frame), so they finish by returning.
void lookup_index(RecompContext* ctx) { ctx->r[2] = static_cast<uint32_t>(find(ctx, static_cast<uint16_t>(ctx->r[4]))); }
void lookup_record(RecompContext* ctx) {
    int32_t i = find(ctx, static_cast<uint16_t>(ctx->r[4]));
    ctx->r[2] = i < 0 ? 0 : kTable + kRecordSize * static_cast<uint32_t>(i);
}

// ---- Learned forms ----

constexpr uint32_t kRoster = 0x80048C50u, kRosterSize = 0x3DC, kSlotOffset = 0x50;
constexpr uint32_t kEquippedOffset = 0x48;  // 3 x s16
constexpr uint32_t kSlotCallback = 0x8005C448u;  // function pointer called with the id of a newly learned form
Machine* g_machine = nullptr;
SavedForms* g_saved = nullptr;
LearnedForms g_learned;

// The page of learned forms the lists show: pad 1 held L2 = 1, R2 = 2, L2+R2 = 3, L1 = 4 (none = the first 44).
uint32_t pad_page() {
    PadSource* pad = g_machine ? g_machine->sio().pad_source(0) : nullptr;
    if (!pad) return 0;
    uint16_t b = pad->buttons(0);
    if (b & kPadL1) return 4;
    return ((b & kPadL2) ? 1u : 0u) | ((b & kPadR2) ? 2u : 0u);
}

uint8_t* game_slot(RecompContext* ctx, uint32_t p, uint32_t k) {
    return ctx->ram + phys(kRoster + p * kRosterSize + kSlotOffset + k * kSlotSize);
}
int16_t id_of(const uint8_t* slot) { return static_cast<int16_t>(slot[0] | slot[1] << 8); }
void set_id(uint8_t* slot, uint16_t id) {
    slot[0] = static_cast<uint8_t>(id);
    slot[1] = static_cast<uint8_t>(id >> 8);
}
bool is_new_form(int16_t id) { return id >= static_cast<int16_t>(kFirstNewForm); }

// The slot of learned form `id` (ids below 3 are never forms), or null. A form without a record (a new one while
// More Digimon is off) counts as not learned; its slot stays as it is. `index` gets what the game's own function returns.
uint8_t* find_slot(RecompContext* ctx, uint32_t p, int16_t id, int32_t* index = nullptr) {
    if (index) *index = -1;
    if (id < 3 || find(ctx, static_cast<uint16_t>(id)) < 0) return nullptr;
    for (uint32_t k = 0; k < kGameSlots; ++k)
        if (uint8_t* s = game_slot(ctx, p, k); id_of(s) == id) {
            if (index) *index = static_cast<int32_t>(k);
            return s;
        }
    if (p >= kRookieCount) return nullptr;
    for (std::size_t k = 0; k < g_learned[p].size(); ++k)
        if (id_of(g_learned[p][k].data()) == id) {
            if (index) *index = static_cast<int32_t>(kGameSlots + k);
            return g_learned[p][k].data();
        }
    return nullptr;
}
void put16(RecompContext* ctx, uint32_t addr, uint16_t v) { dw3_write16(ctx, addr, v); }

// 80017348: refresh the three equipped forms; out[] gets those still learned (-1 after them). Returns how many.
void learned_equipped(RecompContext* ctx) {
    uint32_t p = ctx->r[4], out = ctx->r[5], n = 0;
    for (uint32_t i = 0; i < 3; ++i) {
        int16_t e = static_cast<int16_t>(dw3_read16(ctx, kRoster + p * kRosterSize + kEquippedOffset + 2 * i));
        if (!find_slot(ctx, p, e)) continue;
        put16(ctx, out + 2 * n, static_cast<uint16_t>(e));
        ++n;
    }
    for (uint32_t i = n; i < 3; ++i) put16(ctx, out + 2 * i, 0xFFFF);
    ctx->r[2] = n;
}
// 8001746C: set the equipped forms from ids[3] (-1 when not learned).
void learned_set_equipped(RecompContext* ctx) {
    uint32_t p = ctx->r[4], ids = ctx->r[5];
    for (uint32_t i = 0; i < 3; ++i) {
        uint16_t id = dw3_read16(ctx, ids + 2 * i);
        put16(ctx, kRoster + p * kRosterSize + kEquippedOffset + 2 * i, find_slot(ctx, p, static_cast<int16_t>(id)) ? id : 0xFFFF);
    }
}
// 80017534: the learned ids into out[44] (zero padded): the window of the learned list for the current page. A page
// past the end shows the last one that has forms.
void learned_list(RecompContext* ctx) {
    uint32_t p = ctx->r[4], out = ctx->r[5];
    std::vector<uint16_t> ids;
    auto add = [&](const uint8_t* s) {
        int16_t id = id_of(s);
        if (id >= 3 && find(ctx, static_cast<uint16_t>(id)) >= 0) ids.push_back(static_cast<uint16_t>(id));
    };
    for (uint32_t k = 0; k < kGameSlots; ++k) add(game_slot(ctx, p, k));
    if (p < kRookieCount)
        for (const FormSlot& s : g_learned[p]) add(s.data());
    const std::size_t last = ids.empty() ? 0 : (ids.size() - 1) / kGameSlots;
    const std::size_t first = std::min<std::size_t>(pad_page(), last) * kGameSlots;
    uint32_t n = 0;
    for (std::size_t i = first; i < ids.size() && n < kGameSlots; ++i) put16(ctx, out + 2 * n++, ids[i]);
    for (uint32_t i = n; i < kGameSlots; ++i) put16(ctx, out + 2 * i, 0);
    ctx->r[2] = n;
}
// 800175C0: learn form a1 if not yet; returns 1 when added. The game's own forms go to the game's slots (one for each
// of the 44), the new ones to g_learned.
void learned_add(RecompContext* ctx) {
    uint32_t p = ctx->r[4];
    int16_t id = static_cast<int16_t>(ctx->r[5]);
    ctx->r[2] = 0;
    if (id < 3 || find(ctx, static_cast<uint16_t>(id)) < 0 || find_slot(ctx, p, id)) return;
    uint8_t* s = nullptr;
    if (is_new_form(id)) {
        if (p >= kRookieCount) return;
    } else {
        for (uint32_t k = 0; k < kGameSlots && !s; ++k)
            if (id_of(game_slot(ctx, p, k)) == 0) s = game_slot(ctx, p, k);
        if (!s) return;
    }
    ctx->r[4] = static_cast<uint32_t>(static_cast<uint16_t>(id));
    dw3_call(ctx, dw3_read32(ctx, kSlotCallback));
    if (!s) s = g_learned[p].emplace_back(FormSlot{}).data();
    set_id(s, static_cast<uint16_t>(id));
    s[2] = 1;
    ctx->r[2] = 1;
}
// 800176B8 / 80017750: copy the 20-byte slot of form a1 to / from the buffer a2. Returns the slot or -1.
void learned_get(RecompContext* ctx) {
    uint32_t buf = ctx->r[6];
    int32_t k = -1;
    const uint8_t* s = find_slot(ctx, ctx->r[4], static_cast<int16_t>(ctx->r[5]), &k);
    ctx->r[2] = static_cast<uint32_t>(k);
    if (!s) return;
    for (uint32_t i = 0; i < kSlotSize; ++i) dw3_write8(ctx, buf + i, s[i]);
}
void learned_put(RecompContext* ctx) {
    uint32_t buf = ctx->r[6];
    int32_t k = -1;
    uint8_t* s = find_slot(ctx, ctx->r[4], static_cast<int16_t>(ctx->r[5]), &k);
    ctx->r[2] = static_cast<uint32_t>(k);
    if (!s) return;
    for (uint32_t i = 0; i < kSlotSize; ++i) s[i] = static_cast<uint8_t>(dw3_read8(ctx, buf + i));
}

// ---- Saves ----

constexpr uint32_t kSaveData = 0x800484E8u;      // the live data; a save holds a copy of it
constexpr uint32_t kSaveChecksum = 0x800154CCu;  // (data, size): exclusive or of the bytes
constexpr uint32_t kSaveChecksumSize = 0x26B8;   // after 4 bytes of header (checksum, version)
constexpr uint32_t kSavedReturn = 0x80085AB0u, kLoadedReturn = 0x800855B8u;  // STGMCARD.PRO: its two callers for a whole save
constexpr uint32_t kCardPort = 0x80087D9Cu, kCardSave = 0x80087DA0u;         // STGMCARD.PRO: the save being written or read
constexpr uint32_t kNewGame = 0x80016748u;       // clears the live data for a new game
constexpr uint32_t kSavedRoster = kRoster - kSaveData;

uint64_t save_key(const uint8_t* data) {
    uint64_t h = 1469598103934665603ull;
    for (uint32_t i = 0; i < kSaveChecksumSize; ++i) h = (h ^ data[i]) * 1099511628211ull;
    return h;
}

// A loaded save, before the game copies it to the live data: new forms in the game's own slots (saves of early
// builds) move to g_learned, and equipped forms that have no record (More Digimon is off) are taken off, because
// the battle menu would offer an entry it cannot digivolve to.
void adopt_save(RecompContext* ctx, uint8_t* save) {
    for (uint32_t p = 0; p < kRookieCount; ++p) {
        uint8_t* partner = save + kSavedRoster + p * kRosterSize;
        for (uint32_t k = 0; k < kGameSlots; ++k) {
            uint8_t* s = partner + kSlotOffset + k * kSlotSize;
            const int16_t id = id_of(s);
            if (!is_new_form(id)) continue;
            FormSlot moved;
            std::memcpy(moved.data(), s, kSlotSize);
            std::memset(s, 0, kSlotSize);
            auto same = [&](const FormSlot& f) { return id_of(f.data()) == id; };
            if (std::none_of(g_learned[p].begin(), g_learned[p].end(), same)) g_learned[p].push_back(moved);
        }
        for (uint32_t i = 0; i < 3; ++i) {
            uint8_t* e = partner + kEquippedOffset + 2 * i;
            if (is_new_form(id_of(e)) && find(ctx, static_cast<uint16_t>(id_of(e))) < 0) set_id(e, 0xFFFF);
        }
    }
}

// 800154CC: the memory card screen computes it over the whole save just before writing one, and to check one it has
// just read: the moments to keep and to bring back the new forms that belong to it.
void save_checksum(RecompContext* ctx) {
    const uint32_t data = ctx->r[4], size = ctx->r[5], ra = ctx->r[31];
    g_machine->lookup_original(kSaveChecksum)(ctx);
    if (size != kSaveChecksumSize || (ra != kSavedReturn && ra != kLoadedReturn)) return;
    uint8_t* bytes = ctx->ram + phys(data);
    const uint32_t place = dw3_read32(ctx, kCardPort) << 8 | (dw3_read32(ctx, kCardSave) & 0xFF);
    if (ra == kSavedReturn) {
        if (g_saved) g_saved->put(save_key(bytes), place, g_learned);
        return;
    }
    if ((ctx->r[2] & 0xFF) != bytes[-4]) return;  // a damaged save: the game refuses it
    g_learned = g_saved ? g_saved->get(save_key(bytes)) : LearnedForms{};
    adopt_save(ctx, bytes - 4);
}
void new_game(RecompContext* ctx) {
    g_machine->lookup_original(kNewGame)(ctx);
    g_learned = {};
}

void append32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

}  // namespace

std::vector<uint8_t> pack(const LearnedForms& forms) {
    std::vector<uint8_t> out;
    for (uint32_t p = 0; p < kRookieCount; ++p)
        for (const FormSlot& s : forms[p]) {
            append32(out, p);
            out.insert(out.end(), s.begin(), s.end());
        }
    return out;
}
LearnedForms unpack(std::span<const uint8_t> data) {
    LearnedForms forms;
    for (std::size_t o = 0; o + 4 + kSlotSize <= data.size(); o += 4 + kSlotSize) {
        const uint32_t p = rd32(data, o);
        if (p >= kRookieCount) continue;
        FormSlot s;
        std::memcpy(s.data(), data.data() + o + 4, kSlotSize);
        forms[p].push_back(s);
    }
    return forms;
}

// The file: "DW3F", a version, then per save its key (two words), place, size in bytes and the packed forms.
constexpr uint32_t kFileMagic = 0x46335744u, kFileVersion = 1;

SavedForms::SavedForms(std::filesystem::path file) : file_(std::move(file)) {
    std::ifstream in(file_, std::ios::binary);
    if (!in) return;
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (d.size() < 8 || rd32(d, 0) != kFileMagic || rd32(d, 4) != kFileVersion) return;
    for (std::size_t o = 8; o + 16 <= d.size();) {
        const uint32_t size = rd32(d, o + 12);
        if (size > d.size() - o - 16) break;
        entries_.push_back({uint64_t{rd32(d, o)} | uint64_t{rd32(d, o + 4)} << 32, rd32(d, o + 8),
                            unpack(std::span<const uint8_t>(d).subspan(o + 16, size))});
        o += 16 + size;
    }
}

void SavedForms::put(uint64_t key, uint32_t place, const LearnedForms& forms) {
    std::erase_if(entries_, [&](const Entry& e) { return e.key == key; });
    if (std::any_of(forms.begin(), forms.end(), [](const auto& f) { return !f.empty(); })) entries_.push_back({key, place, forms});
    // Writing a save replaces the one in its place, so older entries of the place matter only when the player brings
    // back an older copy of the card.
    std::size_t same = static_cast<std::size_t>(std::count_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.place == place; }));
    for (auto it = entries_.begin(); it != entries_.end() && same > kKeptPerPlace;)
        if (it->place == place) {
            it = entries_.erase(it);
            --same;
        } else {
            ++it;
        }
    if (file_.empty()) return;
    std::vector<uint8_t> out;
    append32(out, kFileMagic);
    append32(out, kFileVersion);
    for (const Entry& e : entries_) {
        const std::vector<uint8_t> packed = pack(e.forms);
        append32(out, static_cast<uint32_t>(e.key));
        append32(out, static_cast<uint32_t>(e.key >> 32));
        append32(out, e.place);
        append32(out, static_cast<uint32_t>(packed.size()));
        out.insert(out.end(), packed.begin(), packed.end());
    }
    std::filesystem::path part = file_;
    part += ".part";
    {
        std::ofstream f(part, std::ios::binary | std::ios::trunc);
        f.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        if (!f.flush()) return;  // the old file stays
    }
    std::error_code ec;
    std::filesystem::rename(part, file_, ec);
}

LearnedForms SavedForms::get(uint64_t key) const {
    for (const Entry& e : entries_)
        if (e.key == key) return e.forms;
    return {};
}

LearnedForms& learned() { return g_learned; }

std::vector<uint8_t> original_conditions(std::span<const uint8_t> f) {
    constexpr std::size_t per_rookie = kOriginalConditionCount * kDvConditionSize;
    const std::size_t table = kDvPointerTable - kOverlayBase;
    if (f.size() < table + 4 * kRookieCount) return {};
    std::vector<uint8_t> out;
    for (uint32_t r = 0; r < kRookieCount; ++r) {
        uint32_t p = rd32(f, table + 4 * r);
        if (p < kOverlayBase || p - kOverlayBase + per_rookie > f.size()) return {};
        auto first = f.begin() + (p - kOverlayBase);
        out.insert(out.end(), first, first + per_rookie);
    }
    return out;
}

void attach(Machine& machine, std::vector<uint8_t> extra_records, std::vector<uint8_t> original,
            const std::vector<uint8_t> (&extra)[kRookieCount], SavedForms* saved) {
    std::size_t n = std::min<std::size_t>(extra_records.size() / kRecordSize, kMaxCount - kOriginalCount);
    extra_records.resize(n * kRecordSize);
    g_extra = std::move(extra_records);
    g_count = kOriginalCount + static_cast<uint32_t>(n);
    g_conditions.assign(std::size_t{kRookieCount} * kDvConditionCount * kDvConditionSize, 0);
    if (original.size() == std::size_t{kRookieCount} * kOriginalConditionCount * kDvConditionSize) {
        for (uint32_t r = 0; r < kRookieCount; ++r) {
            uint8_t* dst = g_conditions.data() + std::size_t{r} * kDvConditionCount * kDvConditionSize;
            std::memcpy(dst, original.data() + std::size_t{r} * kOriginalConditionCount * kDvConditionSize,
                        kOriginalConditionCount * kDvConditionSize);
            std::size_t more = std::min<std::size_t>(extra[r].size() / kDvConditionSize, kDvConditionCount - kOriginalConditionCount);
            std::memcpy(dst + kOriginalConditionCount * kDvConditionSize, extra[r].data(), more * kDvConditionSize);
            for (std::size_t i = kOriginalConditionCount + more; i < kDvConditionCount; ++i)
                std::memcpy(dst + i * kDvConditionSize, dst, kDvConditionSize);
        }
    }
    g_machine = &machine;
    g_saved = saved;
    g_learned = {};
    machine.override_function(kLookupIndex, &lookup_index);
    machine.override_function(kLookupRecord, &lookup_record);
    machine.override_function(0x80017348u, &learned_equipped);
    machine.override_function(0x8001746Cu, &learned_set_equipped);
    machine.override_function(0x80017534u, &learned_list);
    machine.override_function(0x800175C0u, &learned_add);
    machine.override_function(0x800176B8u, &learned_get);
    machine.override_function(0x80017750u, &learned_put);
    machine.override_function(kSaveChecksum, &save_checksum);
    machine.override_function(kNewGame, &new_game);
}

void install(Machine& machine) {
    uint8_t* ram = machine.ctx().ram;
    std::memmove(ram + phys(kTable), ram + phys(kOriginal), kOriginalCount * kRecordSize);
    if (!g_extra.empty()) std::memcpy(ram + phys(kTable) + kOriginalCount * kRecordSize, g_extra.data(), g_extra.size());
    std::memset(ram + phys(kTable) + g_count * kRecordSize, 0, (kMaxCount - g_count) * kRecordSize);
    for (uint32_t r = 0; r < kRookieCount; ++r)
        dw3_write32(&machine.ctx(), kDvPointers + 4 * r, kDvConditions + r * kDvConditionCount * kDvConditionSize);
    if (!g_conditions.empty()) std::memcpy(ram + phys(kDvConditions), g_conditions.data(), g_conditions.size());
}

uint32_t count() { return g_count; }

}  // namespace dw3::host::forms_table
