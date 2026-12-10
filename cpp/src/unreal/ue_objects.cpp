// SPDX-License-Identifier: MIT
#include <cameraunlock/unreal/ue_objects.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <cameraunlock/memory/word_scan.h>

namespace cameraunlock::unreal {

using memory::ForEachQword;
using memory::Memory;
using memory::ModuleMap;
using memory::PlausiblePtr;

namespace {

constexpr std::int32_t kMinObjects = 0x400;
// How many of an array's first slots are checked for objects that name their own slot.
constexpr std::int32_t kProbeSlots = 512;
// The longest chain of outers a path name is made from.
constexpr std::size_t kMaxOuters = 32;
// UObjectBase is 0x28 bytes, or 0x30 with case-preserving names.
constexpr std::size_t kHeaderSpan = 0x30;
// How many objects at the head of the array the class and name are read off.
constexpr std::size_t kHeaderSample = 64;
// The class defaults ObjectFlags is read off: the engine makes one per class at
// startup, so a running game has hundreds.
constexpr std::size_t kMinDefaults = 32;
struct ItemShape {
    std::size_t size, object;
};
constexpr ItemShape kItemShapes[] = {{0x18, 0}, {0x18, 8}, {0x10, 0}, {0x20, 0}, {0x20, 8}};

// Of the first slots, how many hold an object naming its own slot. A real
// array scores nearly every occupied slot; anything else scores almost none.
bool SlotsSelfIndex(const Memory& mem, std::uintptr_t items, ItemShape item, std::int32_t num) {
    // Slots 1 and 2 are always occupied by engine packages and classes; most
    // candidates fail here for the price of four reads.
    for (std::int32_t k = 1; k <= 2; ++k) {
        const std::uintptr_t obj = mem.Ptr(items + k * item.size + item.object);
        if (!PlausiblePtr(obj) || mem.Or0<std::int32_t>(obj + kUObjectIndex) != k) return false;
    }
    const std::int32_t probe = std::min(num, kProbeSlots);
    int occupied = 0, good = 0;
    for (std::int32_t k = 0; k < probe; ++k) {
        const std::uintptr_t obj = mem.Ptr(items + k * item.size + item.object);
        if (!obj) continue;
        ++occupied;
        if (PlausiblePtr(obj) && mem.Or0<std::int32_t>(obj + kUObjectIndex) == k) ++good;
    }
    return good >= probe / 2 && good * 20 >= occupied * 19;
}

// FChunkedFixedUObjectArray's counts, in the orders builds lay them out.
struct ChunkedHeader {
    std::size_t numElements, maxElements, numChunks, maxChunks;
};
constexpr ChunkedHeader kChunkedHeaders[] = {
    {0x14, 0x10, 0x1C, 0x18},  // Objects, PreAllocatedObjects, MaxElements, NumElements, MaxChunks, NumChunks
    {0x08, 0x0C, 0x10, 0x14},  // Objects, NumElements, MaxElements, NumChunks, MaxChunks (Subliminal)
};

std::optional<ObjectArray> ChunkedAt(const Memory& mem, std::uintptr_t at) {
    std::uint8_t raw[0x20];
    if (!mem.Read(at, raw, sizeof(raw))) return std::nullopt;
    const auto i32 = [&](std::size_t off) {
        std::int32_t v;
        std::memcpy(&v, raw + off, 4);
        return v;
    };
    std::uintptr_t objects;
    std::memcpy(&objects, raw, sizeof objects);
    if (!PlausiblePtr(objects)) return std::nullopt;
    for (const ChunkedHeader& h : kChunkedHeaders) {
        const std::int32_t num = i32(h.numElements), max = i32(h.maxElements);
        const std::int32_t numChunks = i32(h.numChunks), maxChunks = i32(h.maxChunks);
        if (num < kMinObjects || num > kMaxObjects || max < num) continue;
        const auto chunks = static_cast<std::int32_t>((num + kChunkElements - 1) / kChunkElements);
        if (numChunks != chunks || maxChunks < numChunks) continue;
        const std::uintptr_t chunk0 = mem.Ptr(objects);
        if (!PlausiblePtr(chunk0)) return std::nullopt;
        for (const ItemShape item : kItemShapes)
            if (SlotsSelfIndex(mem, chunk0, item, num)) return ObjectArray{true, at, item.size, item.object, h.numElements};
    }
    return std::nullopt;
}

// TStaticIndirectArrayThreadSafeRead (UE 4.9): a fixed table of chunk
// pointers, each chunk an array of UObject pointers, then the counts. The
// table's length is not assumed: the counts are the first value after the
// pointers and the zeros of the unused chunks, and must agree with the chunks
// seen, in either order.
std::optional<ObjectArray> InlineChunksAt(const Memory& mem, std::uintptr_t at, std::uintptr_t chunk0) {
    constexpr ItemShape kPointers{8, 0};
    if (!SlotsSelfIndex(mem, chunk0, kPointers, kProbeSlots)) return std::nullopt;
    constexpr std::size_t kMaxTable = 0x2000;
    std::vector<std::uint64_t> q(kMaxTable / 8 + 1);
    if (!mem.Read(at, q.data(), q.size() * 8)) return std::nullopt;
    std::size_t chunks = 0;
    while (chunks < q.size() && PlausiblePtr(q[chunks])) ++chunks;
    std::size_t counts = chunks;
    while (counts < q.size() && q[counts] == 0) ++counts;
    if (counts == chunks || counts >= q.size()) return std::nullopt;
    const auto lo = static_cast<std::int32_t>(q[counts] & 0xFFFFFFFF), hi = static_cast<std::int32_t>(q[counts] >> 32);
    const auto n = static_cast<std::int32_t>(chunks);
    for (const std::size_t perChunk : {std::size_t{16384}, std::size_t{65536}}) {
        const auto per = static_cast<std::int32_t>(perChunk);
        for (const bool numFirst : {true, false}) {
            const std::int32_t num = numFirst ? lo : hi, numChunks = numFirst ? hi : lo;
            if (numChunks != n || num < kMinObjects || num > (n * per) || num <= (n - 1) * per) continue;
            ObjectArray a{false, at, kPointers.size, kPointers.object, counts * 8 + (numFirst ? 0 : 4)};
            a.inlineChunks = true;
            a.chunkElements = perChunk;
            return a;
        }
    }
    return std::nullopt;
}

std::optional<ObjectArray> FixedAt(const Memory& mem, std::uintptr_t at) {
    // FFixedUObjectArray: Objects, MaxElements, NumElements.
    constexpr std::size_t kNumElements = 0x0C;
    struct {
        std::uintptr_t objects;
        std::int32_t maxElements, numElements;
    } a{};
    if (!mem.Get(at, a) || !PlausiblePtr(a.objects)) return std::nullopt;
    if (a.numElements < kMinObjects || a.numElements > kMaxObjects) return std::nullopt;
    if (a.maxElements < a.numElements) return std::nullopt;
    for (const ItemShape item : kItemShapes)
        if (SlotsSelfIndex(mem, a.objects, item, a.numElements)) return ObjectArray{false, at, item.size, item.object, kNumElements};
    return std::nullopt;
}

// FNames compare without regard to case, and a build can store a name in a
// case other than the source's (Tiny Tina's Wonderlands keeps "player").
std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

}  // namespace

std::optional<ObjectArray> FindObjectArray(const Memory& mem, const ModuleMap& module) {
    std::optional<ObjectArray> found;
    ForEachQword(mem, module.writable, [&](std::uintptr_t at, std::uint64_t value) {
        if (found || !PlausiblePtr(value)) return;
        found = ChunkedAt(mem, at);
        if (!found) found = FixedAt(mem, at);
        if (!found) found = InlineChunksAt(mem, at, static_cast<std::uintptr_t>(value));
    });
    return found;
}

std::int32_t ObjectCount(const Memory& mem, const ObjectArray& array) {
    return mem.Or0<std::int32_t>(array.objects + array.numOffset);
}

std::uintptr_t ItemAt(const Memory& mem, const ObjectArray& array, std::int32_t index) {
    if (index < 0) return 0;
    std::size_t slot = static_cast<std::size_t>(index);
    std::uintptr_t items = array.inlineChunks ? array.objects : mem.Ptr(array.objects);
    if (array.inlineChunks || array.chunked) {
        items = mem.Ptr(items + (slot / array.chunkElements) * 8);
        slot %= array.chunkElements;
    }
    return PlausiblePtr(items) ? items + slot * array.itemSize : 0;
}

std::uintptr_t ObjectAt(const Memory& mem, const ObjectArray& array, std::int32_t index) {
    const std::uintptr_t item = ItemAt(mem, array, index);
    if (!item) return 0;
    const std::uintptr_t obj = mem.Ptr(item + array.itemObject);
    return PlausiblePtr(obj) ? obj : 0;
}

void ObjectsAt(const Memory& mem, const ObjectArray& array, std::int32_t from, std::int32_t to, std::uintptr_t* out) {
    thread_local std::vector<std::uint8_t> run;
    for (std::int32_t i = from; i < to;) {
        const bool chunks = array.inlineChunks || array.chunked;
        const std::int32_t inChunk =
            chunks ? static_cast<std::int32_t>(array.chunkElements - static_cast<std::size_t>(i) % array.chunkElements) : to - i;
        const std::int32_t n = inChunk < to - i ? inChunk : to - i;
        const std::uintptr_t first = ItemAt(mem, array, i);
        run.resize(static_cast<std::size_t>(n) * array.itemSize);
        if (first && mem.Read(first, run.data(), run.size())) {
            for (std::int32_t k = 0; k < n; ++k) {
                std::uintptr_t obj = 0;
                std::memcpy(&obj, run.data() + static_cast<std::size_t>(k) * array.itemSize + array.itemObject, sizeof obj);
                out[i - from + k] = PlausiblePtr(obj) ? obj : 0;
            }
        } else {
            // A run that does not read whole (its chunk is missing, or ends
            // unreadable) is read a slot at a time, as ObjectAt would.
            for (std::int32_t k = 0; k < n; ++k) out[i - from + k] = ObjectAt(mem, array, i + k);
        }
        i += n;
    }
}

std::string Objects::PathName(std::uintptr_t obj) const {
    std::vector<std::uintptr_t> chain;
    for (std::uintptr_t o = obj; o && chain.size() < kMaxOuters; o = Outer(o)) chain.push_back(o);
    std::string path;
    for (std::size_t i = chain.size(); i-- > 0;) {
        const std::uintptr_t o = chain[i];
        if (i + 1 < chain.size()) {
            const std::uintptr_t outer = chain[i + 1];
            const bool outerIsPackage = ClassName(outer) == "Package";
            const std::uintptr_t outerOuter = Outer(outer);
            const bool subobject = !outerIsPackage && outerOuter && ClassName(outerOuter) == "Package";
            path += subobject ? ':' : '.';
        }
        path += Name(o);
    }
    return path;
}

std::vector<std::uintptr_t> Objects::FindPaths(const std::vector<std::string>& paths) const {
    std::vector<std::uintptr_t> found(paths.size(), 0);
    std::unordered_multimap<std::string, std::size_t> byLeaf;
    std::vector<std::string> wanted;
    // An object's name is its name entry's string, with "_<number - 1>" after it where the
    // name carries a number (FNameToString). A wanted leaf's entry is then the leaf itself or
    // what stands before its last "_<digits>".
    std::unordered_set<std::string> entries;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        wanted.push_back(Lower(paths[i]));
        const std::size_t cut = wanted[i].find_last_of(".:");
        const std::string leaf = cut == std::string::npos ? wanted[i] : wanted[i].substr(cut + 1);
        byLeaf.emplace(leaf, i);
        entries.insert(leaf);
        const std::size_t number = leaf.find_last_of('_');
        if (number != std::string::npos && number + 1 < leaf.size() &&
            leaf.find_first_not_of("0123456789", number + 1) == std::string::npos)
            entries.insert(leaf.substr(0, number));
    }
    // Each name index is resolved to a string once; after that an object costs a
    // dword read and a lookup.
    std::unordered_map<std::uint32_t, std::string> leafOf;
    std::size_t remaining = paths.size();
    ForEach([&](std::uintptr_t obj) {
        std::uint32_t name[2]{};
        if (!mem->Read(obj + header.name, name, sizeof(name))) return false;
        auto cached = leafOf.find(name[0]);
        if (cached == leafOf.end()) {
            std::string s = Lower(NameString(*mem, names, name[0]));
            cached = leafOf.emplace(name[0], entries.count(s) ? std::move(s) : std::string{}).first;
        }
        if (cached->second.empty()) return false;
        const auto [first, last] = byLeaf.equal_range(Lower(Name(obj)));
        if (first == last) return false;
        const std::string path = Lower(PathName(obj));
        for (auto it = first; it != last; ++it) {
            if (found[it->second] || wanted[it->second] != path) continue;
            found[it->second] = obj;
            --remaining;
        }
        return remaining == 0;
    });
    return found;
}

