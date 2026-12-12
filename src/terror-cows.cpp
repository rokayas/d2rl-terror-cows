// Terror Cows - a D2RLoader plugin.
//
// When a player clicks the exploding cow in Tristram and it explodes as it always does, the Cow Level (the Moo Moo Farm,
// level 39) also becomes a terror zone for the rest of that game - asked of the game's own terror zone routine, the way
// the game's own on-demand terror items ask it, and only when the game's own rules allow terror zones in that game.
//
// How the game has it (read from its code, build 3.4.95041; offsets are from the game's image base):
//   - GameDesecrateZone(game, zone, type) +0x4885F0 terrorizes every level of a zone. Type 1 is the timed rotation,
//     type 2 is on demand (the item spell of SkillItem.cpp, and the game's own debug command). It first checks the
//     game's five rules (+0x488C70, below), then terrorizes each level of the zone; a level only ever replaces its own
//     earlier entry, so the timed zone of the moment stays as it is. Every 30 minutes the timed rotation removes the
//     type-1 levels only and terrorizes the next zone with type 1, so a type-2 level stays for the rest of the game. If
//     the rotation has the cows right now (type 1), the game queues the type-2 request and applies it when the
//     rotation moves on.
//   - The five rules (+0x488C70): the game's own Terror Zones option ([game+0x120]), not a classic game ([game+0x106]
//     != 1), the terror zone settings in force allow this version, difficulty and ladder/non-ladder (+0x35B5E0), the
//     game's quest record is ready (+0x5174F0), and the game's own record has Baal (quest 40) beaten - flag 0, 15 or
//     13 (+0x514FD0).
//   - The settings in force now: config = +0x35DB10(time(0), 0), as +0x35E370 gets them. The zone the plugin uses is
//     the one there whose levels are exactly one level, level 39 ("Act1-MooMooFarm" in the game's own data).
//   - The item spell (+0x580320) calls GameDesecrateZone(game, zone, 2) and then +0x4F22C0(game), which sends every
//     client of the game the list of terrorized levels (the players' terror display is built from it). Under D2RLoader
//     1.4.0 that call (+0x58041A), and the four calls of the timed rotation, go through a loader jump into D2RCore.dll,
//     whose wrapper calls the game's GameDesecrateZone and then updates the loader's own Herald bookkeeping. The plugin
//     calls exactly what the item spell's call leads to in the running game, so the loader's state stays as the game's.
//   - A player uses an object through +0x593630 (ObjMode.cpp): it finds the object near the player, checks the range,
//     runs the object's OperateFn and returns 0 exactly when that returned non-zero - for the exploding cow (object
//     250, OperateFn 30, +0x58DF00), when it exploded now (it explodes once).
//
// What the plugin does: it hooks +0x593630 through the loader. Convenient Cows hooks the cow's own routine +0x58DF00,
// one level further in; the loader cannot put two hooks on one routine, so the two plugins use different ones and work
// together in either load order (and each without the other). The game's routine always runs first and unchanged.
// Only when it has just exploded object 250, in level 38 (Tristram), used by a player, does the plugin - once per game -
// ask the game's own rule +0x488C70 and, if it allows, call what the item spell calls with the cow zone and type 2,
// then +0x4F22C0, as the item spell does. No rule is left out or changed; the monster levels are the game's.
//
// Every routine used is found by its bytes in the running game and checked against the others (the item spell's calls,
// the timed rotation's calls, the rule's calls). If one thing is not as expected the plugin hooks nothing and says so.
#include <D2RLPlugin/api.h>

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr D2RL::PluginInfo kInfo{
    .infoSize = D2RL::PluginInfoSize,
    .abiVersion = D2RL_PLUGIN_ABI_VERSION,
    .id = "terror-cows",
    .name = "Terror Cows",
    .version = "0.1.1",
    .author = "rokayas",
    .description = "Clicking the exploding cow in Tristram also terrorizes the Cow Level for the rest of the game, through the game's own terror zone routine and rules.",
    .flags = D2RL::PluginFlags::Server | D2RL::PluginFlags::NativeHooks,
};

// --- logging ---------------------------------------------------------------------------------------------------------
const D2RL::PluginContext* g_ctx = nullptr;

#ifdef TERROR_COWS_TEST
void (*g_test_log)(bool warn, const char* text) = nullptr;
// The test names the module an address is in (the copy's loader jump leads nowhere real).
const char* (*g_test_module_of)(const void* p) = nullptr;
#endif

void logf(bool warn, const char* format, ...) {
  char text[1600];
  va_list args;
  va_start(args, format);
  std::vsnprintf(text, sizeof(text), format, args);
  va_end(args);
#ifdef TERROR_COWS_TEST
  if (g_test_log) g_test_log(warn, text);
#endif
  if (!g_ctx) return;
  if (warn) g_ctx->LogWarn(text);
  else g_ctx->LogInfo(text);
}

// --- settings --------------------------------------------------------------------------------------------------------
constexpr char kDefaultToml[] =
    "# Terror Cows - settings. They are read when the game starts.\n"
    "\n"
    "# true  = when the exploding cow in Tristram is clicked and explodes, the Cow Level (Moo Moo Farm) also becomes a\n"
    "#         terror zone for the rest of that game, through the game's own terror zone routine - only where the game's\n"
    "#         own rules allow terror zones (the game's Terror Zones option on, not a classic game, Baal beaten on that\n"
    "#         difficulty). Single player and games this PC hosts. Once per game.\n"
    "# false = the plugin does nothing at all (nothing of the game is hooked).\n"
    "enabled = true\n";

std::atomic<bool> g_enabled{true};

