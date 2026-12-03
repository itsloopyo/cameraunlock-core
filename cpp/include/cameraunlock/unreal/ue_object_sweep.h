// SPDX-License-Identifier: MIT
#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include <cameraunlock/unreal/ue_objects.h>
#include <cameraunlock/unreal/ue_reflection.h>

// What the features that look for their objects in the object array share: the
// pace of a sweep, the flags a template object carries, whether a class is one
// a consumer names, and whether an object found earlier is still the one in
// its slot.
namespace cameraunlock::unreal {

// A pass over the object array reads kSweepBlock slots at a time and stops
// for the frame once kSweepBudgetUs has gone, so a frame pays for that and at
// most one block more however many objects the game has.
// Dead Island 2 holds about 275,000 objects, and a pass that read a fixed
// 16384 slots a frame took 5 ms or more of a quarter of its frames. A finished pass is begun
// again after kSweepAgainUs, or at once when SweepPace::Soon asks.
inline constexpr std::int64_t kSweepBudgetUs = 250;
inline constexpr std::int32_t kSweepBlock = 64;
inline constexpr std::int64_t kSweepAgainUs = 250000;
// A second call this soon after the last is taken as the same frame and reads
// nothing: a mover updated once for each split screen player.
inline constexpr std::int64_t kSweepFrameUs = 2000;

inline std::int64_t SweepNowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

class SweepPace {
public:
    // Reads on from where the last call stopped, `read(from, to)` a block of
    // slots at a time, until slot `count` or until kSweepBudgetUs has gone by
    // `now()`, a clock in microseconds. True when this call finished a pass.
    template <class Now, class Read>
    bool Step(std::int32_t count, Now&& now, Read&& read) {
        const std::int64_t start = now();
        if (stepped_ && start - steppedUs_ < kSweepFrameUs) return false;
        if (!sweeping_) {
            if (ended_ && !soon_ && start - endedUs_ < kSweepAgainUs) return false;
            sweeping_ = true;
            soon_ = false;
            next_ = 0;
        }
        stepped_ = true;
        steppedUs_ = start;
        while (next_ < count) {
            const std::int32_t to = count - next_ > kSweepBlock ? next_ + kSweepBlock : count;
            read(next_, to);
            next_ = to;
            if (now() - start >= kSweepBudgetUs) break;
        }
        if (next_ < count) return false;
        sweeping_ = false;
        ended_ = true;
        endedUs_ = now();
        return true;
    }

    // The next pass begins on the first call a frame after this one ends, or
    // on the next call if none is under way, without waiting kSweepAgainUs:
    // something found is gone, and what replaces it is wanted sooner.
    void Soon() { soon_ = true; }

private:
    std::int32_t next_ = 0;
    bool sweeping_ = false;
    bool ended_ = false;
    bool soon_ = false;
    bool stepped_ = false;
    std::int64_t endedUs_ = 0;
    std::int64_t steppedUs_ = 0;
};

// EObjectFlags' RF_WasLoaded. Not read off the objects as RF_ClassDefaultObject
// and RF_ArchetypeObject are (FindObjectHeader): every object that has it has
// RF_LoadCompleted (0x100000) too, so nothing in a running game tells the two apart.
inline constexpr std::uint32_t kWasLoaded = 0x80000;

// Whether `cls` or a class above it has a name one of `patterns` matches.
inline bool ClassMatches(const Objects& o, const Reflection& refl, std::uintptr_t cls,
                         const std::vector<std::string>& patterns) {
    for (std::uintptr_t c = cls; c; c = refl.Super(c)) {
        const std::string name = o.Name(c);
        for (const std::string& pattern : patterns)
            if (NameMatches(pattern, name)) return true;
    }
    return false;
}

// Whether `object` is still the object in slot `index`, the slot it stated
// when it was found: a destroyed object's slot is freed or given to another.
inline bool Live(const Objects& o, std::uintptr_t object, std::int32_t index) {
    return o.mem->Or0<std::int32_t>(object + kUObjectIndex) == index && ObjectAt(*o.mem, o.array, index) == object;
}

}  // namespace cameraunlock::unreal
