// Stealth Sight: guarded native calls, shared by every file here. A native that faults is off for the session (logged
// once); call() then returns false. False means "no answer": never read it as no, dark or hidden.
// usable() and markOff() live in core.cpp. Ids come from third_party/vicehook/inc/natives.h only.
#pragma once
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include "nativecaller.h"
#include "kerosene_addon.h"

namespace sight::nat {
bool usable(uint64_t id);
void markOff(uint64_t id, const char* name);

template <class R, class... A>
bool call(uint64_t id, const char* name, R* out, A... a) {
    if (!usable(id)) return false;
    __try {
        *out = vh::invoke<R>(id, a...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return false;
    }
}
template <class... A>
bool callVoid(uint64_t id, const char* name, A... a) {
    if (!usable(id)) return false;
    __try {
        vh::invoke<void>(id, a...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        markOff(id, name);
        return false;
    }
}
inline KeroHandle toHandle(const Entity& e) { return KeroHandle{e.a, e.b}; }
inline Entity toEntity(KeroHandle h) { return Entity{h.a, h.b}; }
}  // namespace sight::nat