// Reads "enabled = true|false" from the settings text. 0: read; 1: not in the text; 2: there but not understood.
int parse_enabled(const char* text, bool* enabled) {
  int found = 1;
  for (const char* line = text; line && *line;) {
    const char* end = std::strchr(line, '\n');
    const size_t length = end ? static_cast<size_t>(end - line) : std::strlen(line);
    const char* p = line;
    const char* const stop = line + length;
    while (p < stop && (*p == ' ' || *p == '\t')) ++p;
    if (stop - p >= 7 && std::strncmp(p, "enabled", 7) == 0) {
      p += 7;
      while (p < stop && (*p == ' ' || *p == '\t')) ++p;
      if (p < stop && *p == '=') {
        ++p;
        while (p < stop && (*p == ' ' || *p == '\t')) ++p;
        const char* value = p;
        while (p < stop && *p != ' ' && *p != '\t' && *p != '#' && *p != '\r') ++p;
        const size_t n = static_cast<size_t>(p - value);
        while (p < stop && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
        const bool rest_ok = p == stop || *p == '#';
        if (rest_ok && n == 4 && std::strncmp(value, "true", 4) == 0) {
          *enabled = true;
          found = 0;
        } else if (rest_ok && n == 5 && std::strncmp(value, "false", 5) == 0) {
          *enabled = false;
          found = 0;
        } else {
          found = 2;
        }
      }
    }
    line = end ? end + 1 : nullptr;
  }
  return found;
}

[[maybe_unused]] void load_config() {
  bool enabled = true;
  if (!g_ctx->EnsureConfig(kDefaultToml)) logf(true, "The settings file could not be written or found; the default (enabled = true) is used.");
  char text[4096];
  uint32_t needed = 0;
  if (!g_ctx->ReadConfig(text, sizeof(text) - 1, &needed)) {
    logf(true, "The settings file could not be read (it needs %u bytes); the default (enabled = true) is used.", needed);
  } else {
    text[sizeof(text) - 1] = 0;
    const int r = parse_enabled(text, &enabled);
    if (r == 1) logf(true, "The settings file has no \"enabled = true\" or \"enabled = false\" line; the default (enabled = true) is used.");
    if (r == 2) {
      enabled = true;
      logf(true, "Settings: \"enabled\" must be true or false; the default (enabled = true) is used.");
    }
  }
  g_enabled = enabled;
  logf(false, "Settings read: enabled = %s.", enabled ? "true" : "false");
}

// --- byte patterns and the game's image ------------------------------------------------------------------------------
struct Pattern {
  uint8_t byte[1024];
  bool fixed[1024];
  size_t size = 0;
};

Pattern parse(const char* text) {
  Pattern p;
  for (const char* c = text; *c && p.size < sizeof(p.byte);) {
    if (*c == ' ') {
      ++c;
      continue;
    }
    if (c[0] == '?') {
      p.byte[p.size] = 0;
      p.fixed[p.size++] = false;
    } else {
      const auto digit = [](char h) { return static_cast<uint8_t>(h <= '9' ? h - '0' : (h | 0x20) - 'a' + 10); };
      p.byte[p.size] = static_cast<uint8_t>(digit(c[0]) << 4 | digit(c[1]));
      p.fixed[p.size++] = true;
    }
    c += 2;
  }
  return p;
}

bool matches(const uint8_t* at, const Pattern& p) {
  for (size_t i = 0; i < p.size; ++i)
    if (p.fixed[i] && at[i] != p.byte[i]) return false;
  return true;
}

// Every place in [from, from + size) the pattern is at: how many, and the first two.
int find(const uint8_t* from, size_t size, const char* text, const uint8_t* first[2]) {
  const Pattern p = parse(text);
  int hits = 0;
  if (!p.size || size < p.size || !p.fixed[0]) return 0;
  const uint8_t* end = from + size - p.size;
  for (const uint8_t* at = from; at <= end; ++at) {
    at = static_cast<const uint8_t*>(std::memchr(at, p.byte[0], static_cast<size_t>(end - at) + 1));
    if (!at) break;
    if (!matches(at, p)) continue;
    if (hits < 2) first[hits] = at;
    ++hits;
  }
  return hits;
}

int32_t i32_at(const uint8_t* at) {
  int32_t v = 0;
  std::memcpy(&v, at, sizeof(v));
  return v;
}
// Where a `call rel32` / `jmp rel32` at `at` goes.
const uint8_t* target_of(const uint8_t* at) { return at + 5 + i32_at(at + 1); }

template <typename T>
T read(const void* base, size_t offset) {
  T v{};
  std::memcpy(&v, static_cast<const uint8_t*>(base) + offset, sizeof(v));
  return v;
}

struct Range {
  const uint8_t* from = nullptr;
  size_t size = 0;
  bool has(const void* q, size_t n = 1) const {
    const auto* p = static_cast<const uint8_t*>(q);
    return p >= from && n <= size && p <= from + size - n;
  }
};

// Whether every byte of [p, p + n) can be read now.
bool readable(const void* p, size_t n) {
  if (!p || !n) return false;
  const auto* at = static_cast<const uint8_t*>(p);
  const uint8_t* const end = at + n;
  if (end < at) return false;
  constexpr DWORD kRead = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  while (at < end) {
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(at, &info, sizeof(info)) || info.State != MEM_COMMIT || (info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 ||
        (info.Protect & kRead) == 0)
      return false;
    at = static_cast<const uint8_t*>(info.BaseAddress) + info.RegionSize;
  }
  return true;
}

// The game's image and its code (".text"), when all of it can be read.
bool code_of(uintptr_t base, Range* image, Range* text) {
  if (!base || !readable(reinterpret_cast<const void*>(base), sizeof(IMAGE_DOS_HEADER))) return false;
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + static_cast<uintptr_t>(dos->e_lfanew));
  if (!readable(nt, sizeof(*nt)) || nt->Signature != IMAGE_NT_SIGNATURE) return false;
  if (!readable(IMAGE_FIRST_SECTION(nt), nt->FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER))) return false;
  *image = Range{reinterpret_cast<const uint8_t*>(base), nt->OptionalHeader.SizeOfImage};
  const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
  for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
    if (std::memcmp(section->Name, ".text\0\0", 8) != 0) continue;
    *text = Range{reinterpret_cast<const uint8_t*>(base) + section->VirtualAddress, section->Misc.VirtualSize};
    return image->has(text->from, text->size) && text->size >= 0x100000 && readable(text->from, text->size);
  }
  return false;
}

// The file name of the module an address is in ("" when none).
void module_of(const void* p, char* out, size_t size) {
  out[0] = 0;
#ifdef TERROR_COWS_TEST
  if (g_test_module_of) {
    std::snprintf(out, size, "%s", g_test_module_of(p));
    return;
  }
#endif
  HMODULE module = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, static_cast<LPCWSTR>(p), &module) ||
      !module)
    return;
  wchar_t path[MAX_PATH] = L"";
  const DWORD n = GetModuleFileNameW(module, path, MAX_PATH);
  if (!n || n >= MAX_PATH) return;
  const wchar_t* name = path;
  for (const wchar_t* c = path; *c; ++c)
    if (*c == L'\\' || *c == L'/') name = c + 1;
  size_t i = 0;
  for (; name[i] && i + 1 < size; ++i) out[i] = name[i] < 0x80 ? static_cast<char>(name[i]) : '?';
  out[i] = 0;
}

bool same_name(const char* a, const char* b) {
  for (; *a && *b; ++a, ++b)
    if ((*a | 0x20) != (*b | 0x20)) return false;
  return *a == *b;
}

// --- what is looked for ----------------------------------------------------------------------------------------------
// +0x593630, a player uses an object (ObjMode.cpp), whole: the search for the object by id near the player, the range
// and state checks, the OperateFn table call (`call rbx`) and "0 when the OperateFn returned non-zero" (sete bpl). The
// unit's room routine is called at +0x36 (the player's) and +0x279 (the object's).
constexpr const char* kUseObject =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 60 4C 8B E9 33 ED 48 8B CA 48 "
    "89 6C 24 28 89 6C 24 24 45 8B E1 45 8B F0 4C 8B FA E8 ?? ?? ?? ?? 48 8B C8 4C 8D 44 24 24 48 8D 54 24 28 E8 ?? "
    "?? ?? ?? 8B FD 8B F5 39 6C 24 24 0F 86 5D 02 00 00 0F 1F 44 00 00 48 85 FF 75 6A 48 8B 4C 24 28 8B C6 48 8B 0C "
    "C1 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 74 41 0F 1F 00 48 85 FF 75 39 48 8B CB E8 ?? ?? ?? ?? 83 F8 02 75 1C 41 B8 "
    "12 0B 00 00 48 8D 15 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 41 3B C6 48 0F 44 FB 48 8B CB E8 ?? ?? ?? ?? 48 8B D8 "
    "48 85 C0 75 C2 FF C6 3B 74 24 24 72 9A 48 85 FF 0F 84 E9 01 00 00 41 B8 16 0B 00 00 48 8D 15 ?? ?? ?? ?? 48 8B "
    "CF E8 ?? ?? ?? ?? 41 0F B6 8D 06 01 00 00 8B D0 E8 ?? ?? ?? ?? 48 8B D8 48 85 C0 0F 84 B9 01 00 00 48 8B CF E8 "
    "?? ?? ?? ?? 83 F8 08 73 0A 48 8B CF E8 ?? ?? ?? ?? EB 0F 48 8D 4C 24 20 E8 ?? ?? ?? ?? 84 C0 74 01 CC 41 B8 1D "
    "0B 00 00 48 8D 15 ?? ?? ?? ?? 48 8B CF E8 ?? ?? ?? ?? 3D 31 02 00 00 0F 84 90 00 00 00 49 8B D7 48 8B CF E8 ?? "
    "?? ?? ?? 83 F8 32 0F 87 5F 01 00 00 48 8B CF E8 ?? ?? ?? ?? 85 C0 0F 84 4F 01 00 00 48 8B CF E8 ?? ?? ?? ?? 8B "
    "C0 40 38 AC 18 85 00 00 00 0F 84 37 01 00 00 BA 36 00 00 00 49 8B CF E8 ?? ?? ?? ?? 85 C0 0F 85 22 01 00 00 49 "
    "8B CF E8 ?? ?? ?? ?? 85 C0 0F 85 12 01 00 00 41 B8 28 0B 00 00 48 8D 15 ?? ?? ?? ?? 49 8B CF E8 ?? ?? ?? ?? 48 "
    "8B C8 E8 ?? ?? ?? ?? 48 85 C0 74 0D 80 BB 5E 01 00 00 19 0F 85 E3 00 00 00 40 38 AC 24 B0 00 00 00 74 19 41 B8 "
    "04 08 00 00 48 8B D7 49 8B CF E8 ?? ?? ?? ?? 85 C0 0F 85 C0 00 00 00 41 B8 2F 0B 00 00 48 8D 15 ?? ?? ?? ?? 49 "
    "8B CF E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 48 85 C0 74 1A 41 B8 2F 0B 00 00 48 8D 15 ?? ?? ?? ?? 48 8B C8 E8 "
    "?? ?? ?? ?? 41 3B C4 EB 04 41 83 FC FF 75 7E 48 8B CF E8 ?? ?? ?? ?? 0F B6 88 5E 01 00 00 80 F9 4B 72 09 BD 01 "
    "00 00 00 8B C5 EB 66 48 8D 1D ?? ?? ?? ?? 48 8B 1C CB 48 85 DB 74 E7 48 8B CF 4C 89 6C 24 30 48 89 7C 24 38 4C "
    "89 7C 24 40 E8 ?? ?? ?? ?? 48 8B D0 49 8B CD E8 ?? ?? ?? ?? 41 B8 03 0B 00 00 48 89 44 24 48 48 8D 15 ?? ?? ?? "
    "?? 48 8B CF E8 ?? ?? ?? ?? 48 8D 4C 24 30 89 44 24 50 FF D3 85 C0 40 0F 94 C5 8B C5 EB 05 B8 01 00 00 00 4C 8D "
    "5C 24 60 49 8B 5B 30 49 8B 6B 38 49 8B 73 40 49 8B E3 41 5F 41 5E 41 5D 41 5C 5F C3";
