// The checks left out of a run, each for a reason that holds where it runs: under Wine (pixi run
// test-cpp on Linux), a check that holds on Windows only, and in a clang-cl build, one that rests
// on how MSVC's linker lays out the program. Each is named as it is left out, and the run ends
// with a count for each reason.
#pragma once

#include <windows.h>

#include <iostream>
#include <map>
#include <string>

namespace cameraunlock::tests {

// Under Wine, ntdll exports wine_get_version; Windows' does not.
inline const char* WineVersion() {
    using GetVersion = const char*(__cdecl*)();
    static const auto get = reinterpret_cast<GetVersion>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")));
    return get ? get() : nullptr;
}

inline bool UnderWine() { return WineVersion() != nullptr; }

inline std::map<std::string, int>& Skips() {
    static std::map<std::string, int> skips;
    return skips;
}

inline void Skip(const std::string& name, const std::string& reason, int count = 1) {
    std::cout << "  [SKIP] " << name << "\n";
    Skips()[reason] += count;
}

// A check that holds on Windows only, left out under Wine.
inline void SkipUnderWine(const std::string& name, const std::string& reason) {
    Skip(name, std::string("under Wine ") + WineVersion() + ": " + reason);
}

// Prints the count for each reason, once, at the end of a run.
inline void ReportSkips() {
    if (Skips().empty()) return;
    int total = 0;
    for (const auto& skip : Skips()) total += skip.second;
    std::cout << "\n" << total << " check(s) skipped:\n";
    for (const auto& skip : Skips()) std::cout << "  " << skip.second << ": " << skip.first << "\n";
}

}  // namespace cameraunlock::tests
