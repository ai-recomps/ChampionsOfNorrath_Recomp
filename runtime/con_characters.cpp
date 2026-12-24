// Characters and other posed models drawn natively: each model's meshes decoded once into rest positions with their joint
// weights, skinned on the CPU every draw by the pose the game built, drawn with the model-to-screen matrix it built.
#include "con_characters.h"

#include "con_camera.h"
#include "con_lights.h"
#include "con_simd.h"
#include "con_world.h"
#include "con_textures.h"

#include "bozo/context.h"
#include "bozo/libs/cd.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace con::characters
{
    namespace
    {
        constexpr uint32_t kRamMask = 0x1ffffffu, kMaxJoints = 64, kEnvironmentProgram = 0x44;
        // matMakeCharViewMatrix scales the depth row by 16 x 2^46 over matMakeViewMatrix's.
        constexpr float kCharacterDepth = 1.0f / 1125899906842624.0f;
        constexpr int32_t kModelOptions = -0x3964, kHaloDef = -0x396c, kHaloLayers = -0x3968;
        constexpr uint16_t kShellModel = 0x20;
        constexpr uint32_t kNoDepthWrite = 0x1, kNoColourWrite = 0x8, kNoDepthTest = 0x20;

        template <typename T>
        T guest(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & kRamMask), sizeof(T));
            return value;
        }

        struct Skinned
        {
            std::array<float, 3> position{};
            std::array<float, 3> normal{};
            std::array<float, 3> shell{};
            std::array<uint8_t, 4> joint{};
            std::array<float, 4> weight{};
            uint8_t joints = 0;
        };

        struct Corner
        {
            uint32_t vertex = 0;
            float u = 0, v = 0;
            bool environment = false;
        };

        struct Model
        {
            std::vector<Skinned> vertices;
            std::vector<Corner> corners;
            std::vector<uint32_t> meshOfCorner;
        };

        struct Unpack
        {
            uint32_t command = 0, count = 0, data = 0;
        };

        // One packet: rest positions, weights, then the strip the slot rows build, as triangles of vertex indices.
        void decodePacket(const uint8_t *rdram, const std::vector<Unpack> &u, const Unpack &uv, uint32_t mesh, bool environment,
                          Model &model)
        {
            if (u.size() < 6)
                return;
            const Unpack &positions = u[0], &rows = u[2];
            const Unpack *weights = nullptr, *copies = nullptr, *tags = nullptr, *shells = nullptr;
            for (size_t i = 3; i < u.size(); ++i) {
                const uint32_t kind = u[i].command & 0xf;
                if (kind == 0xe && !weights && !copies)
                    weights = &u[i];
                else if (kind == 0xd && !copies)
                    copies = &u[i];
                else if (kind == 0xc && copies && !tags)
                    tags = &u[i];
                else if (kind == 0xa && tags && !shells)
                    shells = &u[i];
            }
            if (!copies || !tags)
                return;
            const uint32_t count = positions.count, base = uint32_t(model.vertices.size());
            const Unpack &normals = u[1];
            for (uint32_t i = 0; i < count; ++i) {
                Skinned s;
                for (int k = 0; k < 3; ++k)
                    s.position[size_t(k)] = float(guest<int16_t>(rdram, positions.data + i * 6 + uint32_t(k) * 2)) / 16.0f;
                if (i < normals.count)
                    for (int k = 0; k < 3; ++k)
                        s.normal[size_t(k)] = float(guest<int8_t>(rdram, normals.data + i * 3 + uint32_t(k))) / 127.0f;
                if (shells && i < shells->count)
                    for (int k = 0; k < 3; ++k)
                        s.shell[size_t(k)] = float(guest<int8_t>(rdram, shells->data + i * 3 + uint32_t(k)));
                model.vertices.push_back(s);
            }
            if (weights) {
                uint32_t entry = 0;
                for (uint32_t i = 0; i < count && entry < weights->count;) {
                    const uint32_t at = weights->data + entry * 4;
                    const uint8_t j1 = guest<uint8_t>(rdram, at), w1 = guest<uint8_t>(rdram, at + 1);
                    const uint8_t j2 = guest<uint8_t>(rdram, at + 2), w2 = guest<uint8_t>(rdram, at + 3);
                    ++entry;
                    if (j2 == 0xff) {
                        for (uint32_t n = 0; n < w2 && i < count; ++n, ++i) {
                            Skinned &s = model.vertices[base + i];
                            s.joint[0] = uint8_t(j1 / 4);
                            s.weight[0] = 1.0f;
                            s.joints = 1;
                        }
                        continue;
                    }
                    Skinned &s = model.vertices[base + i];
                    s.joint[0] = uint8_t(j1 / 4);
                    s.weight[0] = float(w1) / 255.0f;
                    s.joint[1] = uint8_t(j2 / 4);
                    s.weight[1] = float(w2) / 255.0f;
                    s.joints = 2;
                    if (w1 + w2 != 255 && entry < weights->count) {
                        const uint32_t more = weights->data + entry * 4;
                        ++entry;
                        s.joint[2] = uint8_t(guest<uint8_t>(rdram, more) / 4);
                        s.weight[2] = float(guest<uint8_t>(rdram, more + 1)) / 255.0f;
                        s.joints = 3;
                        if (guest<uint8_t>(rdram, more + 2) != 0xff) {
                            s.joint[3] = uint8_t(guest<uint8_t>(rdram, more + 2) / 4);
                            s.weight[3] = float(guest<uint8_t>(rdram, more + 3)) / 255.0f;
                            s.joints = 4;
                        }
                    }
                    ++i;
                }
            }
            const uint32_t tag = guest<uint32_t>(rdram, tags->data), prim = guest<uint32_t>(rdram, tags->data + 4);
            const uint32_t strip = tag & 0x7fff, registers = prim >> 28;
            if (!registers || strip > uv.count || rows.count < count + 2)
                return;
            std::vector<int32_t> slot(strip, -1);
            std::vector<uint8_t> restart(strip, 0);
            const auto copy = [&](uint32_t source, uint32_t target) {
                if (source == target)
                    return;
                const uint32_t from = source / registers, to = (target & 0x7fff) / registers;
                if (from < strip && to < strip) {
                    slot[to] = slot[from];
                    restart[to] = (target & 0x8000) != 0;
                }
            };
            for (uint32_t r = 0; r < count; ++r) {
                const uint32_t row = rows.data + (r + 2) * 6;
                const uint16_t a = guest<uint16_t>(rdram, row);
                copy(guest<uint16_t>(rdram, row + 2), guest<uint16_t>(rdram, row + 4));
                const uint32_t to = (a & 0x7fffu) / registers;
                if (to < strip) {
                    slot[to] = int32_t(r);
                    restart[to] = (a & 0x8000) != 0;
                }
            }
            for (uint32_t r = 1; r < copies->count; ++r) {
                const uint32_t row = copies->data + r * 8;
                copy(guest<uint16_t>(rdram, row), guest<uint16_t>(rdram, row + 2));
                copy(guest<uint16_t>(rdram, row + 4), guest<uint16_t>(rdram, row + 6));
            }
            for (uint32_t p = 2; p < strip; ++p) {
                if (restart[p] || slot[p] < 0 || slot[p - 1] < 0 || slot[p - 2] < 0)
                    continue;
                if (slot[p] == slot[p - 1] || slot[p - 1] == slot[p - 2] || slot[p] == slot[p - 2])
                    continue;
                for (const uint32_t q : {p - 2, p - 1, p}) {
                    Corner c;
                    c.vertex = base + uint32_t(slot[q]);
                    c.u = float(guest<uint16_t>(rdram, uv.data + q * 4)) / 16.0f;
                    c.v = float(guest<uint16_t>(rdram, uv.data + q * 4 + 2)) / 16.0f;
                    c.environment = environment;
                    model.corners.push_back(c);
                    model.meshOfCorner.push_back(mesh);
                }
            }
        }

        void decodeMesh(const uint8_t *rdram, uint32_t at, uint32_t end, uint32_t mesh, Model &model)
        {
            std::vector<Unpack> unpacks;
            bool called = false;
            uint32_t program = 0;
            while (at + 4 <= end) {
                const uint32_t code = guest<uint32_t>(rdram, at);
                at += 4;
                const uint32_t command = (code >> 24) & 0x7f, number = (code >> 16) & 0xff, immediate = code & 0xffff;
                if (command >= 0x60) {
                    const uint32_t components = ((command >> 2) & 3) + 1, bits = 32u >> (command & 3);
                    const uint32_t count = number ? number : 256;
                    const Unpack block{command, count, at};
                    at += ((components * bits * count + 31) / 32) * 4;
                    if (called) {
                        decodePacket(rdram, unpacks, block, mesh, program == kEnvironmentProgram, model);
                        unpacks.clear();
                        called = false;
                    } else {
                        unpacks.push_back(block);
                    }
                } else if (command == 0x14 || command == 0x15 || command == 0x17) {
                    called = true;
                    program = immediate;
                } else if (command == 0x50 || command == 0x51) {
                    at += (immediate ? immediate : 0x10000u) * 16;
                } else if (command == 0x20) {
                    at += 4;
                } else if (command == 0x30 || command == 0x31) {
                    at += 16;
                } else if (command == 0x04) {
                    unpacks.clear();
                    called = false;
                }
            }
        }

        std::unique_ptr<Model> build(const uint8_t *rdram, uint32_t vif)
        {
            auto model = std::make_unique<Model>();
            const int32_t meshes = guest<int8_t>(rdram, vif + 0x12);
            const auto meshAt = [&](int32_t i) {
                const uint32_t offset = guest<uint32_t>(rdram, vif + 0x28 + uint32_t(i) * 4);
                return offset < vif ? vif + offset : offset;
            };
            for (int32_t i = 0; i < meshes && i < 64; ++i)
                decodeMesh(rdram, meshAt(i), meshAt(i + 1), uint32_t(i), *model);
            return model;
        }

        struct Joint
        {
            float r[3][3];
            float t[3];
        };

        // The same by columns, to pose a point with four-lane sums.
        struct Posing
        {
            con::simd::F4 x, y, z, t;
        };

        struct Draw
        {
            std::vector<bozo::render::Vertex> vertices;
            std::array<float, 3> low{-1e9f, -1e9f, -1e9f}, high{1e9f, 1e9f, 1e9f}; // a box the vertices lie in
            std::shared_ptr<const bozo::render::Texture> texture;
            bozo::render::Material material;
            std::array<float, 16> matrix{};
            bool background = false, shine = false; // shine: the environment or the halo, over or under the body
            bool effect = false; // a spell's glow
        };

        std::unordered_map<uint64_t, std::unique_ptr<Model>> g_models;
        std::vector<Draw> g_draws;
        uint32_t g_generation = 0;

        const Model &modelAt(const uint8_t *rdram, uint32_t vif)
        {
            uint64_t identity = 0xcbf29ce484222325ull ^ vif;
            for (uint32_t i = 0; i < 0x30; ++i)
                identity = (identity ^ rdram[(vif + 0x10 + i) & kRamMask]) * 0x100000001b3ull;
            auto &model = g_models[identity];
            if (!model)
                model = build(rdram, vif);
            return *model;
        }

        struct Painted
        {
            std::shared_ptr<const bozo::render::Texture> texture;
            bozo::render::Material material;
        };

        std::unordered_map<uint64_t, Painted> g_painted;

        const Painted *textureAt(const uint8_t *rdram, uint32_t tex, uint64_t alpha)
        {
            uint64_t key = (0x43484152ull << 32 | tex) ^ alpha * 0x9e3779b97f4a7c15ull;
            for (uint32_t i = 0; i < 16; ++i)
                key = (key ^ rdram[(tex + 0x80 + i * 32) & kRamMask]) * 0x100000001b3ull;
            if (const auto found = g_painted.find(key); found != g_painted.end())
                return &found->second;
            bozo::render::Texture source;
            if (!con::textures::decodeLump(rdram, tex, source) || !source.width || !source.height)
                return nullptr;
            Painted painted;
            auto texture = std::make_shared<bozo::render::Texture>(std::move(source));
            texture->asset = true;
            con::textures::modelBlend(alpha, *texture, painted.material);
            texture->key = key;
            texture->version = 1;
            painted.material.tex0 = key;
            painted.texture = texture;
            if (g_painted.size() > 2048)
                g_painted.clear();
            return &(g_painted[key] = std::move(painted));
        }
    }

    namespace
    {
        using Joints = std::array<Joint, kMaxJoints>;
        using con::lights::Lights;
        using con::lights::Vec3;

        struct Parent
        {
            Joints joints{};
            std::array<float, 16> matrix{};
            Lights lights;
            uint32_t options = 0;
            bool background = false;
            bool halo = true;
            bool effect = false;
        };

        std::unordered_map<uint32_t, Parent> g_parents;

        Joints identity()
        {
            Joints joints{};
            for (auto &j : joints)
                j.r[0][0] = j.r[1][1] = j.r[2][2] = 1.0f;
            return joints;
        }

        Joints readPose(const uint8_t *rdram, uint32_t state)
        {
            Joints joints = identity();
            const uint32_t pose = state ? guest<uint32_t>(rdram, state) : 0;
            if (!pose)
                return joints;
            const uint32_t count = std::min<uint32_t>(uint32_t(std::max<int16_t>(guest<int16_t>(rdram, pose + 8), 0)), kMaxJoints);
            for (uint32_t j = 0; j < count; ++j) {
                const uint32_t at = pose + 0x10 + j * 0x18;
                for (uint32_t row = 0; row < 3; ++row) {
                    for (uint32_t c = 0; c < 3; ++c)
                        joints[j].r[row][c] = float(guest<int16_t>(rdram, at + row * 8 + c * 2)) / 4096.0f;
                    joints[j].t[row] = float(guest<int16_t>(rdram, at + row * 8 + 6)) / 64.0f;
                }
            }
            return joints;
        }

        void emit(const uint8_t *rdram, uint32_t gp, const Parent &style, uint32_t vif, uint32_t tex, uint64_t shown, const Joints &joints,
                  const std::array<float, 16> &matrix, const Lights &lights);
    }

    void draw(const uint8_t *rdram, const R5900Context *ctx)
    {
        const uint32_t vif = getRegU32(ctx, 18), tex = getRegU32(ctx, 30), state = getRegU32(ctx, 19);
        Parent &parent = g_parents[vif];
        parent.joints = readPose(rdram, state);
        const uint32_t stack = getRegU32(ctx, 29);
        std::memcpy(parent.matrix.data(), rdram + ((stack + 0x20u) & kRamMask), sizeof(parent.matrix));
        parent.options = guest<uint32_t>(rdram, getRegU32(ctx, 28) + uint32_t(kModelOptions));
        parent.background = guest<int32_t>(rdram, stack + 0x70u) == 0;
        for (const uint32_t i : {2u, 6u, 10u, 14u})
            parent.matrix[i] *= kCharacterDepth;
        parent.lights = con::lights::forCharacter(rdram, getRegU32(ctx, 28),
                                 {guest<float>(rdram, stack), guest<float>(rdram, stack + 4), guest<float>(rdram, stack + 8)});
        emit(rdram, getRegU32(ctx, 28), parent, vif, tex, getRegU64(ctx, 21), parent.joints, parent.matrix, parent.lights);
    }

    void drawEffect(const uint8_t *rdram, const R5900Context *ctx)
    {
        Parent effect;
        effect.halo = false;
        effect.effect = true;
        effect.options = kNoDepthWrite; // its TEST_1: alpha never passes, colour only
        effect.joints = readPose(rdram, getRegU32(ctx, 21));
        std::memcpy(effect.matrix.data(), rdram + (getRegU32(ctx, 29) & kRamMask), sizeof(effect.matrix));
        for (const uint32_t i : {2u, 6u, 10u, 14u})
            effect.matrix[i] *= kCharacterDepth;
        effect.lights = con::lights::ambientOnly(rdram, getRegU32(ctx, 28));
        emit(rdram, getRegU32(ctx, 28), effect, getRegU32(ctx, 20), getRegU32(ctx, 30), getRegU64(ctx, 22), effect.joints, effect.matrix,
             effect.lights);
    }

    // A part worn or held by the model drawn last with that parent: worn parts (attach slot -1) take the parent's joints,
    // held ones its joint matrix times the parent's attach record, for every vertex.
    void drawAttachment(const uint8_t *rdram, const R5900Context *ctx)
    {
        const uint32_t part = getRegU32(ctx, 16), tex = getRegU32(ctx, 21), parentVif = getRegU32(ctx, 6);
        const auto found = g_parents.find(parentVif);
        if (!part || found == g_parents.end())
            return;
        const Parent &parent = found->second;
        const int8_t slot = guest<int8_t>(rdram, part + 0x13);
        if (slot < 0) {
            emit(rdram, getRegU32(ctx, 28), parent, part, tex, getRegU64(ctx, 18), parent.joints, parent.matrix, parent.lights);
            return;
        }
        const uint32_t table = parentVif + uint32_t(guest<uint8_t>(rdram, parentVif + 0x22)) * 16u + uint32_t(slot) * 0x34u;
        const int32_t jointIndex = std::clamp<int32_t>(guest<int32_t>(rdram, table), 0, int32_t(kMaxJoints) - 1);
        const Joint &j = parent.joints[size_t(jointIndex)];
        Joint attached{};
        float a[3][3], o[3];
        for (uint32_t row = 0; row < 3; ++row) {
            for (uint32_t c = 0; c < 3; ++c)
                a[row][c] = guest<float>(rdram, table + 4 + (row * 3 + c) * 4);
            o[row] = guest<float>(rdram, table + 0x28 + row * 4);
        }
        for (int row = 0; row < 3; ++row) {
            for (int c = 0; c < 3; ++c)
                attached.r[row][c] = j.r[row][0] * a[0][c] + j.r[row][1] * a[1][c] + j.r[row][2] * a[2][c];
            attached.t[row] = j.r[row][0] * o[0] + j.r[row][1] * o[1] + j.r[row][2] * o[2] + j.t[row];
        }
        Joints joints;
        joints.fill(attached);
        emit(rdram, getRegU32(ctx, 28), parent, part, tex, getRegU64(ctx, 18), joints, parent.matrix, parent.lights);
    }

    namespace
    {
    void emit(const uint8_t *rdram, uint32_t gp, const Parent &style, uint32_t vif, uint32_t tex, uint64_t shown, const Joints &joints,
              const std::array<float, 16> &matrix, const Lights &lights)
    {
        if (!vif || !tex)
            return;
        const Model *model = &modelAt(rdram, vif);
        if (model->corners.empty())
            return;
        const Painted *painted = textureAt(rdram, tex, guest<uint64_t>(rdram, vif + 0x18));
        if (!painted)
            return;
        const auto &texture = painted->texture;

        Vec3 length{};
        for (uint32_t k = 0; k < 3; ++k) {
            const float l = std::sqrt(matrix[k] * matrix[k] + matrix[4 + k] * matrix[4 + k] + matrix[8 + k] * matrix[8 + k]);
            length[k] = l > 0.0f ? 0.99f / l : 0.0f;
        }
        using con::simd::F4;
        std::array<Posing, kMaxJoints> posing;
        for (size_t j = 0; j < kMaxJoints; ++j) {
            const Joint &from = joints[j];
            const auto column = [&](int c) { return F4{from.r[0][c], from.r[1][c], from.r[2][c], 0.0f}; };
            posing[j] = {column(0), column(1), column(2), F4{from.t[0], from.t[1], from.t[2], 0.0f}};
        }
        // Kept from call to call (the game thread's only), not allocated for every model of every frame.
        static std::vector<F4> posed, shell;
        static std::vector<uint32_t> lit;
        static std::vector<std::array<float, 2>> reflected;
        posed.resize(model->vertices.size());
        lit.resize(model->vertices.size());
        reflected.resize(model->vertices.size());
        const con::lights::Shader shader(lights);
        const F4 right = con::simd::load4(&matrix[0]), down = con::simd::load4(&matrix[4]), ahead = con::simd::load4(&matrix[8]);
        const F4 unit = con::simd::load3(length);
        F4 low = con::simd::all(1e9f), high = con::simd::all(-1e9f);
        for (size_t i = 0; i < model->vertices.size(); ++i) {
            const Skinned &s = model->vertices[i];
            F4 out{}, normal{};
            const uint8_t used = s.joints ? s.joints : 1;
            for (uint8_t k = 0; k < used; ++k) {
                const Posing &j = posing[std::min<uint32_t>(s.joint[k], kMaxJoints - 1)];
                const float w = s.joints ? s.weight[k] : 1.0f;
                out += w * (j.x * s.position[0] + j.y * s.position[1] + j.z * s.position[2] + j.t);
                normal += w * (j.x * s.normal[0] + j.y * s.normal[1] + j.z * s.normal[2]);
            }
            posed[i] = out;
            low = con::simd::least(low, out);
            high = con::simd::most(high, out);
            const F4 camera = (right * normal[0] + down * normal[1] + ahead * normal[2]) * unit;
            lit[i] = shader(camera);
            reflected[i] = {192.0f + 64.0f * camera[0], 192.0f + 64.0f * camera[1]};
        }

        Draw d;
        d.texture = texture;
        d.material = painted->material;
        d.matrix = matrix;
        d.low = {low[0], low[1], low[2]};
        d.high = {high[0], high[1], high[2]};
        d.vertices.reserve(model->corners.size());
        const float width = float(texture->width), height = float(texture->height);
        for (size_t i = 0; i < model->corners.size(); i += 3) {
            if (!(shown >> model->meshOfCorner[i] & 1))
                continue;
            for (size_t k = 0; k < 3; ++k) {
                const Corner &c = model->corners[i + k];
                bozo::render::Vertex v;
                v.x = posed[c.vertex][0];
                v.y = posed[c.vertex][1];
                v.z = posed[c.vertex][2];
                v.u = c.u / width;
                v.v = c.v / height;
                v.rgba = lit[c.vertex];
                d.vertices.push_back(v);
            }
        }
        const auto environment = con::world::environment(rdram, gp);
        Draw e;
        e.shine = true;
        if (environment) {
            e.texture = environment;
            e.material.tex0 = environment->key;
            e.material.gsBlend = true;
            e.material.blendA = 0;
            e.material.blendB = 1;
            e.material.blendC = 2;
            e.material.blendD = 1;
            e.material.blendFix = guest<uint8_t>(rdram, vif + 0x20);
            e.matrix = matrix;
            e.low = d.low;
            e.high = d.high;
            for (size_t i = 0; i < model->corners.size(); i += 3) {
                if (!(shown >> model->meshOfCorner[i] & 1) || !model->corners[i].environment)
                    continue;
                for (size_t k = 0; k < 3; ++k) {
                    const Corner &c = model->corners[i + k];
                    bozo::render::Vertex v;
                    v.x = posed[c.vertex][0];
                    v.y = posed[c.vertex][1];
                    v.z = posed[c.vertex][2];
                    v.u = reflected[c.vertex][0] / float(environment->width);
                    v.v = reflected[c.vertex][1] / float(environment->height);
                    v.rgba = lit[c.vertex];
                    e.vertices.push_back(v);
                }
            }
        }
        Draw halo;
        halo.shine = true;
        const uint32_t haloDef = guest<uint32_t>(rdram, gp + uint32_t(kHaloDef));
        const int32_t haloLayers = int32_t(guest<uint32_t>(rdram, gp + uint32_t(kHaloLayers)));
        if (style.halo && (guest<uint16_t>(rdram, vif + 0x10) & kShellModel) && haloDef && haloLayers > 0) {
            halo.texture = texture;
            halo.material = painted->material;
            halo.material.blend = bozo::render::Material::Blend::Additive;
            halo.material.alphaTest = false;
            halo.material.depthWrite = false;
            halo.matrix = matrix;
            for (int32_t layer = 0; layer < std::min(haloLayers, 8); ++layer) {
                const uint32_t record = haloDef + uint32_t(layer) * 8u;
                const uint32_t colour = guest<uint32_t>(rdram, record);
                const float push = guest<float>(rdram, record + 4) / 32768.0f;
                shell.resize(model->vertices.size());
                for (size_t i = 0; i < model->vertices.size(); ++i) {
                    const Skinned &s = model->vertices[i];
                    const Vec3 at{s.position[0] + s.shell[0] * push, s.position[1] + s.shell[1] * push, s.position[2] + s.shell[2] * push};
                    F4 out{};
                    const uint8_t used = s.joints ? s.joints : 1;
                    for (uint8_t k = 0; k < used; ++k) {
                        const Posing &j = posing[std::min<uint32_t>(s.joint[k], kMaxJoints - 1)];
                        out += (s.joints ? s.weight[k] : 1.0f) * (j.x * at[0] + j.y * at[1] + j.z * at[2] + j.t);
                    }
                    shell[i] = out;
                }
                for (size_t i = 0; i < model->corners.size(); i += 3) {
                    if (!(shown >> model->meshOfCorner[i] & 1))
                        continue;
                    for (size_t k = 0; k < 3; ++k) {
                        const Corner &c = model->corners[i + k];
                        bozo::render::Vertex v;
                        v.x = shell[c.vertex][0];
                        v.y = shell[c.vertex][1];
                        v.z = shell[c.vertex][2];
                        v.u = c.u / width;
                        v.v = c.v / height;
                        v.rgba = colour;
                        halo.vertices.push_back(v);
                    }
                }
            }
        }
        for (Draw *draw : {&e, &d, &halo}) {
            draw->background = style.background;
            draw->effect = style.effect;
            if (style.options & kNoDepthWrite)
                draw->material.depthWrite = false;
            if (style.options & kNoDepthTest)
                draw->material.depthTest = false;
            if (style.options & kNoColourWrite)
                draw->material.colourMask = 0;
        }
        if (!e.vertices.empty())
            g_draws.push_back(std::move(e));
        if (!d.vertices.empty())
            g_draws.push_back(std::move(d));
        if (!halo.vertices.empty())
            g_draws.push_back(std::move(halo));
    }
    }

    namespace
    {
        // The texture for a plain alpha blend. Most models draw colour + target * alpha, where a low alpha is solid.
        std::shared_ptr<const bozo::render::Texture> plain(const Painted &painted)
        {
            if (painted.material.blend != bozo::render::Material::Blend::DestinationBySource)
                return painted.texture;
            static std::unordered_map<uint64_t, std::shared_ptr<const bozo::render::Texture>> converted;
            const uint64_t key = painted.texture->key ^ 0x504c41494eull;
            if (const auto found = converted.find(key); found != converted.end())
                return found->second;
            auto texture = std::make_shared<bozo::render::Texture>(*painted.texture);
            texture->key = key;
            for (uint32_t &texel : texture->rgba) {
                const uint32_t opacity = 0x80u - std::min(texel >> 24, 0x7fu);
                uint32_t out = opacity << 24;
                for (uint32_t shift = 0; shift < 24; shift += 8)
                    out |= std::min((texel >> shift & 0xffu) * 0x80u / opacity, 0xffu) << shift;
                texel = out;
            }
            if (converted.size() > 256)
                converted.clear();
            return converted[key] = std::move(texture);
        }
    }

    Still still(const uint8_t *rdram, uint32_t vif, uint32_t tex)
    {
        Still out;
        const Model &model = modelAt(rdram, vif);
        const Painted *painted = textureAt(rdram, tex, guest<uint64_t>(rdram, vif + 0x18));
        if (!painted)
            return out;
        out.texture = plain(*painted);
        const uint64_t hidden = guest<uint64_t>(rdram, vif + 8);
        for (size_t i = 0; i < model.corners.size(); ++i) {
            if (hidden >> model.meshOfCorner[i] & 1)
                continue;
            const Corner &c = model.corners[i];
            const Skinned &s = model.vertices[c.vertex];
            bozo::render::Vertex v;
            v.x = s.position[0];
            v.y = s.position[1];
            v.z = s.position[2];
            v.u = c.u / float(out.texture->width);
            v.v = c.v / float(out.texture->height);
            out.corners.push_back(v);
            out.normals.push_back(s.normal);
        }
        return out;
    }

    namespace
    {
        // A file of parts (.DAT) and its directory (.HDR): a count, then {records, name, record count} per part, sorted out
        // by a number in its {id, sectors, first sector} records: a texture's, then its model's.
        struct Parts
        {
            bozo::libs::DiscImage disc;
            uint32_t sector = 0;
            std::vector<uint8_t> directory;

            explicit Parts(const std::string &name)
            {
                std::string error;
                uint32_t at = 0, bytes = 0;
                const auto find = [&](const std::string &path) { return disc.findFile(path, at, bytes, 0) || disc.findFile(path, at, bytes, 1); };
                if (!disc.open(con::world::discImage(), error) || !find("BG/DATA/" + name + ".HDR"))
                    return;
                const uint32_t sectors = (bytes + bozo::libs::kSectorBytes - 1) / bozo::libs::kSectorBytes;
                directory.resize(size_t(sectors) * bozo::libs::kSectorBytes);
                if (!disc.read(at, sectors, directory.data()) || !find("BG/DATA/" + name + ".DAT"))
                    directory.clear();
                sector = at;
            }

            uint32_t word(size_t at) const
            {
                uint32_t value = 0;
                if (at + 4 <= directory.size())
                    std::memcpy(&value, directory.data() + at, 4);
                return value;
            }

            // eqFind: the directory's offset of the part's texture record, 0 when it has none.
            uint32_t find(const std::string &part, int16_t id) const
            {
                for (uint32_t i = 0; i < word(0) && 4 + i * 12 < directory.size(); ++i) {
                    const uint32_t records = word(4 + i * 12), name = word(8 + i * 12), count = word(12 + i * 12);
                    if (name + part.size() >= directory.size() || std::memcmp(directory.data() + name, part.c_str(), part.size() + 1))
                        continue;
                    for (uint32_t k = 0; k + 1 < count; ++k)
                        if (int16_t(word(records + k * 8)) == id)
                            return records + k * 8;
                    return 0;
                }
                return 0;
            }
        };

        Still load(const std::string &name)
        {
            static Parts held("WCACHE"), worn("EQCACHE");
            const size_t digits = name.find_last_not_of("0123456789") + 1;
            const int16_t id = digits < name.size() ? int16_t(std::strtol(name.c_str() + digits, nullptr, 10)) : int16_t(-1);
            for (Parts *parts : {&held, &worn}) {
                const uint32_t record = parts->find(name.substr(0, digits), id);
                if (!record)
                    continue;
                const uint32_t first = parts->word(record + 4), model = parts->word(record + 12);
                const uint32_t sectors = model - first + (parts->word(record + 8) >> 16);
                if (model <= first || sectors > 1024)
                    return {};
                // Its own address among the models': their caches go by it.
                static uint32_t serial = 0;
                const uint32_t tex = 0x100u * (1 + serial++ % 4096), vif = tex + (model - first) * bozo::libs::kSectorBytes;
                std::vector<uint8_t> memory(tex + size_t(sectors) * bozo::libs::kSectorBytes);
                if (!parts->disc.read(parts->sector + first, sectors, memory.data() + tex))
                    return {};
                // modelInitModel
                const uint32_t meshes = std::max<uint32_t>(memory[vif + 0x26], 1) * (memory[vif + 0x12] + 1u);
                if (vif + 0x28 + meshes * 4 > memory.size())
                    return {};
                for (uint32_t i = 0; i < meshes; ++i) {
                    const uint32_t at = vif + 0x28 + i * 4, mesh = guest<uint32_t>(memory.data(), at) + vif;
                    if (mesh > memory.size())
                        return {};
                    std::memcpy(memory.data() + at, &mesh, 4);
                }
                Still out = still(memory.data(), vif, tex);
                out.worn = parts == &worn;
                return out;
            }
            return {};
        }
    }

    const Still &equipment(const std::string &name)
    {
        static std::unordered_map<std::string, Still> loaded;
        if (const auto found = loaded.find(name); found != loaded.end())
            return found->second;
        if (loaded.size() > 64)
            loaded.clear();
        return loaded[name] = load(name);
    }

    void submit(bool background)
    {
        auto &renderer = bozo::render::Renderer::instance();
        std::map<std::array<float, 16>, uint64_t> covered; // a creature's parts all have its matrix: the whole of it fades
        for (const Draw &d : g_draws)
            if (!d.background && !background && !d.effect)
                if (const uint64_t cover = con::camera::closeCover(d.matrix, d.vertices, d.low, d.high))
                    covered[d.matrix] |= cover;
        std::erase_if(covered, [](const auto &c) { return con::camera::solidity(c.second) == 1.0f; });
        // A level's mist and sky first: shells around the camera without a depth. Kelethin lists its gate before them, and they
        // were painted over it.
        const auto shell = [](const Draw &d) { return d.background && !d.shine && !d.material.depthWrite; };
        for (const bool shells : {true, false})
            for (const Draw &d : g_draws)
                if (d.background == background && !d.effect && shell(d) == shells && (background || !covered.contains(d.matrix)))
                    renderer.draw(d.material, d.matrix.data(), d.vertices.data(), uint32_t(d.vertices.size()), d.texture);
        // Its depth first, so that only its front shows. Without its shine and halo.
        for (const bool colour : {false, true})
            for (const Draw &d : g_draws) {
                const auto found = covered.find(d.matrix);
                if (found == covered.end() || d.background || d.shine || d.effect)
                    continue;
                const auto fix = uint8_t(128.0f * con::camera::solidity(found->second));
                if (!fix)
                    continue;
                auto material = d.material;
                if (colour) {
                    material.gsBlend = true;
                    material.blendA = 0;
                    material.blendB = 1;
                    material.blendC = 2;
                    material.blendD = 1;
                    material.blendFix = fix;
                }
                else
                    material.colourMask = 0;
                renderer.draw(material, d.matrix.data(), d.vertices.data(), uint32_t(d.vertices.size()), d.texture);
            }
        // Spell glows: the game's layer 3, over the characters' layer 1.
        for (const Draw &d : g_draws)
            if (d.effect && d.background == background)
                renderer.draw(d.material, d.matrix.data(), d.vertices.data(), uint32_t(d.vertices.size()), d.texture);
    }

    size_t pending() { return g_draws.size(); }

    void clear()
    {
        g_draws.clear();
        g_parents.clear();
        if (++g_generation % 3600 == 0)
            g_models.clear();
    }

    void stateLoaded()
    {
        clear();
        g_models.clear();
        g_painted.clear();
    }
}