constexpr size_t kUseObjectPlayerRoom = 0x36, kUseObjectObjectRoom = 0x279;
constexpr size_t kUseObjectEntry = 15;  // three whole `mov [rsp+..], reg`, no relative instruction (shown to the loader)

// The item spell that terrorizes a zone on demand (+0x580320, SkillItem.cpp), from its start to "r14b = 1": the rule
// +0x488C70 (call at +0x6A), the manual zone of the item's group, then `mov r8b, 2` (+0xF1), the desecrate call (+0xFA)
// and the client update (+0x102).
constexpr const char* kItemSpell =
    "48 89 5C 24 18 48 89 6C 24 20 57 48 83 EC 60 49 8B F8 48 8B EA 48 8B D9 48 8D 15 ?? ?? ?? ?? 48 8B CF 41 B8 8A "
    "02 00 00 E8 ?? ?? ?? ?? 0F B6 8B 06 01 00 00 8B D0 E8 ?? ?? ?? ?? 48 85 C0 0F 84 BD 01 00 00 44 8B 88 A4 00 00 "
    "00 4C 8B C7 0F B6 8B 06 01 00 00 48 8B D5 E8 ?? ?? ?? ?? 8B F8 85 C0 0F 84 9A 01 00 00 48 8B CB E8 ?? ?? ?? ?? "
    "84 C0 0F 84 8A 01 00 00 48 89 74 24 70 4C 8D 44 24 20 33 F6 4C 89 74 24 78 48 8D 54 24 40 48 89 74 24 50 48 8B "
    "CB 48 89 74 24 48 48 89 74 24 30 48 89 74 24 28 48 C7 44 24 40 08 00 00 00 C7 44 24 58 00 00 80 3F 48 C7 44 24 "
    "20 08 00 00 00 C7 44 24 38 00 00 80 3F E8 ?? ?? ?? ?? 48 8B CD E8 ?? ?? ?? ?? 48 8B D0 4C 8D 4C 24 20 4C 8D 44 "
    "24 40 8B CF E8 ?? ?? ?? ?? 48 85 C0 75 05 45 32 F6 EB 19 41 B0 02 48 8B D0 48 8B CB E8 ?? ?? ?? ?? 48 8B CB E8 "
    "?? ?? ?? ?? 41 B6 01";
constexpr size_t kItemMay = 0x6A, kItemType = 0xF1, kItemDesecrate = 0xFA, kItemUpdate = 0x102;

// The timed rotation, as the game's broadcast handling applies it to each game (twice in the game, +0x405CC8 and
// +0x4074D8): remove type 1 (+0x05), the rule (+0x0D), `mov r8b, 1` (+0x2D), desecrate (+0x36), client update (+0x3E).
constexpr const char* kRotation =
    "B2 01 48 8B CB E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 48 85 FF 74 1C 80 7C 24 21 00 74 "
    "07 C6 83 CC A5 01 00 00 41 B0 01 48 8B D7 48 8B CB E8 ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ??";
constexpr size_t kRotationMay = 0x0D, kRotationDesecrate = 0x36, kRotationUpdate = 0x3E;

// +0x35E370, the terror zone settings for a version and difficulty: config = +0x35DB10(time(0) (+0x12), 0) (+0x1C).
constexpr const char* kConfigNow =
    "48 89 5C 24 08 57 48 83 EC 20 0F B6 F9 33 C9 48 63 DA E8 ?? ?? ?? ?? 33 D2 48 8B C8 E8 ?? ?? ?? ?? 4C 8B C0 48 "
    "85 C0 75 20 48 8D 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 33 C0 48 8B 5C 24 30 48 83 C4 20 5F C3";
constexpr size_t kConfigNowTime = 0x12, kConfigNowGet = 0x1C;

// +0x488C70, "may this game terrorize", whole: [game+0x120], [game+0x106] != 1, the settings (+0x30, with
// [game+0x106], [game+0x104], [game+0x108] != 0), the quest record ready (+0x3C), quest 40 flags 0 / 15 / 13 (+0x4F,
// +0x62, +0x75).
constexpr const char* kMayDesecrate =
    "40 53 48 83 EC 20 83 B9 20 01 00 00 00 48 8B D9 74 74 0F B6 89 06 01 00 00 80 F9 01 74 68 83 BB 08 01 00 00 00 "
    "0F B6 93 04 01 00 00 41 0F 95 C0 E8 ?? ?? ?? ?? 84 C0 74 4D 48 8B CB E8 ?? ?? ?? ?? 85 C0 74 41 45 33 C0 48 8B "
    "CB 41 8D 50 28 E8 ?? ?? ?? ?? 85 C0 75 26 8D 50 28 48 8B CB 44 8D 40 0F E8 ?? ?? ?? ?? 85 C0 75 13 8D 50 28 48 "
    "8B CB 44 8D 40 0D E8 ?? ?? ?? ?? 85 C0 74 08 B0 01 48 83 C4 20 5B C3 32 C0 48 83 C4 20 5B C3";
constexpr size_t kMaySettings = 0x30, kMayQuestReady = 0x3C, kMayFlag1 = 0x4F, kMayFlag2 = 0x62, kMayFlag3 = 0x75;

// +0x4F22C0, send the terrorized levels to every client of the game: for each client (+0x4040C0) run the sender.
constexpr const char* kUpdateClients = "45 33 C9 48 8D 15 ?? ?? ?? ?? 45 33 C0 E9 ?? ?? ?? ??";

// +0x48FE80, the server's unit lookup (game, unit type, unit id), whole.
constexpr const char* kFindUnit =
    "48 89 5C 24 08 48 89 74 24 18 57 48 83 EC 20 41 8B D8 8B F2 48 8B F9 48 85 C9 75 13 88 4C 24 38 48 8D 4C 24 38 "
    "E8 ?? ?? ?? ?? 84 C0 74 01 CC 83 FE 05 75 09 48 8D 87 30 36 00 00 EB 0D 44 8B C3 48 8B D7 8B CE E8 ?? ?? ?? ?? "
    "48 85 C0 74 19 48 8B 00 48 85 C0 74 11 39 58 08 74 0E 48 8B 80 58 01 00 00 48 85 C0 75 EF 33 C0 48 8B 5C 24 30 "
    "48 8B 74 24 40 48 83 C4 20 5F C3";

