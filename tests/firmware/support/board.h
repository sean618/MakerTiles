#pragma once
#include "project.h"
#include <cassert>

extern "C" void boardInit();
extern "C" void boardLoop();
extern bool suspended;
extern unsigned resumes;
const fp::FieldEntry& field(const char* name);

template<typename T>
T readField(const char* name) {
    const auto& f = field(name);
    assert(fp::isGettable(f.flags) && f.size == sizeof(T));
    T value;
    std::memcpy(&value, f.ptr, sizeof(value));
    return value;
}

template<typename T>
void writeField(const char* name, T value) {
    const auto& f = field(name);
    assert(fp::isSettable(f.flags) && f.size == sizeof(T));
    std::memcpy(f.ptr, &value, sizeof(value));
}

inline void advanceTime(uint32_t ms) {
    tick += ms;
    boardLoop();
}
