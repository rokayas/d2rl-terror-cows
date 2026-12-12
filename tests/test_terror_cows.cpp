// Offline test of Terror Cows, without the game. Runs in a few seconds.
//
//   test_terror_cows <image.bin>
//
// image.bin: the game's image copied out of a D2RLoader process (an offset in the file is an offset in the image; the
// game's code is packed on disk). The expected places were read from an image of build 3.4.95041 taken under
// D2RLoader 1.3.1-beta - the same game code as under 1.4.0-beta except where the loader redirects calls (rel32 targets,
// which the patterns leave open). In that copy the item spell's call of GameDesecrateZone goes through the loader jump
// +0x3E2B430, whose address points into the D2RCore.dll of the process the copy came from; the test names that module.
// The copy's pointers are those of that process: the test moves them to where the copy is in memory. Without an image
// copy, part 1 is skipped and the other parts run on their own.
//
// Part 1, the search: everything is found at the places read by hand, and a copy damaged in any one place the plugin
//         relies on is refused (with a reason) - the plugin then hooks nothing. Also the same game without the loader's
//         jump (the calls lead straight to GameDesecrateZone) is accepted.
// Part 2, the zone search on made-up settings: the one-level zone of level 39, by its content, not its place; none in
//         the data -> none.
// Part 3, the decisions on a made-up game: stand-ins for the game's routines (they keep a record of how they were
//         called). The cow in Tristram used by a player, where the rules allow it, is terrorized once per game with
//         type 2 and the clients told; every other case leaves the game alone and says why.
// Part 4, the settings file.
//
// Build: build.ps1 (it builds build\test_terror_cows.exe); run: build\test_terror_cows.exe <image.bin>
// (set TERROR_COWS_ECHO=1 to see the plugin's log lines as well)
#include "../src/terror-cows.cpp"

#include <cstdlib>
#include <string>
#include <vector>

namespace {

int g_passed = 0, g_failed = 0;
std::vector<std::string> g_log;

void check(bool ok, const char* what) {
  if (ok) {
    ++g_passed;
  } else {
    ++g_failed;
    std::printf("  FAILED: %s\n", what);
  }
}

void sink(bool warn, const char* text) {
  g_log.push_back(std::string(warn ? "W " : "I ") + text);
  if (std::getenv("TERROR_COWS_ECHO")) std::printf("    log: %s%s\n", warn ? "(warn) " : "", text);
}

bool logged(const char* part) {
  for (const auto& line : g_log)
    if (line.find(part) != std::string::npos) return true;
  return false;
}

// --- part 1 ----------------------------------------------------------------------------------------------------------
uint8_t* g_image = nullptr;
size_t g_image_size = 0;
uint64_t g_copy_base = 0;  // the image base of the process the copy came from

void rebase_pointers() {
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g_image);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g_image + dos->e_lfanew);
  const uint64_t from = nt->OptionalHeader.ImageBase, size = nt->OptionalHeader.SizeOfImage;
  g_copy_base = from;
  const uint64_t to = reinterpret_cast<uintptr_t>(g_image);
  const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
  size_t moved = 0;
  for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
    if (std::memcmp(s->Name, ".rdata", 6) != 0 && std::memcmp(s->Name, ".data", 5) != 0) continue;
    for (size_t at = s->VirtualAddress; at + 8 <= s->VirtualAddress + s->Misc.VirtualSize && at + 8 <= g_image_size; at += 8) {
      uint64_t v;
      std::memcpy(&v, g_image + at, 8);
      if (v >= from && v < from + size) {
        v = v - from + to;
        std::memcpy(g_image + at, &v, 8);
        ++moved;
      }
    }
  }
  std::printf("  (moved %zu pointers of the copy to where it is in memory)\n", moved);
}

// The copy came from a process with D2RCore.dll mapped at 0xC0DE5000000 (the loader's fixed place).
const char* copy_module_of(const void* p) {
  const auto a = reinterpret_cast<uintptr_t>(p);
  return a >= 0xC0DE5000000ull && a < 0xC0DE5000000ull + 0x2000000ull ? "D2RCore.dll" : "";
}

uintptr_t rva(const void* p) { return reinterpret_cast<uintptr_t>(p) - reinterpret_cast<uintptr_t>(g_image); }

void set_call(uintptr_t at, uintptr_t target) {
  const int32_t rel = static_cast<int32_t>(static_cast<int64_t>(target) - static_cast<int64_t>(at + 5));
  std::memcpy(g_image + at + 1, &rel, 4);
}