// +0x4885F0, GameDesecrateZone, its start: "type 0 is invalid", then the same rules as +0x488C70 (the settings call at
// +0x8D, the quest record call at +0x9D).
constexpr const char* kGameDesecrateZone =
    "40 55 53 41 57 48 8D AC 24 70 F9 FF FF 48 81 EC 90 07 00 00 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 60 06 00 00 "
    "44 88 44 24 30 48 8B DA 48 89 54 24 40 4C 8B F9 48 89 4C 24 38 45 84 C0 75 1D 48 8D 4C 24 31 44 88 44 24 31 E8 "
    "?? ?? ?? ?? 84 C0 0F 84 80 05 00 00 CC E9 ?? ?? ?? ?? 83 B9 20 01 00 00 00 0F 84 6D 05 00 00 0F B6 89 06 01 00 "
    "00 80 F9 01 0F 84 5D 05 00 00 41 83 BF 08 01 00 00 00 41 0F B6 97 04 01 00 00 41 0F 95 C0 E8 ?? ?? ?? ?? 84 C0 "
    "0F 84 3C 05 00 00 49 8B CF E8 ?? ?? ?? ?? 85 C0 0F 84 2C 05 00 00";
constexpr size_t kGdzSettings = 0x8D, kGdzQuestReady = 0x9D;

// What the calls above lead to, checked where they lead (not searched): time (the CRT's _time64, +0x12DE86C), the
// settings in force (+0x35DB10, its start), the rule's settings check (+0x35B5E0, whole), the quest record check
// (+0x5174F0, whole: [[game+0x21D8]+0x0C]) and the game's quest flag (+0x514FD0: the game's quest record at +0x21D8,
// "ready" +0x0C, flags +0x10, then on to the quest-state routine - the bytes Convenient Cows checks too).
constexpr const char* kTime = "40 53 48 83 EC 20 48 83 64 24 30 00 48 8B D9 48 8D 4C 24 30 FF 15 ?? ?? ?? ??";
constexpr const char* kConfigGet =
    "40 53 57 41 57 48 83 EC 30 48 89 6C 24 50 48 8B E9 4C 89 64 24 60 4C 8B E2 4C 89 74 24 68 4C 8B 35 ?? ?? ?? ?? 4D "
    "85 F6 75 0C E8 ?? ?? ?? ?? 4C 8B 35 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ??";
constexpr const char* kSettings =
    "40 53 48 83 EC 20 41 0F B6 D8 E8 ?? ?? ?? ?? 48 85 C0 74 09 84 DB 74 0D 80 38 00 75 0E 32 C0 48 83 C4 20 5B C3 80 "
    "78 01 00 74 F2 B0 01 48 83 C4 20 5B C3";
constexpr const char* kQuestReady =
    "40 53 48 83 EC 20 48 8B D9 48 85 C9 75 13 88 4C 24 30 48 8D 4C 24 30 E8 ?? ?? ?? ?? 84 C0 74 01 CC 48 8B 83 D8 21 "
    "00 00 48 85 C0 75 06 48 83 C4 20 5B C3 8B 40 0C 48 83 C4 20 5B C3";
constexpr const char* kGameFlag =
    "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B 99 D8 21 00 00 41 8B F8 8B F2 83 7B 0C 00 75 14 48 8D 4C 24 "
    "30 C6 44 24 30 00 E8 ?? ?? ?? ?? 84 C0 74 01 CC 48 8B 4B 10 44 8B C7 8B D6 48 8B 5C 24 38 48 8B 74 24 40 48 83 C4 "
    "20 5F E9";

// The cube's cow portal routine (+0x5DA2A0), whole, read only here (the same bytes Convenient Cows checks): its calls
// give the unit's room (+0x8D) and the room's level (+0xA1).
constexpr const char* kCowPortal =
    "48 89 5C 24 08 55 56 57 48 83 EC 50 48 8B FA 48 8B D9 BA 04 00 00 00 44 8D 42 07 E8 ?? ?? ?? ?? 85 C0 0F 85 48 01 00 00 "
    "80 BB 06 01 00 00 01 75 31 48 8B CF E8 ?? ?? ?? ?? 0F B6 8B 04 01 00 00 45 33 C0 48 8B 4C C8 40 41 8D 50 1A E8 ?? ?? ?? "
    "?? 85 C0 75 35 80 BB 06 01 00 00 01 0F 84 0E 01 00 00 48 8B CF E8 ?? ?? ?? ?? 0F B6 8B 04 01 00 00 45 33 C0 48 8B 4C C8 "
    "40 41 8D 50 28 E8 ?? ?? ?? ?? 85 C0 0F 84 E6 00 00 00 48 8B CF E8 ?? ?? ?? ?? 48 8B F0 48 85 C0 0F 84 D2 00 00 00 48 8B "
    "C8 E8 ?? ?? ?? ?? 83 F8 01 0F 85 C1 00 00 00 33 ED 48 8D 94 24 80 00 00 00 48 8B CF 48 89 AC 24 88 00 00 00 E8 ?? ?? ?? "
    "?? C7 44 24 38 64 00 00 00 48 8D 84 24 88 00 00 00 C7 44 24 30 04 00 00 00 44 8D 4D 03 48 89 44 24 28 4C 8D 84 24 80 00 "
    "00 00 48 8B D6 C7 44 24 20 00 04 00 00 48 8B CB E8 ?? ?? ?? ?? 4C 8B 84 24 88 00 00 00 4D 85 C0 74 5E 8B 84 24 84 00 00 "
    "00 48 8B D7 44 8B 8C 24 80 00 00 00 48 8B CB 89 6C 24 48 89 6C 24 40 C7 44 24 38 3C 00 00 00 48 89 6C 24 30 C7 44 24 28 "
    "27 00 00 00 89 44 24 20 E8 ?? ?? ?? ?? 85 C0 74 1F 8D 55 04 48 8B CB 44 8D 45 0B E8 ?? ?? ?? ?? 8D 45 01 48 8B 5C 24 70 "
    "48 83 C4 50 5F 5E 5D C3 BA 15 00 00 00 4C 8B C7 48 8B CF E8 ?? ?? ?? ?? 48 8B 5C 24 70 33 C0 48 83 C4 50 5F 5E 5D C3";
constexpr size_t kCowUnitRoom = 0x8D, kCowRoomLevel = 0xA1;

// Where each routine is in build 3.4.95041 - only to show the bytes there when something does not match.
struct Reference {
  const char* what;
  uint32_t rva;
};
constexpr Reference kReferences[] = {
    {"a player uses an object", 0x593630},  {"the item spell", 0x580320},         {"the timed rotation", 0x405CC8},
    {"the settings in force", 0x35E370},    {"the terror zone rule", 0x488C70},   {"the server's unit lookup", 0x48FE80},
    {"GameDesecrateZone", 0x4885F0},        {"the cube's cow portal routine", 0x5DA2A0},
};

// --- the game's data, as the routines above use it --------------------------------------------------------------------
constexpr size_t kUnitType = 0x00, kUnitClass = 0x04, kUnitId = 0x08, kUnitData = 0x10, kUnitPath = 0x38;
constexpr uint32_t kPlayer = 0, kObject = 2;
constexpr size_t kGameDifficulty = 0x104, kGameVersion = 0x106, kGameLadder = 0x108, kGameTerrorOption = 0x120;
constexpr size_t kGameActive = 0x5820, kGameActiveCount = 0x5828, kActiveSize = 0x90;
constexpr size_t kGameQueued = 0x7728, kGameQueuedCount = 0x7730, kQueuedSize = 0x790;
constexpr size_t kEntryLevel = 0x00, kEntryType = 0x8C;
constexpr size_t kGameReadSize = 0x7740;
constexpr size_t kConfigZones = 0x250, kConfigZoneCount = 0x258, kZoneSize = 0x3E8;
constexpr size_t kConfigGroups = 0x268, kConfigGroupCount = 0x270, kGroupSize = 0x20, kGroupId = 0x00, kGroupZones = 0x08,
                 kGroupZoneCount = 0x10;
constexpr size_t kConfigReadSize = 0x278;
constexpr size_t kZoneHash = 0x00, kZoneName = 0x04, kZoneNameSize = 0x7C, kZoneLevels = 0x88, kZoneLevelCount = 0x90;
constexpr size_t kLevelSize = 0x38, kLevelId = 0x00, kLevelWaypoint = 0x04;
constexpr uint32_t kEmptyZoneHash = 0x811C9DC5;
constexpr int32_t kExplodingCow = 250, kTristram = 38, kCowLevel = 39;
constexpr uint8_t kTypeTimed = 1, kTypeOnDemand = 2;
constexpr uint8_t kClassic = 1;
constexpr int32_t kBaalQuest = 40;
constexpr uint64_t kMaxList = 4096, kMaxGroups = 256;

