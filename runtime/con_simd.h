// Four floats worked on at once (Clang's and GCC's vector types: SSE on x86-64). Each lane gives what the plain float
// sum in the same order gives.
#pragma once

#include <array>
#include <cstdint>

namespace con::simd
{
    typedef float F4 __attribute__((vector_size(16)));
    typedef int32_t I4 __attribute__((vector_size(16)));

    inline F4 all(float v) { return F4{v, v, v, v}; }
    inline F4 load3(const std::array<float, 3> &v) { return F4{v[0], v[1], v[2], 0.0f}; }
    inline F4 load4(const float *v) { return F4{v[0], v[1], v[2], v[3]}; }
    inline F4 least(F4 a, F4 b) { return b < a ? b : a; }
    inline F4 most(F4 a, F4 b) { return a < b ? b : a; }
}