void part1() {
  std::printf("part 1: the search on the image copy (%zu bytes)\n", g_image_size);
  g_test_module_of = copy_module_of;
  const uintptr_t base = reinterpret_cast<uintptr_t>(g_image);
  const char* missing = nullptr;
  const char* reference = nullptr;
  const bool found = locate(base, &missing, &reference);
  check(found, "everything is found on the image copy");
  if (!found) {
    std::printf("  not found: %s\n", missing ? missing : "?");
    return;
  }
  struct {
    const void* p;
    uintptr_t expected;
    const char* what;
  } places[] = {
      {g_game.use_object, 0x593630, "a player uses an object"},
      {g_game.item_spell, 0x580320, "the item spell"},
      {g_game.rotation[0], 0x405CC8, "the timed rotation (first)"},
      {g_game.rotation[1], 0x4074D8, "the timed rotation (second)"},
      {g_game.game_desecrate_zone, 0x4885F0, "GameDesecrateZone"},
      {g_game.desecrate_target, 0x3E2B430, "the item spell's call target (the copy's loader jump)"},
      {reinterpret_cast<const void*>(g_game.may), 0x488C70, "the terror zone rule"},
      {reinterpret_cast<const void*>(g_game.settings), 0x35B5E0, "the rule's settings check"},
      {reinterpret_cast<const void*>(g_game.quest_ready), 0x5174F0, "the rule's quest record check"},
      {reinterpret_cast<const void*>(g_game.game_flag), 0x514FD0, "the game's quest flag"},
      {reinterpret_cast<const void*>(g_game.time_now), 0x12DE86C, "time"},
      {reinterpret_cast<const void*>(g_game.config), 0x35DB10, "the settings in force"},
      {reinterpret_cast<const void*>(g_game.find_unit), 0x48FE80, "the server's unit lookup"},
      {reinterpret_cast<const void*>(g_game.unit_room), 0x34B440, "the unit's room"},
      {reinterpret_cast<const void*>(g_game.room_level), 0x2EFC10, "the room's level"},
      {reinterpret_cast<const void*>(g_game.update), 0x4F22C0, "the client update"},
  };
  for (const auto& p : places) {
    char what[160];
    std::snprintf(what, sizeof(what), "%s at +0x%llX (found +0x%llX)", p.what, static_cast<unsigned long long>(p.expected),
                  static_cast<unsigned long long>(rva(p.p)));
    check(rva(p.p) == p.expected, what);
  }
  check(g_game.rotations == 2, "the timed rotation is found twice (+0x405CC8, +0x4074D8)");
  check(g_game.through_loader && g_game.loader_target >= 0xC0DE5000000ull && std::strcmp(g_game.loader_module, "D2RCore.dll") == 0,
        "the call goes through a loader jump into D2RCore.dll");
  {
    char what[120];
    std::snprintf(what, sizeof(what), "five calls in the game's code lead to the loader jump (found %u)", g_game.desecrate_calls);
    check(g_game.desecrate_calls == 5, what);
  }
  // The entry shown to the loader: whole instructions, no relative one.
  static const uint8_t entry[kUseObjectEntry] = {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18};
  check(std::memcmp(g_game.use_object, entry, sizeof(entry)) == 0, "the hook's entry bytes are three mov [rsp+..], reg");

  // Damaged copies: one byte (or one pointer) changed at a time; each must be refused.
  struct Damage {
    uintptr_t at;
    int size;  // 1: a byte (xor 0x01); 8: a pointer (+0x1000000)
    const char* what;
  } damages[] = {
      {0x593630 + 0x00, 1, "the use-object routine's entry"},
      {0x593630 + 0x37, 1, "the use-object routine's room call for the player (its target)"},
      {0x593630 + 0x27A, 1, "the use-object routine's room call for the object (its target)"},
      {0x593630 + 0x2AC, 1, "the use-object routine's OperateFn call (call rbx)"},
      {0x593630 + 0x2B2, 1, "the use-object routine's 'sete' of the result"},
      {0x580320 + 0x6B, 1, "the item spell's rule call (its target)"},
      {0x580320 + 0xF3, 1, "the item spell's type 2"},
      {0x580320 + 0xFB, 1, "the item spell's desecrate call (its target)"},
      {0x580320 + 0x103, 1, "the item spell's client update call (its target)"},
      {0x405CC8 + 0x37, 1, "the first timed rotation's desecrate call (its target)"},
      {0x4074D8 + 0x0E, 1, "the second timed rotation's rule call (its target)"},
      {0x405CC8 + 0x2F, 1, "the timed rotation's type 1"},
      {0x35E370 + 0x13, 1, "the settings' time call (its target)"},
      {0x35E370 + 0x1D, 1, "the settings' lookup call (its target)"},
      {0x12DE86C + 0x06, 1, "time's start"},
      {0x35DB10 + 0x06, 1, "the settings lookup's start"},
      {0x35B5E0 + 0x1B, 1, "the settings check's 'ladder' byte read"},
      {0x5174F0 + 0x27, 1, "the quest record check's offset 0x21D8"},
      {0x514FD0 + 0x12, 1, "the game's quest flag's offset 0x21D8"},
      {0x488C70 + 0x08, 1, "the rule's game offset 0x120"},
      {0x488C70 + 0x50, 1, "the rule's first quest flag call (its target)"},
      {0x488C70 + 0x76, 1, "the rule's third quest flag call (its target)"},
      {0x4885F0 + 0x8E, 1, "GameDesecrateZone's settings call (its target)"},
      {0x4885F0 + 0x9E, 1, "GameDesecrateZone's quest record call (its target)"},
      {0x4885F0 + 0x00, 1, "GameDesecrateZone's entry"},
      {0x48FE80 + 0x30, 1, "the unit lookup's 'cmp esi, 5'"},
      {0x5DA2A0 + 0x8E, 1, "the cube routine's unit room call (its target)"},
      {0x4F22C0 + 0x00, 1, "the client update's first byte"},
      {0x3E2B430 + 0x00, 1, "the loader jump's opcode"},
      {0x3E2AA28, 8, "the loader jump's address (out of D2RCore.dll)"},
  };
  for (const Damage& d : damages) {
    uint8_t saved[8];
    std::memcpy(saved, g_image + d.at, d.size);
    if (d.size == 1) {
      g_image[d.at] ^= 0x01;
    } else {
      uint64_t v;
      std::memcpy(&v, g_image + d.at, 8);
      v += 0x10000000ull;
      std::memcpy(g_image + d.at, &v, 8);
    }
    const char* why = nullptr;
    const char* ref = nullptr;
    const bool ok = locate(base, &why, &ref);
    char what[260];
    std::snprintf(what, sizeof(what), "damaged %s (+0x%llX): refused (%s)", d.what, static_cast<unsigned long long>(d.at), why ? why : "-");
    check(!ok && why, what);
    std::memcpy(g_image + d.at, saved, d.size);
  }
  check(locate(base, &missing, &reference), "the undamaged copy is found again");

  // A routine not found names its place, and the log shows the bytes there.
  g_image[0x593630] ^= 0x01;
  locate(base, &missing, &reference);
  char bytes[200];
  bytes_at(base, reference, bytes, sizeof(bytes));
  check(reference && std::strcmp(reference, "a player uses an object") == 0 && std::strstr(bytes, "+0x593630 now: 49 89 5C 24 08"),
        "the use-object routine not found: the log shows its bytes at +0x593630");
  g_image[0x593630] ^= 0x01;

  // The same game without the loader's jump: the five calls lead straight to GameDesecrateZone.
  const uintptr_t sites[] = {0x405CFE, 0x40750E, 0x483D1D, 0x54FC7B, 0x58041A};
  uint8_t saved_sites[5][5];
  for (int i = 0; i < 5; ++i) {
    std::memcpy(saved_sites[i], g_image + sites[i], 5);
    set_call(sites[i], 0x4885F0);
  }
  const bool direct = locate(base, &missing, &reference);
  check(direct && !g_game.through_loader && rva(g_game.desecrate_target) == 0x4885F0 && g_game.desecrate_calls == 5,
        "without the loader's jump: the calls lead to GameDesecrateZone itself, accepted");
  // ... but only if all of them do: the item spell alone leading elsewhere is refused.
  set_call(0x58041A, 0x3E2B430);
  check(!locate(base, &missing, &reference) && std::strstr(missing, "timed rotation"), "the item spell and the timed rotation leading to different places: refused");
  for (int i = 0; i < 5; ++i) std::memcpy(g_image + sites[i], saved_sites[i], 5);
  // A jump that leads into another module is refused.
  g_test_module_of = [](const void*) -> const char* { return "SomethingElse.dll"; };
  check(!locate(base, &missing, &reference) && std::strstr(missing, "D2RCore.dll"), "the loader jump leading into another module: refused");
  g_test_module_of = copy_module_of;
  check(locate(base, &missing, &reference), "and found again as it was");
}