using UseObjectFn = int32_t(__fastcall*)(void* game, void* player, uint64_t id, uint64_t arg4, uint64_t arg5);
using FindUnitFn = void*(__fastcall*)(void* game, uint32_t type, uint32_t id);
using UnitRoomFn = void*(__fastcall*)(void* unit);
using RoomLevelFn = int32_t(__fastcall*)(void* room);
using MayFn = uint8_t(__fastcall*)(void* game);
using SettingsFn = uint8_t(__fastcall*)(uint32_t version, uint32_t difficulty, uint32_t ladder);
using QuestReadyFn = int32_t(__fastcall*)(void* game);
using GameFlagFn = int32_t(__fastcall*)(void* game, int32_t quest, int32_t flag);
using TimeFn = int64_t(__fastcall*)(int64_t* out);
using ConfigFn = void*(__fastcall*)(int64_t now, uint8_t* changed);
using DesecrateFn = void(__fastcall*)(void* game, void* zone, uint32_t type);
using UpdateFn = void(__fastcall*)(void* game);

struct Game {
  const uint8_t* use_object = nullptr;  // hooked
  const uint8_t* item_spell = nullptr;
  const uint8_t* rotation[2] = {};
  int rotations = 0;
  const uint8_t* game_desecrate_zone = nullptr;
  const uint8_t* desecrate_target = nullptr;  // what the item spell's call leads to in the running game
  bool through_loader = false;                // a jump into D2RCore.dll (else the game's routine itself)
  uintptr_t loader_target = 0;                // where the loader's jump goes
  char loader_module[64] = "";
  uint32_t desecrate_calls = 0;               // calls in the game's code that lead to the same place
  FindUnitFn find_unit = nullptr;
  UnitRoomFn unit_room = nullptr;
  RoomLevelFn room_level = nullptr;
  MayFn may = nullptr;
  SettingsFn settings = nullptr;
  QuestReadyFn quest_ready = nullptr;
  GameFlagFn game_flag = nullptr;
  TimeFn time_now = nullptr;
  ConfigFn config = nullptr;
  DesecrateFn desecrate = nullptr;
  UpdateFn update = nullptr;
};
Game g_game;
std::atomic<int> g_bound{0};  // 0 not yet, 1 found and hooked, -1 not as expected (nothing hooked), -2 off, 2 unloaded
UseObjectFn g_original = nullptr;  // the game's routine behind the hook

// Finds everything, or says in `missing` what was not as expected (and in `reference` which routine to look at).
// Nothing of the game is touched.
bool locate(uintptr_t base, const char** missing, const char** reference) {
  Range image, text;
  *missing = nullptr;
  *reference = nullptr;
  g_game = Game{};
  if (!code_of(base, &image, &text)) {
    *missing = "the game's code (it cannot be read)";
    return false;
  }
  const auto one = [&](const char* pattern, const char* what) -> const uint8_t* {
    const uint8_t* at[2] = {};
    if (find(text.from, text.size, pattern, at) == 1) return at[0];
    if (!*missing) {
      *missing = what;
      *reference = what;
    }
    return nullptr;
  };
  const uint8_t* use = one(kUseObject, "a player uses an object");
  const uint8_t* item = one(kItemSpell, "the item spell");
  const uint8_t* config_now = one(kConfigNow, "the settings in force");
  const uint8_t* may = one(kMayDesecrate, "the terror zone rule");
  const uint8_t* find_unit = one(kFindUnit, "the server's unit lookup");
  const uint8_t* gdz = one(kGameDesecrateZone, "GameDesecrateZone");
  const uint8_t* cube = one(kCowPortal, "the cube's cow portal routine");
  if (*missing) return false;
  const uint8_t* rotation[2] = {};
  const int rotations = find(text.from, text.size, kRotation, rotation);
  if (rotations != 2) {
    *missing = rotations > 2 ? "the timed rotation (found more often than the game has it: twice)" : "the timed rotation (the game has it twice)";
    *reference = "the timed rotation";
    return false;
  }
  const auto in_code = [&](const uint8_t* p) { return text.has(p, 0x20); };
  const auto is = [&](const uint8_t* at, const char* pattern) {
    const Pattern p = parse(pattern);
    return in_code(at) && text.has(at, p.size) && matches(at, p);
  };
  // The item spell's calls: the rule must be the one found; the client update must be the routine expected.
  const uint8_t* desecrate = target_of(item + kItemDesecrate);
  const uint8_t* update = target_of(item + kItemUpdate);
  if (target_of(item + kItemMay) != may) {
    *missing = "the item spell's rule (it calls another routine than the terror zone rule found)";
    return false;
  }
  if (!is(update, kUpdateClients)) {
    *missing = "the item spell's client update (+0x4F22C0 in this build)";
    return false;
  }
  // The timed rotation must call the same three.
  for (int i = 0; i < rotations; ++i) {
    if (target_of(rotation[i] + kRotationMay) != may || target_of(rotation[i] + kRotationDesecrate) != desecrate ||
        target_of(rotation[i] + kRotationUpdate) != update) {
      *missing = "the timed rotation (its calls do not lead where the item spell's lead)";
      return false;
    }
  }
  // What the item spell's call leads to: the game's routine itself, or a loader jump (jmp [slot]) into D2RCore.dll.
  bool through_loader = false;
  uintptr_t loader_target = 0;
  char module[64] = "";
  if (desecrate != gdz) {
    if (!image.has(desecrate, 6) || !readable(desecrate, 6) || desecrate[0] != 0xFF || desecrate[1] != 0x25) {
      *missing = "the item spell's call of GameDesecrateZone (it leads neither to the routine nor to a loader jump)";
      return false;
    }
    const uint8_t* slot = desecrate + 6 + i32_at(desecrate + 2);
    if (!image.has(slot, 8) || !readable(slot, 8)) {
      *missing = "the item spell's call of GameDesecrateZone (the loader jump's address cannot be read)";
      return false;
    }
    loader_target = read<uintptr_t>(slot, 0);
    module_of(reinterpret_cast<const void*>(loader_target), module, sizeof(module));
    if (!loader_target || !same_name(module, "D2RCore.dll")) {
      *missing = "the item spell's call of GameDesecrateZone (the loader jump does not lead into D2RCore.dll)";
      return false;
    }
    through_loader = true;
  }
  // The rule's calls, and GameDesecrateZone's own copies of the same two.
  const uint8_t* settings = target_of(may + kMaySettings);
  const uint8_t* quest_ready = target_of(may + kMayQuestReady);
  const uint8_t* flag = target_of(may + kMayFlag1);
  if (target_of(may + kMayFlag2) != flag || target_of(may + kMayFlag3) != flag || !is(settings, kSettings) || !is(quest_ready, kQuestReady) ||
      !is(flag, kGameFlag)) {
    *missing = "the terror zone rule's calls (they do not lead to the settings check, the quest record check and the game's quest flag)";
    return false;
  }
  if (target_of(gdz + kGdzSettings) != settings || target_of(gdz + kGdzQuestReady) != quest_ready) {
    *missing = "GameDesecrateZone's own rule (it calls other routines than the terror zone rule)";
    return false;
  }
  // The settings in force.
  const uint8_t* time_now = target_of(config_now + kConfigNowTime);
  const uint8_t* config = target_of(config_now + kConfigNowGet);
  if (!is(time_now, kTime) || !is(config, kConfigGet)) {
    *missing = "the settings in force (its calls do not lead to time and the settings lookup)";
    return false;
  }
  // The unit's room: the same routine for the player and the object in +0x593630, and in the cube's routine.
  const uint8_t* unit_room = target_of(use + kUseObjectObjectRoom);
  const uint8_t* room_level = target_of(cube + kCowRoomLevel);
  if (target_of(use + kUseObjectPlayerRoom) != unit_room || target_of(cube + kCowUnitRoom) != unit_room || !in_code(unit_room) ||
      !in_code(room_level)) {
    *missing = "the unit's room routine (+0x593630 and the cube's routine do not use the same one)";
    return false;
  }
  // How many calls in the game's code lead to the same place (for the log; the game has five).
  uint32_t calls = 0;
  for (const uint8_t* at = text.from; at + 5 <= text.from + text.size; ++at) {
    at = static_cast<const uint8_t*>(std::memchr(at, 0xE8, static_cast<size_t>(text.from + text.size - 5 - at) + 1));
    if (!at) break;
    if (target_of(at) == desecrate) ++calls;
  }
  g_game.use_object = use;
  g_game.item_spell = item;
  g_game.rotation[0] = rotation[0];
  g_game.rotation[1] = rotations > 1 ? rotation[1] : nullptr;
  g_game.rotations = rotations;
  g_game.game_desecrate_zone = gdz;
  g_game.desecrate_target = desecrate;
  g_game.through_loader = through_loader;
  g_game.loader_target = loader_target;
  std::snprintf(g_game.loader_module, sizeof(g_game.loader_module), "%s", module);
  g_game.desecrate_calls = calls;
  g_game.find_unit = reinterpret_cast<FindUnitFn>(const_cast<uint8_t*>(find_unit));
  g_game.unit_room = reinterpret_cast<UnitRoomFn>(const_cast<uint8_t*>(unit_room));
  g_game.room_level = reinterpret_cast<RoomLevelFn>(const_cast<uint8_t*>(room_level));
  g_game.may = reinterpret_cast<MayFn>(const_cast<uint8_t*>(may));
  g_game.settings = reinterpret_cast<SettingsFn>(const_cast<uint8_t*>(settings));
  g_game.quest_ready = reinterpret_cast<QuestReadyFn>(const_cast<uint8_t*>(quest_ready));
  g_game.game_flag = reinterpret_cast<GameFlagFn>(const_cast<uint8_t*>(flag));
  g_game.time_now = reinterpret_cast<TimeFn>(const_cast<uint8_t*>(time_now));
  g_game.config = reinterpret_cast<ConfigFn>(const_cast<uint8_t*>(config));
  g_game.desecrate = reinterpret_cast<DesecrateFn>(const_cast<uint8_t*>(desecrate));
  g_game.update = reinterpret_cast<UpdateFn>(const_cast<uint8_t*>(update));
  return true;
}