bool Objects::IsTemplate(std::uintptr_t obj) const {
    if (Flags(obj) & (header.classDefault | header.archetype)) return true;
    if (header.archetypeOnDefaults) return false;
    std::size_t depth = 0;
    for (std::uintptr_t o = Outer(obj); o && depth < kMaxOuters; o = Outer(o), ++depth)
        if (IsClassDefault(o)) return true;
    return false;
}

std::optional<ObjectHeader> FindObjectHeader(const Objects& objects, std::string& why, bool& notLoaded) {
    const Memory& mem = *objects.mem;
    const std::size_t fname = FNameSize(objects.names);
    std::vector<std::uintptr_t> sample;
    const std::int32_t count = ObjectCount(mem, objects.array);
    for (std::int32_t i = 0; i < count && sample.size() < kHeaderSample; ++i)
        if (const std::uintptr_t obj = ObjectAt(mem, objects.array, i)) sample.push_back(obj);
    if (sample.size() < kHeaderSample) {
        why = "the object array holds fewer than " + std::to_string(kHeaderSample) + " objects to read the header off";
        notLoaded = true;
        return std::nullopt;
    }
    // Spans of the header a field may take: clear of the vtable and of InternalIndex.
    const auto clear = [](std::size_t at, std::size_t size) {
        return at >= 8 && at + size <= kHeaderSpan && (at + size <= kUObjectIndex || at >= kUObjectIndex + 4);
    };
    const auto overlaps = [](std::size_t a, std::size_t aSize, std::size_t b, std::size_t bSize) {
        return a < b + bSize && b < a + aSize;
    };

    std::vector<ObjectHeader> found;
    std::vector<std::uintptr_t> metas;
    for (std::size_t cls = 8; cls + 8 <= kHeaderSpan; cls += 8) {
        if (!clear(cls, 8)) continue;
        std::uintptr_t m = 0;
        bool same = true;
        for (const std::uintptr_t obj : sample) {
            const std::uintptr_t c = mem.Ptr(mem.Ptr(obj + cls) + cls);
            if (!PlausiblePtr(c) || mem.Ptr(c + cls) != c || (m && c != m)) {
                same = false;
                break;
            }
            m = c;
        }
        if (!same) continue;
        for (std::size_t name = 8; name + fname <= kHeaderSpan; name += 4) {
            if (!clear(name, fname) || overlaps(name, fname, cls, 8)) continue;
            if (FNameToString(mem, objects.names, m + name) != "Class") continue;
            // An FName opens with its ComparisonIndex: of two spans that overlap
            // under one ClassPrivate, the lower is the name (a case-preserving
            // build's DisplayIndex, 4 bytes on, can read "Class" too).
            if (!found.empty() && found.back().cls == cls && overlaps(found.back().name, fname, name, fname)) continue;
            found.push_back({cls, name});
            metas.push_back(m);
        }
    }
    // More than one pair can pass: Oblivion Remastered (GDK) gave two in one start
    // and one in another (owner's logs, 2026-12-03). NamePrivate is the pair under
    // which the sampled objects carry the most distinct names.
    std::size_t pick = 0;
    if (found.size() > 1) {
        std::vector<std::size_t> distinct;
        for (const ObjectHeader& f : found) {
            std::unordered_set<std::string> names;
            for (const std::uintptr_t obj : sample) {
                std::string n = FNameToString(mem, objects.names, obj + f.name);
                if (!n.empty()) names.insert(std::move(n));
            }
            distinct.push_back(names.size());
        }
        pick = static_cast<std::size_t>(std::max_element(distinct.begin(), distinct.end()) - distinct.begin());
        if (std::count(distinct.begin(), distinct.end(), distinct[pick]) > 1) {
            why = std::to_string(found.size()) + " pairs of UObject offsets hold a class whose class is itself and named "
                  "Class, behind every one of the first " + std::to_string(kHeaderSample) +
                  " objects, and the first objects read as many distinct names under more than one of them:";
            for (const ObjectHeader& f : found) {
                char each[48];
                std::snprintf(each, sizeof each, " (ClassPrivate +0x%zx, NamePrivate +0x%zx)", f.cls, f.name);
                why += each;
            }
            return std::nullopt;
        }
    }
    if (found.empty()) {
        why = "no pair of UObject offsets holds a class whose class is itself and named Class, behind every one of the first " +
              std::to_string(kHeaderSample) + " objects";
        return std::nullopt;
    }
    const std::uintptr_t meta = metas[pick];
    ObjectHeader h = found[pick];

    std::vector<std::size_t> spots;
    for (std::size_t at = 8; at + 4 <= kHeaderSpan; at += 4)
        if (clear(at, 4) && !overlaps(at, 4, h.cls, 8) && !overlaps(at, 4, h.name, fname)) spots.push_back(at);
    std::vector<std::uint32_t> allDefaults(spots.size(), ~0u), anyOther(spots.size(), 0), anyClass(spots.size(), 0);
    std::size_t defaults = 0;
    // A class default is named "Default__" and its own class's name. A default
    // subobject can take a name of that shape for another class: Pacific Drive's
    // Default__LocalWhiteboardComponent makes one named
    // Default__LocalWhiteboardComponent of class Whiteboard, without
    // RF_ClassDefaultObject. A copy of a class default keeps its name and class:
    // Subnautica 2's EnvironmentQueryManager holds copies of its query contexts'
    // class defaults (Default__EnvQueryContext_Querier of class
    // EnvQueryContext_Querier, flags 0x21, and one loaded with the level,
    // 0x280021; read in the game 2026-12-10). A class default is made or loaded
    // in its class's outer, so an object of that name and class anywhere else is
    // left out, whether it is a copy or not, and counted in `elsewhere`. By name
    // index, the class a class default of that name would be the default of,
    // lower case as FNames compare ("" for any other name); nothing for a name
    // that cannot be read (a wide one), whose object is left out.
    std::unordered_map<std::uint32_t, std::optional<std::string>> defaultOf;
    std::unordered_map<std::uint32_t, std::string> classNames;
    Objects named = objects;
    named.header = h;
    std::size_t elsewhere = 0;
    bool lastElsewhere = false;
    const auto isDefault = [&](std::uintptr_t obj, const std::uint8_t* raw) -> std::optional<bool> {
        lastElsewhere = false;
        std::uint32_t nameIndex;
        std::memcpy(&nameIndex, raw + h.name, 4);
        auto known = defaultOf.find(nameIndex);
        if (known == defaultOf.end()) {
            constexpr std::string_view kPrefix = "Default__";
            const std::string name = NameString(mem, objects.names, nameIndex);
            std::optional<std::string> of;
            if (!name.empty()) of = name.rfind(kPrefix, 0) == 0 ? Lower(name.substr(kPrefix.size())) : std::string{};
            known = defaultOf.emplace(nameIndex, std::move(of)).first;
        }
        if (!known->second) return std::nullopt;
        if (known->second->empty()) return false;
        std::uintptr_t cls;
        std::memcpy(&cls, raw + h.cls, sizeof cls);
        const std::uint32_t classIndex = mem.Or0<std::uint32_t>(cls + h.name);
        auto className = classNames.find(classIndex);
        if (className == classNames.end()) className = classNames.emplace(classIndex, Lower(NameString(mem, objects.names, classIndex))).first;
        if (*known->second != className->second) return false;
        if (named.Outer(obj) == named.Outer(cls)) return true;
        lastElsewhere = true;
        return std::nullopt;
    };
    objects.ForEach([&](std::uintptr_t obj) {
        std::uint8_t raw[kHeaderSpan];
        if (!mem.Read(obj, raw, sizeof raw)) return false;
        const std::optional<bool> def = isDefault(obj, raw);
        if (!def) {
            if (lastElsewhere) ++elsewhere;
            return false;
        }
        std::uintptr_t cls;
        std::memcpy(&cls, raw + h.cls, sizeof cls);
        for (std::size_t i = 0; i < spots.size(); ++i) {
            std::uint32_t word;
            std::memcpy(&word, raw + spots[i], 4);
            if (*def) allDefaults[i] &= word;
            else anyOther[i] |= word;
            // A class default whose class is UClass (Default__Class, which The Outer Worlds:
            // Spacer's Choice Edition makes) carries every bit the class defaults share, so it
            // would clear RF_ArchetypeObject from them.
            if (cls == meta && !*def) anyClass[i] |= word;
        }
        if (*def) ++defaults;
        return false;
    });
    if (defaults < kMinDefaults) {
        why = "the engine has made " + std::to_string(defaults) + " class defaults, too few to read ObjectFlags off";
        if (elsewhere)
            why += ", and " + std::to_string(elsewhere) +
                   " more objects are named and classed as class defaults outside their class's outer";
        notLoaded = true;
        return std::nullopt;
    }
    std::vector<std::pair<std::size_t, std::uint32_t>> cdo;
    for (std::size_t i = 0; i < spots.size(); ++i)
        for (std::uint32_t bit = 1; bit; bit <<= 1)
            if (allDefaults[i] & ~anyOther[i] & bit) cdo.emplace_back(i, bit);
    if (cdo.size() != 1) {
        why = std::to_string(cdo.size()) + " header bits are set on all " + std::to_string(defaults) +
              " class defaults and on no other object, not one (RF_ClassDefaultObject)";
        if (!cdo.empty()) {
            for (const auto& [i, bit] : cdo) {
                char each[32];
                std::snprintf(each, sizeof each, " 0x%x at +0x%zx", bit, spots[i]);
                why += each;
            }
            // The class defaults and objects the engine makes next clear
            // candidates, so a later look may leave one.
            notLoaded = true;
            return std::nullopt;
        }
        // Which objects keep the likeliest bit from being it: the bit the fewest
        // objects stand against, and the first four of those objects.
        std::vector<std::size_t> against(spots.size() * 32, 0);
        objects.ForEach([&](std::uintptr_t obj) {
            std::uint8_t raw[kHeaderSpan];
            if (!mem.Read(obj, raw, sizeof raw)) return false;
            const std::optional<bool> def = isDefault(obj, raw);
            if (!def) return false;
            for (std::size_t i = 0; i < spots.size(); ++i) {
                std::uint32_t word;
                std::memcpy(&word, raw + spots[i], 4);
                for (std::size_t b = 0; b < 32; ++b)
                    if (((word >> b) & 1u) != (*def ? 1u : 0u)) ++against[i * 32 + b];
            }
            return false;
        });
        const std::size_t best = static_cast<std::size_t>(std::min_element(against.begin(), against.end()) - against.begin());
        const std::size_t spot = spots[best / 32];
        const std::uint32_t bit = 1u << (best % 32);
        char head[128];
        std::snprintf(head, sizeof head, "; nearest is bit 0x%x at +0x%zx, which %zu objects stand against, first:", bit, spot,
                      against[best]);
        why += head;
        int shown = 0;
        objects.ForEach([&](std::uintptr_t obj) {
            std::uint8_t raw[kHeaderSpan];
            if (!mem.Read(obj, raw, sizeof raw)) return false;
            const std::optional<bool> def = isDefault(obj, raw);
            std::uint32_t word;
            std::memcpy(&word, raw + spot, 4);
            if (!def || ((word & bit) != 0) == *def) return false;
            char line[64];
            std::snprintf(line, sizeof line, " (slot %d, flags 0x%x)", mem.Or0<std::int32_t>(obj + kUObjectIndex), word);
            why += std::string(" ") + (*def ? "class default " : "") + named.PathName(obj) + " of class " + named.ClassName(obj) + line;
            return ++shown == 4;
        });
        return std::nullopt;
    }
    const std::size_t at = cdo[0].first;
    std::uint32_t archetype = allDefaults[at] & ~cdo[0].second & ~anyClass[at];
    if ((archetype & (archetype - 1)) != 0) {
        char bits[16];
        std::snprintf(bits, sizeof bits, "0x%x", archetype);
        why = std::string("the bits every class default carries past RF_ClassDefaultObject and no native class does are ") +
              bits + ", not one (RF_ArchetypeObject)";
        notLoaded = true;
        return std::nullopt;
    }
    if (archetype == 0) {
        // What Remains of Edith Finch makes its class defaults with RF_Public and
        // RF_ClassDefaultObject only: UClass::CreateDefaultObject passes 0x11 to
        // StaticAllocateObject (FinchGame.exe RVA 0x5d024d, read 2026-12-04).
        // There, with RF_ClassDefaultObject at its stock 0x10, RF_ArchetypeObject
        // is taken as the stock 0x20 after it, provided no native class carries it.
        constexpr std::uint32_t kStockClassDefault = 0x10, kStockArchetype = 0x20;
        char bits[16];
        std::snprintf(bits, sizeof bits, "0x%x", cdo[0].second);
        const std::string none = "no bit past RF_ClassDefaultObject is on every class default and on no native class";
        if (cdo[0].second != kStockClassDefault) {
            why = none + ", and RF_ClassDefaultObject is " + bits + ", not 0x10, so RF_ArchetypeObject cannot be taken as 0x20";
            return std::nullopt;
        }
        if (anyClass[at] & kStockArchetype) {
            why = none + ", and 0x20 is on a native class (RF_ArchetypeObject)";
            return std::nullopt;
        }
        archetype = kStockArchetype;
        h.archetypeOnDefaults = false;
    }
    h.flags = spots[at];
    h.classDefault = cdo[0].second;
    h.archetype = archetype;
    return h;
}

}  // namespace cameraunlock::unreal