// --- part 2: the zone search on made-up settings -------------------------------------------------------------------------
struct FakeLevel {
  int32_t id, waypoint;
  uint8_t pad[0x30];
};
static_assert(sizeof(FakeLevel) == kLevelSize);
struct FakeZone {
  uint32_t hash;
  char name[0x7C];
  uint8_t pad[0x88 - 0x80];
  FakeLevel* levels;
  uint64_t count;
  uint8_t pad2[0x3E8 - 0x98];
};
static_assert(sizeof(FakeZone) == kZoneSize && offsetof(FakeZone, levels) == kZoneLevels && offsetof(FakeZone, count) == kZoneLevelCount);
struct FakeGroup {
  int32_t id, pad;
  FakeZone* zones;
  uint64_t count;
  uint64_t pad2;
};
static_assert(sizeof(FakeGroup) == kGroupSize && offsetof(FakeGroup, zones) == kGroupZones && offsetof(FakeGroup, count) == kGroupZoneCount);
struct FakeConfig {
  int64_t start, end;
  uint8_t pad[0x250 - 0x10];
  FakeZone* zones;
  uint64_t count;
  uint8_t pad2[0x268 - 0x260];
  FakeGroup* groups;
  uint64_t group_count;
};
static_assert(offsetof(FakeConfig, zones) == kConfigZones && offsetof(FakeConfig, count) == kConfigZoneCount &&
              offsetof(FakeConfig, groups) == kConfigGroups && offsetof(FakeConfig, group_count) == kConfigGroupCount &&
              sizeof(FakeConfig) == kConfigReadSize);

std::vector<FakeZone> g_zones, g_manual_zones;
std::vector<FakeGroup> g_groups;
std::vector<std::vector<FakeLevel>> g_level_store;
FakeConfig g_config;

void add_zone(std::vector<FakeZone>& to, const char* name, std::initializer_list<int32_t> levels, uint32_t hash = 0x12345678) {
  g_level_store.emplace_back();
  for (int32_t l : levels) g_level_store.back().push_back(FakeLevel{l, l == 39 ? 1 : 0, {}});
  FakeZone z{};
  z.hash = hash;
  std::snprintf(z.name, sizeof(z.name), "%s", name);
  z.levels = g_level_store.back().data();
  z.count = g_level_store.back().size();
  to.push_back(z);
}

// The game's own data of today: 34 timed zones, the cows the 7th; five manual groups without level 39.
void game_settings() {
  g_zones.clear();
  g_manual_zones.clear();
  g_groups.clear();
  g_level_store.clear();
  g_level_store.reserve(64);
  add_zone(g_zones, "Act1-BurialGrounds", {17, 18, 19});
  add_zone(g_zones, "Act1-Catacombs", {33, 34, 35, 36, 37});
  add_zone(g_zones, "Act1-ColdPlains", {3, 9, 13});
  add_zone(g_zones, "Act1-DarkWood", {5, 10, 14});
  add_zone(g_zones, "Act1-BlackMarsh", {6, 11, 15, 20, 21, 22, 23, 24, 25});
  add_zone(g_zones, "Act1-Jail", {29, 30, 31, 28});
  add_zone(g_zones, "Act1-MooMooFarm", {39});
  for (int i = 7; i < 34; ++i) add_zone(g_zones, "Other", {40 + i, 41 + i});
  add_zone(g_manual_zones, "Act1-Manual", {33, 17, 18, 19, 34, 35, 36, 37, 32, 3, 9, 13, 38});
  add_zone(g_manual_zones, "Act2-Manual", {47, 48, 49});
  g_groups.push_back(FakeGroup{1, 0, &g_manual_zones[0], 1, 0});
  g_groups.push_back(FakeGroup{2, 0, &g_manual_zones[1], 1, 0});
  g_config = FakeConfig{};
  g_config.zones = g_zones.data();
  g_config.count = g_zones.size();
  g_config.groups = g_groups.data();
  g_config.group_count = g_groups.size();
}