// "48 89 5C ..." - the first bytes at a routine's place in build 3.4.95041, for the log when it did not match.
void bytes_at(uintptr_t base, const char* what, char* out, size_t size) {
  out[0] = 0;
  if (!what) return;
  for (const Reference& r : kReferences) {
    if (std::strcmp(r.what, what) != 0) continue;
    const auto* at = reinterpret_cast<const uint8_t*>(base + r.rva);
    if (!readable(at, 32)) return;
    size_t n = static_cast<size_t>(std::snprintf(out, size, " The bytes at +0x%X now:", r.rva));
    for (int i = 0; i < 32 && n + 4 < size; ++i) n += static_cast<size_t>(std::snprintf(out + n, size - n, " %02X", at[i]));
    return;
  }
}

// --- the game's lists and settings, read ------------------------------------------------------------------------------
// The cow level in the game's lists of terrorized levels (active, queued): its type there (0 when not there), and the
// active levels for the log.
struct CowState {
  bool readable = false;
  uint8_t active_type = 0, queued_type = 0;
  uint64_t active_count = 0, queued_count = 0;
  int32_t levels[24] = {};
  int listed = 0;
};

CowState cow_state(const void* game) {
  CowState s;
  if (!readable(game, kGameReadSize)) return s;
  const auto* active = read<const uint8_t*>(game, kGameActive);
  const uint64_t active_count = read<uint64_t>(game, kGameActiveCount);
  const auto* queued = read<const uint8_t*>(game, kGameQueued);
  const uint64_t queued_count = read<uint64_t>(game, kGameQueuedCount);
  if (active_count > kMaxList || queued_count > kMaxList) return s;
  if (active_count && !readable(active, active_count * kActiveSize)) return s;
  if (queued_count && !readable(queued, queued_count * kQueuedSize)) return s;
  s.readable = true;
  s.active_count = active_count;
  s.queued_count = queued_count;
  for (uint64_t i = 0; i < active_count; ++i) {
    const uint8_t* e = active + i * kActiveSize;
    const int32_t level = read<int32_t>(e, kEntryLevel);
    if (s.listed < static_cast<int>(sizeof(s.levels) / sizeof(s.levels[0]))) s.levels[s.listed++] = level;
    if (level == kCowLevel) s.active_type = read<uint8_t>(e, kEntryType);
  }
  for (uint64_t i = 0; i < queued_count; ++i) {
    const uint8_t* e = queued + i * kQueuedSize;
    if (read<int32_t>(e, kEntryLevel) == kCowLevel) s.queued_type = read<uint8_t>(e, kEntryType);
  }
  return s;
}

// "3 (17, 18, 19)"
void describe_levels(const CowState& s, char* out, size_t size) {
  size_t n = static_cast<size_t>(std::snprintf(out, size, "%llu", static_cast<unsigned long long>(s.active_count)));
  for (int i = 0; i < s.listed && n + 16 < size; ++i)
    n += static_cast<size_t>(std::snprintf(out + n, size - n, "%s%d", i ? ", " : " (", s.levels[i]));
  if (s.listed && n + 6 < size) n += static_cast<size_t>(std::snprintf(out + n, size - n, "%s)", static_cast<uint64_t>(s.listed) < s.active_count ? ", ..." : ""));
}

struct CowZone {
  const uint8_t* zone = nullptr;
  bool manual = false;   // found in the manual groups (else in the timed zones)
  uint64_t index = 0;    // its place there
  int32_t group = 0;     // the manual group's id
  int32_t waypoint = 0;  // the level's waypoint level
  uint64_t zones = 0, groups = 0;  // how many were looked at
  char name[kZoneNameSize + 1] = "";
  const char* why = "";
};

// The one-level zone of level 39 in a list of zones; nullptr when there is none (or the list cannot be read).
const uint8_t* cow_zone_in(const uint8_t* zones, uint64_t count, uint64_t* index) {
  if (!count || count > kMaxList || !readable(zones, count * kZoneSize)) return nullptr;
  for (uint64_t i = 0; i < count; ++i) {
    const uint8_t* zone = zones + i * kZoneSize;
    const auto* levels = read<const uint8_t*>(zone, kZoneLevels);
    if (read<uint64_t>(zone, kZoneLevelCount) != 1 || !readable(levels, kLevelSize)) continue;
    if (read<int32_t>(levels, kLevelId) != kCowLevel || read<uint32_t>(zone, kZoneHash) == kEmptyZoneHash) continue;
    *index = i;
    return zone;
  }
  return nullptr;
}

// The zone to use from the settings in force: first in the timed zones, then in the manual groups.
CowZone find_cow_zone(const uint8_t* config) {
  CowZone z;
  if (!readable(config, kConfigReadSize)) {
    z.why = "the terror zone settings in force could not be read";
    return z;
  }
  const auto* zones = read<const uint8_t*>(config, kConfigZones);
  z.zones = read<uint64_t>(config, kConfigZoneCount);
  z.zone = cow_zone_in(zones, z.zones, &z.index);
  if (!z.zone) {
    const auto* groups = read<const uint8_t*>(config, kConfigGroups);
    z.groups = read<uint64_t>(config, kConfigGroupCount);
    if (z.groups && z.groups <= kMaxGroups && readable(groups, z.groups * kGroupSize)) {
      for (uint64_t g = 0; g < z.groups && !z.zone; ++g) {
        const uint8_t* group = groups + g * kGroupSize;
        z.zone = cow_zone_in(read<const uint8_t*>(group, kGroupZones), read<uint64_t>(group, kGroupZoneCount), &z.index);
        if (z.zone) {
          z.manual = true;
          z.group = read<int32_t>(group, kGroupId);
        }
      }
    }
  }
  if (!z.zone) {
    z.why = "the terror zone settings in force have no zone that is the Cow Level alone (one level, level 39)";
    return z;
  }
  z.waypoint = read<int32_t>(read<const uint8_t*>(z.zone, kZoneLevels), kLevelWaypoint);
  size_t n = 0;
  while (n < kZoneNameSize && z.zone[kZoneName + n] >= 0x20 && z.zone[kZoneName + n] < 0x7F) ++n;
  if (n && n < kZoneNameSize && z.zone[kZoneName + n] == 0) {
    std::memcpy(z.name, z.zone + kZoneName, n);
    z.name[n] = 0;
  } else {
    std::snprintf(z.name, sizeof(z.name), "(id %08X)", read<uint32_t>(z.zone, kZoneHash));
  }
  return z;
}

