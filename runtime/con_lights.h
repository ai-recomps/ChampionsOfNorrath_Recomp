// The lights the game's vertex programs apply to models, computed natively from the game's own light state.
#pragma once

#include "con_simd.h"

#include "bozo/render/renderer.h"

#include <array>
#include <cstdint>
#include <vector>

namespace con::lights
{
    using Vec3 = std::array<float, 3>;

    // A light set in camera space, as the game uploads it: four directional lights and an ambient, 0..255 per channel.
    struct Lights
    {
        std::array<Vec3, 4> direction{};
        std::array<Vec3, 4> colour{};
        Vec3 ambient{};
    };

    // lightSetupForCharacter: the two nearest point lights of the light grid, the fill, the sun, the ambient.
    Lights forCharacter(const uint8_t *rdram, uint32_t gp, const Vec3 &at);
    // lightSetupAmbientOnly: the ambient alone.
    Lights ambientOnly(const uint8_t *rdram, uint32_t gp);
    // drawWorldObject's set for a placed model, by its chunk's lighting word: 1 the character set, 2 the sun as ambient,
    // 8 a fixed ambient, otherwise the ambient, the fill and the sun.
    Lights forScenery(const uint8_t *rdram, uint32_t gp, const Vec3 &at, uint32_t word);
    // The vertex colour for a camera-space unit normal: ambient + max(light . normal, 0) x colour, clamped.
    class Shader
    {
    public:
        explicit Shader(const Lights &lights) : m_ambient(simd::load3(lights.ambient))
        {
            for (int l = 0; l < 4; ++l) {
                for (int k = 0; k < 3; ++k)
                    m_direction[k][l] = lights.direction[size_t(l)][size_t(k)];
                m_colour[l] = simd::load3(lights.colour[size_t(l)]);
            }
        }
        uint32_t operator()(simd::F4 normal) const
        {
            const simd::F4 facing = simd::most(simd::F4{}, m_direction[0] * normal[0] + m_direction[1] * normal[1] + m_direction[2] * normal[2]);
            simd::F4 colour = m_ambient;
            for (int l = 0; l < 4; ++l)
                colour += facing[l] * m_colour[l];
            const simd::I4 c = __builtin_convertvector(simd::least(simd::most(colour, simd::F4{}), simd::all(255.0f)), simd::I4);
            return uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | 0x80000000u;
        }

    private:
        simd::F4 m_direction[3]{}, m_colour[4]{}, m_ambient; // the directions' x, y and z, a light a lane
    };

    // The four slots a level chunk's vertex program reads, in chunk space (world / 4, before the chunk's rotation).
    struct ChunkLights
    {
        std::array<std::array<float, 4>, 4> colour{};
        std::array<float, 4> floor{1.0f, 1.0f, 1.0f, 1.0f};
        std::array<Vec3, 4> position{};
        std::array<float, 4> reach{}, falloff{};
        float base = 128.0f;
    };

    // lightSetupForWorld for the chunk record, or lightSetupAmbientWorld's constant term for a flagged chunk.
    ChunkLights forChunk(const uint8_t *rdram, uint32_t gp, uint32_t record);
    // The level's lights within `reach` of a point, the nearest first: place, squared reach, falloff per squared unit, and
    // brightness against the level's unlit base.
    struct Near
    {
        Vec3 at{};
        float reach2 = 0.0f, falloff = 0.0f, strength = 0.0f;
    };
    std::vector<Near> nearest(const uint8_t *rdram, uint32_t gp, const Vec3 &at, float reach);
    // The slots that cannot reach the chunk-space box left out: no vertex inside it gets anything from them.
    ChunkLights within(const ChunkLights &lights, const Vec3 &low, const Vec3 &high);
    // The game's two sums for Renderer::drawKept: a chunk's over its places and stored normals, a model's over its normals in
    // the world, `matrix` the draw's.
    bozo::render::KeptLight kept(const ChunkLights &lights);
    bozo::render::KeptLight kept(const Lights &lights, const std::array<float, 16> &matrix);
}