void part2() {
  std::printf("part 2: the zone search on made-up settings\n");
  game_settings();
  CowZone z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone == reinterpret_cast<const uint8_t*>(&g_zones[6]) && !z.manual && z.index == 6 && std::strcmp(z.name, "Act1-MooMooFarm") == 0 &&
            z.waypoint == 1,
        "the game's data: zones[6] 'Act1-MooMooFarm' (one level, 39, waypoint level 1)");
  // Found by content, not by place: the cows moved to the front, and to the end.
  std::swap(g_zones[0], g_zones[6]);
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone == reinterpret_cast<const uint8_t*>(&g_zones[0]) && z.index == 0, "the cow zone first: found at 0");
  std::swap(g_zones[0], g_zones[33]);
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone == reinterpret_cast<const uint8_t*>(&g_zones[33]) && z.index == 33, "the cow zone last: found at 33");
  // Level 39 with other levels is not the cow zone.
  game_settings();
  g_level_store[6].push_back(FakeLevel{40, 0, {}});
  g_zones[6].levels = g_level_store[6].data();
  g_zones[6].count = 2;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone && std::strstr(z.why, "Cow Level alone") && z.zones == 34 && z.groups == 2, "a zone of level 39 and another level: not taken; none found");
  // A one-level zone of another level is not it either.
  game_settings();
  g_level_store[6][0].id = 38;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone, "a one-level zone of level 38: not taken");
  // A zone with the empty id is not used (the game refuses it).
  game_settings();
  g_zones[6].hash = kEmptyZoneHash;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone, "the cow zone with an empty id: not taken");
  // Data without the cow zone at all (a mod's), but with one in a manual group: found there.
  game_settings();
  g_zones.erase(g_zones.begin() + 6);
  g_config.zones = g_zones.data();
  g_config.count = g_zones.size();
  add_zone(g_manual_zones, "Mod-Cows", {39});
  g_groups.push_back(FakeGroup{7, 0, &g_manual_zones.back(), 1, 0});
  g_groups[0].zones = &g_manual_zones[0];
  g_groups[1].zones = &g_manual_zones[1];
  g_config.groups = g_groups.data();
  g_config.group_count = g_groups.size();
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone == reinterpret_cast<const uint8_t*>(&g_manual_zones.back()) && z.manual && z.group == 7 && std::strcmp(z.name, "Mod-Cows") == 0,
        "no timed cow zone, one in manual group 7: found there");
  // Data without any: none, and why.
  g_config.group_count = 2;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone && z.zones == 33 && z.groups == 2 && std::strstr(z.why, "no zone that is the Cow Level alone"), "data without the cow zone: none");
  // No settings, impossible counts, unreadable lists: none, nothing read beyond.
  z = find_cow_zone(nullptr);
  check(!z.zone && std::strstr(z.why, "could not be read"), "no settings: none");
  game_settings();
  g_config.count = 1u << 20;
  g_config.group_count = 1u << 20;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone, "impossible counts: none");
  game_settings();
  g_config.zones = nullptr;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone, "no zone list: none");
  game_settings();
  g_zones[6].levels = nullptr;
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(!z.zone, "the cow zone without a level list: not taken");
  // Two: the first wins.
  game_settings();
  add_zone(g_zones, "Second-Cows", {39});
  g_config.zones = g_zones.data();
  g_config.count = g_zones.size();
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone && z.index == 6, "two cow zones: the first is taken");
  // A name that is not plain text is shown as the id.
  game_settings();
  std::memset(g_zones[6].name, 'x', sizeof(g_zones[6].name));
  z = find_cow_zone(reinterpret_cast<const uint8_t*>(&g_config));
  check(z.zone && std::strcmp(z.name, "(id 12345678)") == 0, "a name without an end: shown as the zone id");
}

// --- part 3: a made-up game --------------------------------------------------------------------------------------------
struct FakeRoom {
  uint8_t pad[0x18];
  int32_t level;
  uint8_t pad2[0x24];
};
struct FakePath {
  void* room;
  uint8_t pad[0x10];
};
struct FakeUnit {
  uint32_t type, cls, id, mode;
  void* data;
  uint8_t pad[0x38 - 0x18];
  FakePath* path;
};
static_assert(offsetof(FakeUnit, path) == kUnitPath && offsetof(FakeUnit, data) == kUnitData);
struct FakeActive {
  int32_t level, waypoint;
  uint32_t hash;
  uint8_t pad[0x8C - 0x0C];
  uint8_t type;
  uint8_t pad2[3];
};
static_assert(sizeof(FakeActive) == kActiveSize && offsetof(FakeActive, type) == kEntryType);
struct FakeQueued {
  int32_t level, waypoint;
  uint8_t pad[0x8C - 0x08];
  uint8_t type;
  uint8_t pad2[0x790 - 0x8D];
};
static_assert(sizeof(FakeQueued) == kQueuedSize && offsetof(FakeQueued, type) == kEntryType);

alignas(16) uint8_t g_fake_game[kGameReadSize];
std::vector<FakeActive> g_active;
std::vector<FakeQueued> g_queued;
FakeRoom g_tristram, g_act3;
FakePath g_cow_path, g_cow2_path, g_player_path;
FakeUnit g_cow, g_cow2, g_chest, g_player, g_monster;
char g_player_name[0x40];
bool g_settings_ok = true, g_quest_ready_ok = true, g_flags[16] = {};
bool g_desecrate_ignores = false, g_no_config = false;
int32_t g_unknown_result = 1;
int g_original_calls = 0, g_find_calls = 0, g_may_calls = 0, g_desecrate_calls = 0, g_update_calls = 0, g_config_calls = 0;
int g_update_after_desecrate = 0;
struct DesecrateArgs {
  void* game;
  void* zone;
  uint32_t type;
} g_desecrate;
struct UseArgs {
  void* game;
  void* player;
  uint64_t id, arg4, arg5;
} g_use;
bool g_config_changed_null = true;
int64_t g_config_now = 0;