const char* version_name(uint8_t v) { return v == 1 ? "classic" : v == 2 ? "expansion" : v == 3 ? "Reign of the Warlock" : "unknown version"; }
const char* difficulty_name(uint8_t d) { return d == 0 ? "Normal" : d == 1 ? "Nightmare" : d == 2 ? "Hell" : "?"; }

// Which of the game's five rules said no - read the way +0x488C70 reads them, in its order.
const char* why_not(void* game) {
  if (read<int32_t>(game, kGameTerrorOption) == 0) return "terror zones are switched off for this game (the game's own Terror Zones option)";
  const uint8_t version = read<uint8_t>(game, kGameVersion);
  if (version == kClassic) return "this is a classic game; the game has terror zones only in expansion games";
  const uint8_t difficulty = read<uint8_t>(game, kGameDifficulty);
  const bool ladder = read<int32_t>(game, kGameLadder) != 0;
  if (!g_game.settings(version, difficulty, ladder ? 1u : 0u))
    return ladder ? "the game's terror zone settings in force do not allow terror zones for this game version and difficulty in a ladder game"
                  : "the game's terror zone settings in force do not allow terror zones for this game version and difficulty in a non-ladder game";
  if (!g_game.quest_ready(game)) return "the game's quest record is not ready yet";
  if (!g_game.game_flag(game, kBaalQuest, 0) && !g_game.game_flag(game, kBaalQuest, 15) && !g_game.game_flag(game, kBaalQuest, 13))
    return "the game's own record does not show Baal (Eve of Destruction, quest 40) beaten on this difficulty";
  return "the game's rule said no (none of its five conditions could be named)";
}

// --- the server's thread: a player used an object -----------------------------------------------------------------------
bool unit_ok(const void* unit) { return unit && readable(unit, kUnitPath + 8); }

// An object's room, as the game asks for a unit's room - only when its position can be read.
void* object_room(void* object) {
  const void* path = read<const void*>(object, kUnitPath);
  if (!path || !readable(path, 0x18)) return nullptr;
  void* room = g_game.unit_room(object);
  return room && readable(room, 0x20) ? room : nullptr;
}

const char* class_name(uint32_t c) {
  static const char* const names[] = {"Amazon", "Sorceress", "Necromancer", "Paladin", "Barbarian", "Druid", "Assassin"};
  return c < sizeof(names) / sizeof(names[0]) ? names[c] : "a character";
}

// "'Name' (Barbarian, class 4, unit id 1)" - the name only when the player's data begins with a plain, ended name.
void describe_player(void* unit, char* out, size_t size) {
  char name[20] = "";
  const void* data = read<const void*>(unit, kUnitData);
  if (data && readable(data, 16)) {
    const auto* text = static_cast<const uint8_t*>(data);
    size_t n = 0;
    while (n < 16 && text[n] >= 0x20 && text[n] != 0x7F) ++n;
    if (n >= 2 && n < 16 && text[n] == 0) {
      name[0] = '\'';
      std::memcpy(name + 1, text, n);
      name[n + 1] = '\'';
      name[n + 2] = ' ';
      name[n + 3] = 0;
    }
  }
  const uint32_t c = read<uint32_t>(unit, kUnitClass);
  std::snprintf(out, size, "%s(%s, class %u, unit id %u)", name, class_name(c), c, read<uint32_t>(unit, kUnitId));
}

std::atomic<unsigned> g_clicks{0}, g_terrorized{0}, g_lines{0};
std::atomic<int> g_busy{0};
std::atomic<const void*> g_said_done{nullptr};  // the game "already done in this game" was last said for
constexpr unsigned kMaxLines = 400;            // log lines about clicks in one session

bool may_log() { return ++g_lines <= kMaxLines; }

// The exploding cow (object 250) the player has just used successfully, or nullptr. Read after the game's routine.
void* cow_of(void* game, uint32_t id) {
  if (!game) return nullptr;
  void* unit = g_game.find_unit(game, kObject, id);
  if (!unit_ok(unit) || read<uint32_t>(unit, kUnitType) != kObject || read<int32_t>(unit, kUnitClass) != kExplodingCow) return nullptr;
  return unit;
}

// After the game's routine exploded the cow just now: once per game, the cow zone terrorized as the item spell does it.
void after_cow(void* game, void* player, void* cow) {
  const unsigned n = ++g_clicks;
  const uint32_t cow_id = read<uint32_t>(cow, kUnitId);
  void* room = object_room(cow);
  const int32_t level = room ? g_game.room_level(room) : -1;
  if (level != kTristram) {
    if (may_log())
      logf(false, "Cow click #%u: an exploding cow (object id %u) exploded in level %d (not Tristram, level 38)%s: the plugin does nothing there.", n,
           cow_id, level, room ? "" : " - or its room could not be read");
    return;
  }
  if (!unit_ok(player) || read<uint32_t>(player, kUnitType) != kPlayer) {
    if (may_log())
      logf(false, "Cow click #%u: the cow (object id %u) exploded in Tristram, used by a unit that is not a player (type %d): nothing.", n, cow_id,
           unit_ok(player) ? static_cast<int>(read<uint32_t>(player, kUnitType)) : -1);
    return;
  }
  char who[120];
  describe_player(player, who, sizeof(who));
  if (!readable(game, kGameReadSize)) {
    if (may_log()) logf(true, "Cow click #%u: the cow (object id %u) exploded in Tristram, used by player %s; the game could not be read: nothing.", n, cow_id, who);
    return;
  }
  const uint8_t version = read<uint8_t>(game, kGameVersion), difficulty = read<uint8_t>(game, kGameDifficulty);
  char head[300];
  std::snprintf(head, sizeof(head), "Cow click #%u: the cow (object id %u) exploded in Tristram, used by player %s; %s, %s game", n, cow_id, who,
                difficulty_name(difficulty), version_name(version));
  const CowState before = cow_state(game);
  if (!before.readable) {
    if (may_log()) logf(true, "%s. The game's lists of terrorized levels could not be read: nothing done.", head);
    return;
  }
  // Once per game: the game's own lists say whether the cows are terrorized on demand in this game already.
  if (before.active_type == kTypeOnDemand || before.queued_type == kTypeOnDemand) {
    if (g_said_done.exchange(game) != game && may_log())
      logf(false, "%s. Already done in this game: the Cow Level is terrorized on demand here (%s, type 2). Nothing more (said once per game).", head,
           before.active_type == kTypeOnDemand ? "active" : "queued by the game");
    return;
  }
  // Not done in this game yet (a game in the same memory as an earlier one starts here).
  g_said_done = nullptr;
  // The game's own rule, as the item spell asks it.
  if (!g_game.may(game)) {
    if (may_log()) logf(false, "%s. Not terrorized: %s. (The game's rule +0x488C70 said no; nothing was changed.)", head, why_not(game));
    return;
  }
  // The settings in force now, and the cow zone in them.
  const int64_t now = g_game.time_now(nullptr);
  const auto* config = static_cast<const uint8_t*>(g_game.config(now, nullptr));
  if (!config) {
    if (may_log()) logf(true, "%s. Not terrorized: the game has no terror zone settings in force for this time. Nothing was changed.", head);
    return;
  }
  const CowZone zone = find_cow_zone(config);
  if (!zone.zone) {
    if (may_log())
      logf(true, "%s. Not terrorized: %s (looked at %llu timed zones and %llu manual groups). Nothing was changed.", head, zone.why,
           static_cast<unsigned long long>(zone.zones), static_cast<unsigned long long>(zone.groups));
    return;
  }
  char was[200];
  describe_levels(before, was, sizeof(was));
  // As the item spell: what its call leads to, with the zone and type 2; then the clients are told.
  g_game.desecrate(game, const_cast<uint8_t*>(zone.zone), kTypeOnDemand);
  g_game.update(game);
  const CowState after = cow_state(game);
  char is[200];
  describe_levels(after, is, sizeof(is));
  char where[96];
  if (zone.manual)
    std::snprintf(where, sizeof(where), "manual group %d, zone %llu", zone.group, static_cast<unsigned long long>(zone.index));
  else
    std::snprintf(where, sizeof(where), "timed zone %llu of %llu", static_cast<unsigned long long>(zone.index), static_cast<unsigned long long>(zone.zones));
  if (after.readable && after.active_type == kTypeOnDemand) {
    ++g_terrorized;
    g_said_done = nullptr;
    if (may_log())
      logf(false, "%s. TERRORIZED for the rest of this game: zone '%s' (%s of the settings in force), level 39 (Moo Moo Farm, waypoint level %d), "
           "type 2 (on demand, as the game's own terror items), through the call the item spell makes; the clients were sent the update. "
           "Terrorized levels before: %s; after: %s. (Terrorized this session: %u.)",
           head, zone.name, where, zone.waypoint, was, is, g_terrorized.load());
  } else if (after.readable && after.queued_type == kTypeOnDemand) {
    ++g_terrorized;
    g_said_done = nullptr;
    if (may_log())
      logf(false, "%s. QUEUED by the game: the timed rotation has the Cow Level right now (type %u), so the game keeps this on-demand request "
           "(zone '%s', %s, type 2) and applies it when the rotation moves on - the cows stay terrorized for the rest of the game. "
           "Terrorized levels: %s.",
           head, after.active_type, zone.name, where, is);
  } else {
    if (may_log())
      logf(true, "%s. The game's routine was called (zone '%s', %s, type 2) but the Cow Level is not in its lists afterwards%s (it checks the same "
           "rules again inside). Terrorized levels before: %s; after: %s.",
           head, zone.name, where, after.readable ? "" : " (they could not be read)", was, is);
  }
}

