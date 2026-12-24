#include "con_loot.h"

#include "con_mods.h"

#include "bozo/render/renderer.h"

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <vector>

namespace con::loot
{
    namespace
    {
        // The game's objects by place: a list per 256-unit cell.
        constexpr uint32_t kGrid = 0x004fc0c0u, kCells = 120u * 120u, kNodeObject = 0xcu;
        constexpr uint32_t kFlags = 0xcu, kPosition = 0x10u, kItem = 0x148u, kTakeable = 0x100000u;
        constexpr uint32_t kViewProjection = 0x0037ef30u, kEye = 0x0037ee80u;
        // Its item tables, 64 bytes an entry, and an item's description: prefix and suffix, then four attributes.
        constexpr uint32_t kNamed = 0x0031fbe0u, kNamedEnd = 0x0032b2e0u, kPlain = 0x0032b320u, kPlainEnd = 0x00331e20u;
        constexpr uint32_t kItemFlags = 8u, kPrefix = 0x20u, kSuffix = 0x21u, kAttributes = 0x24u;
        constexpr uint64_t kMagic = uint64_t(1) << 33;
        constexpr float kGuard = 1000.0f;

        struct Look
        {
            uint32_t colour; // red in the low byte
            float height, strength;
        };
        constexpr std::array<Look, 5> kLooks = {{ // by mods::Rarity
            {0xffffff, 70.0f, 0.30f},
            {0xff7028, 130.0f, 0.75f},
            {0x20d8ff, 170.0f, 0.85f},
            {0xff40b0, 200.0f, 0.95f},
            {0x1070ff, 260.0f, 1.0f},
        }};

        std::mutex g_lock;
        std::string g_path;
        std::atomic<bool> g_on{true};
        std::array<float, 16> g_matrix{};
        std::vector<bozo::render::Vertex> g_vertices;

        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(value));
            return value;
        }

        mods::Rarity rarity(const uint8_t *rdram, uint32_t item, bool named)
        {
            if (const mods::Item *own = mods::item(rdram, item))
                return own->rarity;
            if (mods::legendary(rdram, item))
                return mods::Rarity::Legendary;
            if (named)
                return mods::Rarity::Unique;
            int32_t extras = (get<uint8_t>(rdram, item + kPrefix) != 0xff) + (get<uint8_t>(rdram, item + kSuffix) != 0xff);
            for (uint32_t i = 0; i < 4; ++i)
                extras += get<int16_t>(rdram, item + kAttributes + i * 8) != -1;
            return extras >= 2 ? mods::Rarity::Rare
                   : extras || get<uint64_t>(rdram, item + kItemFlags) & kMagic ? mods::Rarity::Magic
                                                                                : mods::Rarity::Common;
        }

        void triangle(const std::array<bozo::render::Vertex, 3> &corners)
        {
            const auto &m = g_matrix;
            for (const auto &v : corners) {
                const float w = v.x * m[3] + v.y * m[7] + v.z * m[11] + m[15];
                if (w <= 0.0f || std::fabs((v.x * m[0] + v.y * m[4] + v.z * m[8] + m[12]) / w) > kGuard ||
                    std::fabs((v.x * m[1] + v.y * m[5] + v.z * m[9] + m[13]) / w) > kGuard)
                    return;
            }
            g_vertices.insert(g_vertices.end(), corners.begin(), corners.end());
        }

        void beam(const std::array<float, 3> &at, const std::array<float, 3> &eye, const Look &look)
        {
            const auto vertex = [&](float x, float y, float z, float alpha) {
                bozo::render::Vertex v{};
                v.x = at[0] + x;
                v.y = at[1] + y;
                v.z = at[2] + z;
                v.rgba = look.colour | uint32_t(alpha * look.strength * 128.0f) << 24;
                v.fog = v.q = 1.0f;
                return v;
            };
            // Across, as the camera sees it: nothing at the edges, most in the middle.
            const float dx = eye[0] - at[0], dy = eye[1] - at[1], away = std::max(std::hypot(dx, dy), 1.0f);
            const float ax = -dy / away, ay = dx / away;
            for (const auto &[wide, alpha] : {std::pair{9.0f, 0.45f}, std::pair{2.5f, 0.75f}})
                for (const float side : {-wide, wide}) {
                    const auto edge = vertex(ax * side, ay * side, 0, 0), foot = vertex(0, 0, 0, alpha);
                    const auto top = vertex(0, 0, look.height, 0), edgeTop = vertex(ax * side * 0.5f, ay * side * 0.5f, look.height, 0);
                    triangle({edge, foot, top});
                    triangle({edge, top, edgeTop});
                }
            constexpr uint32_t kSides = 12;
            for (uint32_t i = 0; i < kSides; ++i) {
                const float a = float(i) * 6.2831853f / kSides, b = float(i + 1) * 6.2831853f / kSides;
                triangle({vertex(0, 0, 1.5f, 0.6f), vertex(std::cos(a) * 20, std::sin(a) * 20, 1.5f, 0),
                          vertex(std::cos(b) * 20, std::sin(b) * 20, 1.5f, 0)});
            }
        }
    }

    bool beams() { return g_on.load(std::memory_order_relaxed); }

    void setBeams(bool on)
    {
        if (g_on.exchange(on) == on)
            return;
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_path.empty())
            std::ofstream(g_path, std::ios::trunc) << "# Beams of light over loot, set on the Gameplay page: 0 off, 1 on.\n"
                                                   << "beams=" << int(on) << "\n";
    }

    void setConfigDir(const std::string &dir)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_path = dir.empty() ? "" : (std::filesystem::path(dir) / "loot.ini").string();
        std::ifstream in(g_path);
        for (std::string line; std::getline(in, line);)
            if (line.rfind("beams=", 0) == 0)
                g_on.store(line.substr(6, 1) != "0");
    }

    void frame(const uint8_t *rdram)
    {
        g_vertices.clear();
        if (!beams())
            return;
        std::memcpy(g_matrix.data(), rdram + kViewProjection, sizeof(g_matrix));
        const auto eye = get<std::array<float, 3>>(rdram, kEye);
        for (uint32_t cell = 0; cell < kCells; ++cell) {
            uint32_t node = get<uint32_t>(rdram, kGrid + cell * 4);
            for (uint32_t n = 0; node && n < 256; ++n, node = get<uint32_t>(rdram, node)) {
                const uint32_t object = get<uint32_t>(rdram, node + kNodeObject);
                if (!object || !(get<uint32_t>(rdram, object + kFlags) & kTakeable))
                    continue;
                const uint32_t entry = get<uint32_t>(rdram, object + kItem);
                const bool named = entry >= kNamed && entry < kNamedEnd && !((entry - kNamed) & 63u);
                if (named || (entry >= kPlain && entry < kPlainEnd && !((entry - kPlain) & 63u)))
                    beam(get<std::array<float, 3>>(rdram, object + kPosition), eye, kLooks[size_t(rarity(rdram, object + kItem, named))]);
            }
        }
    }

    void submit()
    {
        if (g_vertices.empty())
            return;
        bozo::render::Material material;
        material.textured = false;
        material.directColour = true;
        material.blend = bozo::render::Material::Blend::Additive;
        material.depthWrite = false;
        bozo::render::Renderer::instance().draw(material, g_matrix.data(), g_vertices.data(), uint32_t(g_vertices.size()), nullptr);
    }

    void clear() { g_vertices.clear(); }
}