void sync_lists() {
  FakeActive* a = g_active.empty() ? nullptr : g_active.data();
  const uint64_t ac = g_active.size();
  FakeQueued* q = g_queued.empty() ? nullptr : g_queued.data();
  const uint64_t qc = g_queued.size();
  std::memcpy(g_fake_game + kGameActive, &a, 8);
  std::memcpy(g_fake_game + kGameActiveCount, &ac, 8);
  std::memcpy(g_fake_game + kGameQueued, &q, 8);
  std::memcpy(g_fake_game + kGameQueuedCount, &qc, 8);
}

void add_active(int32_t level, uint8_t type) {
  FakeActive e{};
  e.level = level;
  e.type = type;
  g_active.push_back(e);
  sync_lists();
}

FakeUnit* unit_by_id(uint32_t type, uint32_t id) {
  for (FakeUnit* u : {&g_cow, &g_cow2, &g_chest, &g_player, &g_monster})
    if (u->type == type && u->id == id) return u;
  return nullptr;
}

// The game's +0x593630 as it behaves: the object by id; exploding objects once; 0 when operated.
int32_t __fastcall fake_original(void* game, void* player, uint64_t id, uint64_t arg4, uint64_t arg5) {
  ++g_original_calls;
  g_use = {game, player, id, arg4, arg5};
  FakeUnit* object = unit_by_id(2, static_cast<uint32_t>(id));
  if (!object) return g_unknown_result;
  if (object->cls == 250 || object->cls == 454) {
    if (object->mode != 0) return 1;
    object->mode = 1;
    return 0;
  }
  return 0;  // any other object: operated
}
void* __fastcall fake_find_unit(void* game, uint32_t type, uint32_t id) {
  ++g_find_calls;
  return game == g_fake_game ? unit_by_id(type, id) : nullptr;
}
void* __fastcall fake_unit_room(void* unit) { return static_cast<FakeUnit*>(unit)->path->room; }
int32_t __fastcall fake_room_level(void* room) { return room ? static_cast<FakeRoom*>(room)->level : 0; }
uint8_t __fastcall fake_settings(uint32_t version, uint32_t difficulty, uint32_t ladder) {
  return version >= 2 && difficulty <= 2 && ladder <= 1 && g_settings_ok;
}
int32_t __fastcall fake_quest_ready(void* game) { return game == g_fake_game && g_quest_ready_ok; }
int32_t __fastcall fake_game_flag(void* game, int32_t quest, int32_t flag) {
  if (!g_quest_ready_ok) {
    std::printf("  FAILED: the quest flag was read while the quest record is not ready (the game asserts)\n");
    ++g_failed;
  }
  return game == g_fake_game && quest == 40 && flag >= 0 && flag < 16 && g_flags[flag];
}
// The game's rule +0x488C70, as it reads the game.
uint8_t __fastcall fake_may(void* game) {
  ++g_may_calls;
  if (read<int32_t>(game, kGameTerrorOption) == 0) return 0;
  if (read<uint8_t>(game, kGameVersion) == 1) return 0;
  if (!fake_settings(read<uint8_t>(game, kGameVersion), read<uint8_t>(game, kGameDifficulty), read<int32_t>(game, kGameLadder) != 0)) return 0;
  if (!fake_quest_ready(game)) return 0;
  return fake_game_flag(game, 40, 0) || fake_game_flag(game, 40, 15) || fake_game_flag(game, 40, 13);
}
int64_t __fastcall fake_time(int64_t* out) {
  if (out) *out = 1765000000;
  return 1765000000;
}
void* __fastcall fake_config(int64_t now, uint8_t* changed) {
  ++g_config_calls;
  g_config_now = now;
  g_config_changed_null = changed == nullptr;
  return g_no_config ? nullptr : &g_config;
}
// GameDesecrateZone as it behaves for a one-level zone: the level replaces its own entry of the same type, is queued
// when active with another type; other levels untouched.
void __fastcall fake_desecrate(void* game, void* zone, uint32_t type) {
  ++g_desecrate_calls;
  g_desecrate = {game, zone, type};
  if (g_desecrate_ignores) return;
  const auto* z = static_cast<const FakeZone*>(zone);
  const int32_t level = z->levels[0].id;
  for (auto it = g_active.begin(); it != g_active.end(); ++it) {
    if (it->level != level) continue;
    if (it->type != type) {
      FakeQueued q{};
      q.level = level;
      q.type = static_cast<uint8_t>(type);
      g_queued.push_back(q);
      sync_lists();
      return;
    }
    g_active.erase(it);
    break;
  }
  add_active(level, static_cast<uint8_t>(type));
}
void __fastcall fake_update(void* game) {
  ++g_update_calls;
  if (game == g_fake_game && g_desecrate_calls) ++g_update_after_desecrate;
}

void install_fakes() {
  g_game = Game{};
  g_game.find_unit = fake_find_unit;
  g_game.unit_room = fake_unit_room;
  g_game.room_level = fake_room_level;
  g_game.may = fake_may;
  g_game.settings = fake_settings;
  g_game.quest_ready = fake_quest_ready;
  g_game.game_flag = fake_game_flag;
  g_game.time_now = fake_time;
  g_game.config = fake_config;
  g_game.desecrate = fake_desecrate;
  g_game.update = fake_update;
  g_original = fake_original;
  g_bound = 1;
  g_enabled = true;
  g_busy = 0;
}