int32_t use_object(void* game, void* player, uint64_t id, uint64_t arg4, uint64_t arg5) {
  const int32_t result = g_original(game, player, id, arg4, arg5);
  // 0: the object's OperateFn ran and returned non-zero - for the exploding cow, it exploded just now.
  if (result == 0 && g_bound.load() == 1 && g_enabled.load()) {
    void* cow = cow_of(game, static_cast<uint32_t>(id));
    if (cow && g_busy.exchange(1) == 0) {
      after_cow(game, player, cow);
      g_busy = 0;
    }
  }
  return result;
}

int32_t __fastcall on_use_object(void* game, void* player, uint64_t id, uint64_t arg4, uint64_t arg5) noexcept {
  return use_object(game, player, id, arg4, arg5);
}

// Runs once, beside the game's start-up: the routines found, then the hook put in. Says what came of it.
[[maybe_unused]] DWORD WINAPI bind(void*) {
  const D2RL::PluginContext* context = g_ctx;
  const uintptr_t base = context ? context->exeBase : 0;
  const char* missing = nullptr;
  const char* reference = nullptr;
  if (!locate(base, &missing, &reference)) {
    char bytes[200];
    bytes_at(base, reference, bytes, sizeof(bytes));
    logf(true, "Not found the way expected in this game build: %s.%s Nothing of the game was touched: the cow explodes as the game has it and the "
         "Cow Level is not terrorized by this plugin.", missing, bytes);
    g_bound = -1;
    return 0;
  }
  const auto rva = [&](const void* p) { return static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(p) - base); };
  // The loader puts the hook in, shown the routine's first whole instructions as they are now (it refuses bytes that
  // changed, which is the case when another plugin hooked this routine first).
  uint8_t entry[kUseObjectEntry];
  std::memcpy(entry, g_game.use_object, sizeof(entry));
  if (!context->InstallInlineHook(rva(g_game.use_object), entry, static_cast<uint32_t>(sizeof(entry)), static_cast<UseObjectFn>(&on_use_object),
                                  &g_original) ||
      !g_original) {
    logf(true, "The loader did not put the hook on the routine a player uses objects through (+0x%llX) - another plugin may have it. Nothing of the "
         "game was changed: the cow explodes as the game has it and the Cow Level is not terrorized by this plugin.", rva(g_game.use_object));
    g_bound = -1;
    return 0;
  }
  g_bound = 1;
  char target[200];
  if (g_game.through_loader)
    std::snprintf(target, sizeof(target), "+0x%llX, a loader jump into %s (to %s+0x%llX), which wraps GameDesecrateZone +0x%llX", rva(g_game.desecrate_target),
                  g_game.loader_module, g_game.loader_module,
                  static_cast<unsigned long long>(g_game.loader_target - reinterpret_cast<uintptr_t>(GetModuleHandleA(g_game.loader_module))),
                  rva(g_game.game_desecrate_zone));
  else
    std::snprintf(target, sizeof(target), "+0x%llX, the game's GameDesecrateZone itself", rva(g_game.desecrate_target));
  char rotations[64];
  if (g_game.rotation[1])
    std::snprintf(rotations, sizeof(rotations), "+0x%llX, +0x%llX", rva(g_game.rotation[0]), rva(g_game.rotation[1]));
  else
    std::snprintf(rotations, sizeof(rotations), "+0x%llX", rva(g_game.rotation[0]));
  logf(false,
       "Ready: the routine a player uses objects through +0x%llX is hooked (the exploding cow's own routine is left to Convenient Cows or the game). "
       "The item spell +0x%llX gives what is used, as it uses it: the rule +0x%llX (its parts: settings +0x%llX, quest record +0x%llX, the game's quest "
       "flag +0x%llX), the terrorize call leading to %s - %u calls in the game lead there, the timed rotation's %d among them (%s) - with type 2, "
       "then the client update +0x%llX. The settings in force: time +0x%llX, settings +0x%llX. Unit lookup +0x%llX, unit's room +0x%llX, room's "
       "level +0x%llX. Watching: object 250 in level 38, used by a player; once per game.",
       rva(g_game.use_object), rva(g_game.item_spell), rva(reinterpret_cast<const void*>(g_game.may)), rva(reinterpret_cast<const void*>(g_game.settings)),
       rva(reinterpret_cast<const void*>(g_game.quest_ready)), rva(reinterpret_cast<const void*>(g_game.game_flag)), target, g_game.desecrate_calls,
       g_game.rotations, rotations,
       rva(reinterpret_cast<const void*>(g_game.update)), rva(reinterpret_cast<const void*>(g_game.time_now)),
       rva(reinterpret_cast<const void*>(g_game.config)), rva(reinterpret_cast<const void*>(g_game.find_unit)),
       rva(reinterpret_cast<const void*>(g_game.unit_room)), rva(reinterpret_cast<const void*>(g_game.room_level)));
  return 0;
}

[[maybe_unused]] HANDLE g_binder = nullptr;

}  // namespace

#ifndef TERROR_COWS_TEST
D2RL_PLUGIN_EXPORT auto D2RLoaderGetPluginInfo() noexcept -> const D2RL::PluginInfo* { return &kInfo; }

D2RL_PLUGIN_EXPORT auto D2RLoaderLoadPlugin(const D2RL::PluginContext* context) noexcept -> bool {
  if (!context) return false;
  g_ctx = context;
  load_config();
  if (!g_enabled.load()) {
    g_bound = -2;
    logf(false, "Switched off in the settings (enabled = false): nothing of the game is hooked; the cow and the terror zones are the game's own.");
    return true;
  }
  g_binder = CreateThread(nullptr, 0, bind, nullptr, 0, nullptr);
  if (!g_binder) bind(nullptr);
  return true;
}

D2RL_PLUGIN_EXPORT void D2RLoaderUnloadPlugin() noexcept {
  if (g_binder) {
    WaitForSingleObject(g_binder, 5000);
    CloseHandle(g_binder);
    g_binder = nullptr;
  }
  // The hook stays the loader's; from here on it hands every call to the game's own routine.
  if (g_bound.load() == 1) g_bound = 2;
  g_ctx = nullptr;
}
#endif
