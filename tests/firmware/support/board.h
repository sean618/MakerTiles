#pragma once
#include "project.h"
#include "FieldProtocol/fpCommon.hpp"
#include <cstring>
#include <cstdlib>
#include <cassert>

extern "C" void boardInit();
extern "C" void boardLoop();
extern bool suspended;
extern unsigned resumes;
const fp::FieldEntry& field(const char* name);

template<typename T>
T readField(const char* name) {
    const auto& f = field(name);
    assert(f.ptr && f.span == 1 && !f.getFieldFn);
    assert(fp::isGettable(f.flags) && f.size == sizeof(T));
    T value;
    std::memcpy(&value, f.ptr, sizeof(value));
    return value;
}

template<typename T>
void writeField(const char* name, T value) {
    const auto& f = field(name);
    assert(f.ptr && f.span == 1 && !f.setFieldFn);
    assert(fp::isSettable(f.flags) && f.size == sizeof(T));
    std::memcpy(f.ptr, &value, sizeof(value));
}

template<typename T>
bool setValues(const char* name, unsigned offset, T* data, unsigned count = 1) {
    auto f = field(name);
    assert(fp::isSettable(f.flags) && f.size == sizeof(T) && f.setFieldFn);
    return f.setFieldFn(&f, offset, count, reinterpret_cast<uint8_t*>(data));
}

template<typename T>
void expectRejected(const char* name, unsigned offset, T* data, unsigned count = 1) {
    const auto before = readField<uint32_t>("assert_count");
    assert(setValues(name, offset, data, count)); // consumed, never retried
    assert(readField<uint32_t>("assert_count") == before + 1);
}

inline void advanceTime(uint32_t ms) {
    tick += ms;
    boardLoop();
}