// A new game: Hell, Reign of the Warlock, non-ladder, Terror Zones on, Baal beaten; the timed zone of the moment is
// the Burial Grounds (17, 18, 19, type 1).
void new_game(uint8_t difficulty = 2, uint8_t version = 3) {
  std::memset(g_fake_game, 0, sizeof(g_fake_game));
  g_fake_game[kGameDifficulty] = difficulty;
  g_fake_game[kGameVersion] = version;
  const int32_t on = 1;
  std::memcpy(g_fake_game + kGameTerrorOption, &on, 4);
  g_active.clear();
  g_active.reserve(64);
  g_queued.clear();
  g_queued.reserve(16);
  add_active(17, 1);
  add_active(18, 1);
  add_active(19, 1);
  game_settings();
  g_settings_ok = g_quest_ready_ok = true;
  std::memset(g_flags, 0, sizeof(g_flags));
  g_flags[0] = true;
  g_desecrate_ignores = g_no_config = false;
  g_tristram = FakeRoom{};
  g_tristram.level = 38;
  g_act3 = FakeRoom{};
  g_act3.level = 78;
  g_cow_path = FakePath{&g_tristram, {}};
  g_cow2_path = FakePath{&g_tristram, {}};
  g_player_path = FakePath{&g_tristram, {}};
  g_cow = FakeUnit{2, 250, 4242, 0, nullptr, {}, &g_cow_path};
  g_cow2 = FakeUnit{2, 250, 4243, 0, nullptr, {}, &g_cow2_path};
  g_chest = FakeUnit{2, 454, 4244, 0, nullptr, {}, &g_cow_path};
  std::memset(g_player_name, 0, sizeof(g_player_name));
  std::strcpy(g_player_name, "Hero");
  g_player = FakeUnit{0, 4, 1, 0, g_player_name, {}, &g_player_path};
  g_monster = FakeUnit{1, 300, 9, 0, nullptr, {}, &g_player_path};
  g_original_calls = g_find_calls = g_may_calls = g_desecrate_calls = g_update_calls = g_config_calls = g_update_after_desecrate = 0;
  g_desecrate = DesecrateArgs{};
  g_log.clear();
}

int32_t click(FakeUnit* object, void* player = &g_player) { return on_use_object(g_fake_game, player, object->id, 0xFFFFFFFFull, 0); }

bool cow_active(uint8_t type) {
  for (const auto& e : g_active)
    if (e.level == 39 && e.type == type) return true;
  return false;
}

