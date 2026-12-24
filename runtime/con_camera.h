#pragma once

#include "bozo/context.h"
#include "bozo/port.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>
#include <string>

namespace con::camera
{
    // Over the shoulder: the right stick looks around, bows and spells go where the camera looks. One local player only;
    // cutscenes, rides and local co-op keep the game's camera.
    bool shoulder();
    void setShoulder(bool on);
    void setConfigDir(const std::string &dir); // reads camera.ini there; setShoulder writes it

    // The heading from `from` to the point that lies `reach` past the player on the middle of the view (eye, looking along
    // ahead, the player `distance` in front): shots meet the crosshair though the player stands beside it.
    inline int16_t aimHeading(const float (&eye)[2], const float (&ahead)[2], const float (&from)[2], float distance, float reach)
    {
        const float flat = std::max(std::hypot(ahead[0], ahead[1]), 0.01f), along = (reach + distance) / flat;
        const float angle = std::atan2(eye[1] + ahead[1] * along - from[1], eye[0] + ahead[0] * along - from[0]);
        return static_cast<int16_t>(std::lround(angle * (32768.0f / 3.14159265f)));
    }
    // How far along `delta` it passes the middle of something upright that stands at `at`; 1 when it goes past it.
    inline float pastUpright(const std::array<float, 3> &from, const std::array<float, 3> &delta, const std::array<float, 3> &at, float radius,
                             float height)
    {
        constexpr float kSlack = 4.0f; // about an arrow's own size
        const float flat = delta[0] * delta[0] + delta[1] * delta[1], x = at[0] - from[0], y = at[1] - from[1];
        const float t = flat > 0.0f ? (x * delta[0] + y * delta[1]) / flat : -1.0f;
        if (t <= 0.0f || t >= 1.0f || std::hypot(x - delta[0] * t, y - delta[1] * t) > radius + kSlack)
            return 1.0f;
        const float over = from[2] + delta[2] * t - at[2];
        return over < -kSlack || over > height + kSlack ? 1.0f : t;
    }
    // How much of `delta` is free before the triangle, from either side; 1 when it is not in the way.
    inline float freeBefore(const std::array<float, 3> &from, const std::array<float, 3> &delta, const std::array<float, 3> &a,
                            const std::array<float, 3> &b, const std::array<float, 3> &c)
    {
        using V = std::array<float, 3>;
        const auto minus = [](const V &p, const V &q) { return V{p[0] - q[0], p[1] - q[1], p[2] - q[2]}; };
        const auto cross = [](const V &p, const V &q) {
            return V{p[1] * q[2] - p[2] * q[1], p[2] * q[0] - p[0] * q[2], p[0] * q[1] - p[1] * q[0]};
        };
        const auto dot = [](const V &p, const V &q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
        const V ab = minus(b, a), ac = minus(c, a), over = cross(delta, ac), to = minus(from, a);
        const float size = dot(ab, over);
        if (std::fabs(size) < 1e-6f)
            return 1.0f;
        const float u = dot(to, over) / size;
        if (u < 0.0f || u > 1.0f) // most triangles
            return 1.0f;
        const V side = cross(to, ab);
        const float v = dot(delta, side) / size, t = dot(ac, side) / size;
        return v < 0.0f || u + v > 1.0f || t < 0.0f || t > 1.0f ? 1.0f : t;
    }
    // Whether from..from + delta passes through the box: false only when it surely does not.
    inline bool crosses(const std::array<float, 3> &from, const std::array<float, 3> &delta, const std::array<float, 3> &low,
                        const std::array<float, 3> &high)
    {
        constexpr float kSlack = 0.01f;
        float enter = 0.0f, leave = 1.0f;
        for (uint32_t k = 0; k < 3; ++k) {
            const float a = low[k] - kSlack - from[k], b = high[k] + kSlack - from[k];
            if (std::fabs(delta[k]) < 1e-6f) {
                if (a > 0.0f || b < 0.0f)
                    return false;
                continue;
            }
            const float x = a / delta[k], y = b / delta[k];
            enter = std::max(enter, std::min(x, y));
            leave = std::min(leave, std::max(x, y));
        }
        return enter <= leave + 1e-4f;
    }
    // The points of the picture, a bit each of kCoverWide x kCoverHigh, that the triangles cover nearer than `near`. In
    // (x, y, w) the eye is the origin and a point of the picture a straight ray from it.
    inline constexpr uint32_t kCoverWide = 9, kCoverHigh = 7;
    inline uint64_t cover(const std::array<float, 16> &m, const std::vector<bozo::render::Vertex> &vertices, float near, float wide)
    {
        constexpr float kHigh = 224.0f;
        uint64_t covered = 0;
        for (size_t i = 0; i + 2 < vertices.size(); i += 3) {
            std::array<std::array<float, 3>, 3> at;
            for (uint32_t k = 0; k < 3; ++k) {
                const auto &v = vertices[i + k];
                const auto row = [&](uint32_t r) { return m[r] * v.x + m[4 + r] * v.y + m[8 + r] * v.z + m[12 + r]; };
                at[k] = {row(0), row(1), row(3)};
            }
            if (std::min({at[0][2], at[1][2], at[2][2]}) > near || std::max({at[0][2], at[1][2], at[2][2]}) < 0.0f)
                continue;
            // Only the points in its box on the picture; all of them where it passes the eye.
            uint32_t x0 = 0, x1 = kCoverWide, y0 = 0, y1 = kCoverHigh;
            if (std::min({at[0][2], at[1][2], at[2][2]}) > 0.01f) {
                const auto box = [&](uint32_t axis, float half, uint32_t count, uint32_t &from, uint32_t &to) {
                    const float a = at[0][axis] / at[0][2], b = at[1][axis] / at[1][2], c = at[2][axis] / at[2][2];
                    const auto cell = [&](float v) { return std::clamp((v / half + 1.0f) * 0.5f * float(count) - 0.5f, -1.0f, float(count)); };
                    from = uint32_t(std::max(std::floor(cell(std::min({a, b, c}))), 0.0f));
                    to = uint32_t(std::clamp(std::ceil(cell(std::max({a, b, c}))) + 1.0f, 0.0f, float(count)));
                };
                box(0, wide, kCoverWide, x0, x1);
                box(1, kHigh, kCoverHigh, y0, y1);
            }
            for (uint32_t k = 0; k < kCoverWide * kCoverHigh; ++k) {
                const uint32_t column = k % kCoverWide, row = k / kCoverWide;
                if (column < x0 || column >= x1 || row < y0 || row >= y1 || covered >> k & 1)
                    continue;
                const float x = (2.0f * float(column) + 1.0f) / kCoverWide - 1.0f, y = (2.0f * float(row) + 1.0f) / kCoverHigh - 1.0f;
                if (freeBefore({0, 0, 0}, {x * wide * near, y * kHigh * near, near}, at[0], at[1], at[2]) < 1.0f)
                    covered |= uint64_t(1) << k;
            }
        }
        return covered;
    }
    // Whether any of a box lies between the eye and `near`: what lies wholly beyond or behind covers nothing.
    inline bool reaches(const std::array<float, 16> &m, const std::array<float, 3> &low, const std::array<float, 3> &high, float near)
    {
        float least = m[15], most = m[15];
        for (uint32_t k = 0; k < 3; ++k) {
            const float a = m[4 * k + 3] * low[k], b = m[4 * k + 3] * high[k];
            least += std::min(a, b);
            most += std::max(a, b);
        }
        return least <= near && most >= 0.0f;
    }
    // Most of the middle of the picture: the centre and the corners half way out, three of the five.
    inline bool fillsMiddle(uint64_t covered)
    {
        constexpr auto at = [](uint32_t x, uint32_t y) { return uint64_t(1) << (y * kCoverWide + x); };
        return std::popcount(covered & (at(4, 3) | at(2, 1) | at(6, 1) | at(2, 5) | at(6, 5))) >= 3;
    }
    // How solid a creature between the camera and the player is drawn: less from an eighth of the picture on, gone at a third.
    inline float solidity(uint64_t covered)
    {
        const float share = float(std::popcount(covered)) / float(kCoverWide * kCoverHigh);
        return std::clamp((1.0f / 3 - share) / (1.0f / 3 - 1.0f / 8), 0.0f, 1.0f);
    }
    // A stick's -1..1 with its dead zone taken out, slow near the middle.
    inline float stickCurve(float stick)
    {
        const float size = std::min(std::fabs(stick), 1.0f);
        return size < 0.12f ? 0.0f : std::copysign(std::pow((size - 0.12f) / 0.88f, 1.6f), stick);
    }
    // The skills (the game's numbers) that go in a direction: those whose cast takes the angle, the beam, the cones and
    // the arrows, and the blows that dash: Charge, Bash and Shield Bash. Healing, shields and other blows do not turn the player.
    inline bool aimedSkill(int32_t skill)
    {
        for (const int32_t aimed : {1, 4, 7, 8, 16, 17, 18, 20, 22, 23, 24, 31, 32, 34, 35, 36, 37, 42, 43, 44, 45, 46, 47, 49, 52, 56, 57, 58})
            if (skill == aimed)
                return true;
        return false;
    }

    // Those of them that show the crosshair by themselves: not the dashing blows, and not the arrows (43 to 47), which need a bow.
    inline bool shotSkill(int32_t skill)
    {
        return aimedSkill(skill) && skill != 34 && skill != 35 && skill != 49 && (skill < 43 || skill > 47);
    }

    void install(bozo::port::Registry &runtime);
    // Where these triangles cover the picture close to the camera, between it and the player: a creature or a palm leaf the
    // camera is in. The leaf is left out when it fills the middle, the creature fades. Only after frame(), and never with the classic camera.
    uint64_t closeCover(const std::array<float, 16> &matrix, const std::vector<bozo::render::Vertex> &vertices);
    uint64_t closeCover(const std::array<float, 16> &matrix, const std::vector<bozo::render::Vertex> &vertices,
                        const std::array<float, 3> &low, const std::array<float, 3> &high); // the vertices' box
    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt); // the crosshair
}
