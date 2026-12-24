// The four-lane light sum gives, bit for bit, what the plain one gives; the camera's box check never misses a wall.
#include "con_camera.h"
#include "con_lights.h"

#include <algorithm>
#include <cstdio>
#include <random>

using con::lights::Lights;
using con::lights::Vec3;

namespace
{
    uint32_t plain(const Lights &lights, const Vec3 &normal)
    {
        Vec3 colour = lights.ambient;
        for (size_t l = 0; l < 4; ++l) {
            const float facing = std::max(0.0f, lights.direction[l][0] * normal[0] + lights.direction[l][1] * normal[1] +
                                                    lights.direction[l][2] * normal[2]);
            for (size_t k = 0; k < 3; ++k)
                colour[k] += facing * lights.colour[l][k];
        }
        const auto channel = [&](size_t k) { return uint32_t(std::clamp(colour[k], 0.0f, 255.0f)); };
        return channel(0) | channel(1) << 8 | channel(2) << 16 | 0x80000000u;
    }
}

int main()
{
    std::mt19937 random(7);
    const auto any = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
    const auto point = [&](float size) { return Vec3{any(-size, size), any(-size, size), any(-size, size)}; };
    int failed = 0, walls = 0;
    for (int i = 0; i < 100000; ++i) {
        Lights lights;
        for (size_t l = 0; l < 4; ++l)
            lights.direction[l] = point(1.0f), lights.colour[l] = point(200.0f);
        lights.ambient = point(150.0f);
        const Vec3 normal = point(1.0f);
        failed += con::lights::Shader(lights)(con::simd::load3(normal)) != plain(lights, normal);

        const Vec3 from = point(100.0f), delta = point(200.0f), a = point(100.0f), b = point(100.0f), c = point(100.0f);
        Vec3 low, high;
        for (size_t k = 0; k < 3; ++k)
            low[k] = std::min({a[k], b[k], c[k]}), high[k] = std::max({a[k], b[k], c[k]});
        if (con::camera::freeBefore(from, delta, a, b, c) < 1.0f)
            ++walls, failed += !con::camera::crosses(from, delta, low, high);
    }
    std::printf("con-lights-tests: %d failed, %d walls met\n", failed, walls);
    return failed != 0 || walls < 1000;
}