void part3() {
  std::printf("part 3: the decisions on a made-up game\n");
  install_fakes();

  // 1. Reign of the Warlock, Hell, rules allow: terrorized once, type 2, the cow zone of the settings in force; the
  //    clients told after; the timed zone untouched.
  new_game();
  int32_t r = on_use_object(g_fake_game, &g_player, 0xABCD00000000ull | g_cow.id, 0x1122334455667788ull, 0x99AABBCCDDEEFF01ull);
  check(r == 0 && g_original_calls == 1 && g_use.game == g_fake_game && g_use.player == &g_player && g_use.id == (0xABCD00000000ull | g_cow.id) &&
            g_use.arg4 == 0x1122334455667788ull && g_use.arg5 == 0x99AABBCCDDEEFF01ull,
        "1: the game's routine runs first with every argument as given, and its result (0) is returned");
  check(g_cow.mode == 1, "1: the cow exploded (the game's routine)");
  check(g_may_calls == 1 && g_config_calls == 1 && g_config_now == 1765000000 && g_config_changed_null,
        "1: the game's rule asked once; the settings in force for the game's time, asked as +0x35E370 asks (second argument 0)");
  check(g_desecrate_calls == 1 && g_desecrate.game == g_fake_game && g_desecrate.zone == &g_zones[6] && g_desecrate.type == 2,
        "1: the item spell's call: the game, the cow zone of the settings in force, type 2");
  check(g_update_calls == 1 && g_update_after_desecrate == 1, "1: the clients told once, after it");
  check(cow_active(2) && g_active.size() == 4 && g_active[0].level == 17 && g_active[1].level == 18 && g_active[2].level == 19 && g_active[0].type == 1,
        "1: the cows active with type 2; the timed zone's levels 17, 18, 19 (type 1) still there");
  check(logged("TERRORIZED for the rest of this game") && logged("zone 'Act1-MooMooFarm' (timed zone 6 of 34") && logged("type 2 (on demand") &&
            logged("before: 3 (17, 18, 19); after: 4 (17, 18, 19, 39)") && logged("'Hero' (Barbarian, class 4, unit id 1)") &&
            logged("Hell, Reign of the Warlock game") && logged("waypoint level 1"),
        "1: the log says what, where, which zone, which type, the levels before and after");

  // 2. A second cow in the same game (a mod's): already done, said once; a third: silent. Nothing called again.
  g_log.clear();
  r = click(&g_cow2);
  check(r == 0 && g_desecrate_calls == 1 && g_may_calls == 1 && logged("Already done in this game") && logged("(active, type 2)"),
        "2: a second exploding cow: already done in this game, said");
  g_log.clear();
  g_cow2.mode = 0;
  r = click(&g_cow2);
  check(r == 0 && g_desecrate_calls == 1 && g_log.empty(), "2: and the next one: not said again in this game");
  // The same cow again: the game's routine does nothing (it explodes once), and neither does the plugin.
  g_log.clear();
  const int finds = g_find_calls;
  r = click(&g_cow);
  check(r == 1 && g_desecrate_calls == 1 && g_find_calls == finds && g_log.empty(), "2: the exploded cow clicked again: result 1, not even looked up");

  // 3. The next game (the same memory): terrorized again, and "already" may be said again there.
  new_game();
  r = click(&g_cow);
  check(g_desecrate_calls == 1 && cow_active(2) && logged("TERRORIZED"), "3: a new game: terrorized again");
  g_log.clear();
  click(&g_cow2);
  check(logged("Already done in this game"), "3: and 'already done' said once in it");

  // 4. The game's five rules, each named when it says no; nothing called.
  struct Rule {
    void (*set)();
    const char* why;
    const char* what;
  } rules[] = {
      {[] { std::memset(g_fake_game + kGameTerrorOption, 0, 4); }, "switched off for this game", "4: Terror Zones off"},
      {[] { g_fake_game[kGameVersion] = 1; }, "classic game", "4: a classic game"},
      {[] { g_settings_ok = false; }, "in a non-ladder game", "4: the settings do not allow it (non-ladder)"},
      {[] { g_settings_ok = false; const int32_t one = 1; std::memcpy(g_fake_game + kGameLadder, &one, 4); }, "in a ladder game",
       "4: the settings do not allow it (ladder)"},
      {[] { g_quest_ready_ok = false; }, "quest record is not ready", "4: the quest record not ready (the flags are not read)"},
      {[] { g_flags[0] = false; }, "does not show Baal", "4: Baal not beaten"},
  };
  for (const Rule& rule : rules) {
    new_game();
    rule.set();
    r = click(&g_cow);
    check(r == 0 && g_may_calls == 1 && g_desecrate_calls == 0 && g_update_calls == 0 && g_config_calls == 0 && !cow_active(2) &&
              logged("Not terrorized") && logged(rule.why) && logged("+0x488C70 said no"),
          rule.what);
  }
  // Flags 15 and 13 count as the game counts them.
  for (int flag : {15, 13}) {
    new_game();
    g_flags[0] = false;
    g_flags[flag] = true;
    click(&g_cow);
    check(g_desecrate_calls == 1 && cow_active(2), flag == 15 ? "4: quest 40 flag 15 alone: allowed" : "4: quest 40 flag 13 alone: allowed");
  }
  // Every difficulty and the expansion: the game's rule decides, the plugin passes it on.
  for (uint8_t d : {0, 1, 2}) {
    new_game(d, 2);
    click(&g_cow);
    check(g_desecrate_calls == 1 && logged(d == 0 ? "Normal, expansion game" : d == 1 ? "Nightmare, expansion game" : "Hell, expansion game"),
          "4: expansion, each difficulty: terrorized");
  }

  // 5. The timed rotation has the cows right now: the game queues the request; the plugin says so.
  new_game();
  add_active(39, 1);
  r = click(&g_cow);
  check(g_desecrate_calls == 1 && g_queued.size() == 1 && g_queued[0].type == 2 && cow_active(1) && logged("QUEUED by the game") &&
            logged("has the Cow Level right now (type 1)"),
        "5: the cows in the timed zone: queued by the game (type 2), said");
  g_log.clear();
  click(&g_cow2);
  check(g_desecrate_calls == 1 && logged("Already done in this game") && logged("queued by the game, type 2"), "5: then: already done (queued)");

  // 6. The game's routine did nothing: said, as a warning.
  new_game();
  g_desecrate_ignores = true;
  click(&g_cow);
  check(g_desecrate_calls == 1 && g_update_calls == 1 && logged("W ") && logged("not in its lists afterwards"), "6: the routine changed nothing: said");

  // 7. No settings in force; settings without the cow zone: nothing called, said.
  new_game();
  g_no_config = true;
  click(&g_cow);
  check(g_desecrate_calls == 0 && logged("no terror zone settings in force"), "7: no settings in force: nothing");
  new_game();
  g_zones.erase(g_zones.begin() + 6);
  g_config.zones = g_zones.data();
  g_config.count = g_zones.size();
  click(&g_cow);
  check(g_desecrate_calls == 0 && logged("no zone that is the Cow Level alone") && logged("looked at 33 timed zones and 2 manual groups"),
        "7: settings without the cow zone: nothing, said");

  // 8. Not in Tristram: nothing, the rule not even asked.
  new_game();
  g_cow_path.room = &g_act3;
  click(&g_cow);
  check(g_desecrate_calls == 0 && g_may_calls == 0 && logged("level 78 (not Tristram"), "8: a cow in act 3: nothing");
  new_game();
  g_cow_path.room = nullptr;
  click(&g_cow);
  check(g_desecrate_calls == 0 && logged("could not be read"), "8: the cow's room not readable: nothing");

  // 9. Other objects: looked up, nothing else, no log. A use that did not operate anything: not even looked up.
  new_game();
  r = click(&g_chest);
  check(r == 0 && g_find_calls == 1 && g_desecrate_calls == 0 && g_log.empty(), "9: the exploding chest: looked up only, no log");
  new_game();
  r = on_use_object(g_fake_game, &g_player, 999, 0, 0);
  check(r == 1 && g_find_calls == 0 && g_log.empty(), "9: nothing operated (result 1): not looked up");
  new_game();
  g_unknown_result = 0;  // operated, but the object is gone afterwards
  r = on_use_object(g_fake_game, &g_player, 999, 0, 0);
  check(r == 0 && g_find_calls == 1 && g_desecrate_calls == 0 && g_log.empty(), "9: the object not found after the use: nothing");
  g_unknown_result = 1;
  new_game();
  g_monster.id = g_cow.id;  // a monster with the cow's id is not it: the lookup asks for an object
  g_cow.id = 5000;
  g_unknown_result = 0;
  r = on_use_object(g_fake_game, &g_player, g_monster.id, 0, 0);
  check(r == 0 && g_desecrate_calls == 0 && g_log.empty(), "9: a unit of another type with the id: nothing");
  g_unknown_result = 1;

  // 10. Used by a unit that is not a player.
  new_game();
  click(&g_cow, &g_monster);
  check(g_desecrate_calls == 0 && logged("not a player (type 1)"), "10: a monster: nothing");
  new_game();
  click(&g_cow, nullptr);
  check(g_desecrate_calls == 0 && logged("not a player (type -1)"), "10: no unit: nothing");

  // 11. Switched off, not bound, refused, unloaded: only the game's routine.
  new_game();
  g_enabled = false;
  r = click(&g_cow);
  check(r == 0 && g_original_calls == 1 && g_find_calls == 0 && g_desecrate_calls == 0 && g_log.empty(), "11: enabled = false: only the game's routine");
  g_enabled = true;
  for (int state : {0, -1, -2, 2}) {
    new_game();
    g_bound = state;
    r = click(&g_cow);
    check(r == 0 && g_original_calls == 1 && g_find_calls == 0 && g_desecrate_calls == 0 && g_log.empty(),
          "11: not bound / refused / off / unloaded: only the game's routine");
  }
  g_bound = 1;

  // 12. Busy (it cannot be: the game's routines called do not use objects - but should it): nothing.
  new_game();
  g_busy = 1;
  r = click(&g_cow);
  check(r == 0 && g_desecrate_calls == 0, "12: busy: the game's routine only");
  g_busy = 0;

  // 13. The game's lists not readable: nothing called.
  new_game();
  const uint64_t huge = 1u << 20;
  std::memcpy(g_fake_game + kGameActiveCount, &huge, 8);
  click(&g_cow);
  check(g_desecrate_calls == 0 && g_may_calls == 0 && logged("could not be read: nothing done"), "13: the lists not readable: nothing");

  // 14. Already terrorized on demand before the click (by something else than this plugin): already done. (The line is
  //     said once per game, keyed by the game's memory; nothing was said in this game yet.)
  new_game();
  g_said_done = nullptr;
  add_active(39, 2);
  click(&g_cow);
  check(g_desecrate_calls == 0 && g_may_calls == 0 && logged("Already done in this game"), "14: the cows already on demand: already done");

  // 15. A name that is not a plain ended name is left out.
  new_game();
  std::memset(g_player_name, 'A', 16);
  click(&g_cow);
  check(logged("player (Barbarian, class 4, unit id 1)"), "15: no ended name: the player without a name");
}

// --- part 4: the settings ----------------------------------------------------------------------------------------------
void part4() {
  std::printf("part 4: the settings file\n");
  struct {
    const char* text;
    int result;
    bool enabled;
  } cases[] = {
      {kDefaultToml, 0, true},
      {"enabled = false\n", 0, false},
      {"enabled=false", 0, false},
      {"  enabled = true   # on\r\n", 0, true},
      {"enabled = false # off\n", 0, false},
      {"# enabled = false\n", 1, true},
      {"", 1, true},
      {"enabled = yes\n", 2, true},
      {"enabled = falsey\n", 2, true},
      {"enabled = true x\n", 2, true},
      {"enabledx = false\n", 1, true},
      {"[terror-cows]\nenabled = false\n", 0, false},
  };
  for (const auto& c : cases) {
    bool enabled = true;
    const int r = parse_enabled(c.text, &enabled);
    char what[160];
    std::snprintf(what, sizeof(what), "settings \"%.40s\": result %d (expected %d), enabled %d (expected %d)", c.text, r, c.result, enabled, c.enabled);
    check(r == c.result && (r == 2 || enabled == c.enabled), what);
  }
  check(std::string(kDefaultToml).find("\nenabled = true\n") != std::string::npos, "the default settings text switches it on");
  // 0.1.1: the texts without the "test" wording, the version.
  const std::string description = kInfo.description, toml = kDefaultToml;
  check(std::string(kInfo.version) == "0.1.1", "the version is 0.1.1");
  check(description.rfind("Clicking the exploding cow in Tristram also terrorizes the Cow Level", 0) == 0 &&
            description.find("test") == std::string::npos && description.find("Test") == std::string::npos,
        "the description starts \"Clicking the exploding cow...\" and has no \"test\"");
  check(toml.rfind("# Terror Cows - settings. They are read when the game starts.\n", 0) == 0 && toml.find("test") == std::string::npos,
        "the settings text's first line is \"# Terror Cows - settings.\", no \"test\" in it");
}

}  // namespace

int main(int argc, char** argv) {
  g_test_log = sink;
  if (argc > 1) {
    HANDLE file = CreateFileA(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER size{};
    if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size)) {
      std::printf("cannot open %s\n", argv[1]);
      return 2;
    }
    g_image_size = static_cast<size_t>(size.QuadPart);
    g_image = static_cast<uint8_t*>(VirtualAlloc(nullptr, g_image_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    DWORD got = 0;
    size_t done = 0;
    while (g_image && done < g_image_size) {
      const DWORD chunk = static_cast<DWORD>(g_image_size - done > (1u << 30) ? (1u << 30) : g_image_size - done);
      if (!ReadFile(file, g_image + done, chunk, &got, nullptr) || !got) break;
      done += got;
    }
    CloseHandle(file);
    if (!g_image || done != g_image_size) {
      std::printf("cannot read %s\n", argv[1]);
      return 2;
    }
    rebase_pointers();
    part1();
  } else {
    std::printf("part 1 skipped (no image copy given)\n");
  }
  part2();
  part3();
  part4();
  std::printf("%d passed, %d failed\n", g_passed, g_failed);
  return g_failed ? 1 : 0;
}
