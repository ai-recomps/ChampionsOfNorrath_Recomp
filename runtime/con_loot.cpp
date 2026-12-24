#include "con_loot.h"

#include "con_functions.h"
#include "con_mods.h"
#include "con_overlay.h"
#include "con_textures.h"
#include "con_widescreen.h"

#include "bozo/context.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <vector>

namespace con::loot
{
    namespace
    {
        // The game's objects by place: a list per 256-unit cell.
        constexpr uint32_t kMenuOpen = 0x3adc, kBrowserOpen = 0x3ad4; // below gp
        constexpr uint32_t kGrid = 0x004fc0c0u, kCells = 120u * 120u, kNodeObject = 0xcu;
        constexpr uint32_t kFlags = 0xcu, kPosition = 0x10u, kItem = 0x148u, kTakeable = 0x100000u;
        constexpr uint32_t kViewProjection = 0x0037ef30u, kEye = 0x0037ee80u;
        // Its item tables, 64 bytes an entry, and an item's description: prefix and suffix, then four attributes.
        constexpr uint32_t kNamed = 0x0031fbe0u, kNamedEnd = 0x0032b2e0u, kPlain = 0x0032b320u, kPlainEnd = 0x00331e20u;
        constexpr uint32_t kSuffix = 0x21u, kAttributes = 0x24u;
        constexpr int16_t kArmorBonus = 0xd, kDamageIncrease = 0x23; // attributes, in per cent: what an item's material gives it
        constexpr int16_t kMaterial[] = {kArmorBonus, 0xe, 0x14, 0x1d, kDamageIncrease, 0x24, 0x25}; // all a material brings, and 0xe the required level
        constexpr int16_t kFine = 200;                               // elven and better
        constexpr float kGuard = 1000.0f;
        constexpr uint32_t kPlayers = 0x00408600u, kPlayerSize = 0x5db0u, kPlayerObject = 0x5570u;
        constexpr uint32_t kGetName = 0x00101c30u, kItemStats = 0x001b49c8u, kPrinted = 0x007d03d8u; // kPrinted: the shop's count of lines, by player
        constexpr uint32_t kCount = 4u, kType = 0x1du, kSkill = 0x20u;     // of an item's description; of its entry: 0 weapon, 1 armour; 1 a blunt one
        constexpr uint32_t kLacking = 0x80050a40u;                         // the colour of a requirement not met
        constexpr float kNear = 110.0f, kNearHeight = 80.0f;
        constexpr int32_t kLayer = 3, kLine = 13;
        constexpr float kPad = 10.0f, kRule = 6.0f, kIcon = 14.0f, kWidest = 170.0f, kTextSize = 0.75f;
        constexpr float kReach = 48.0f;  // playerItemScan's: the box is then of the item it offers to pick up
        constexpr float kUnseen = 70.0f; // an item further than that and off the picture counts as this much further away

        // Worn items: a pointer by slot, weapons one for hand to hand and one for ranged.
        constexpr uint32_t kWorn = 0x5588u, kWornWeapon = 0x55c8u, kSlot = 0x1cu, kClass = 0x1eu;

        struct Look
        {
            uint32_t colour; // red in the low byte
            float height, strength;
            std::u16string_view name;
        };
        constexpr std::array<Look, 5> kLooks = {{ // by mods::Rarity
            {0xffffff, 70.0f, 0.30f, u"Common"},
            {0xff7028, 130.0f, 0.75f, u"Magic"},
            {0x20d8ff, 170.0f, 0.85f, u"Rare"},
            {0xff40b0, 200.0f, 0.95f, u"Unique"},
            {0x1070ff, 260.0f, 1.0f, u"Legendary"},
        }};

        std::mutex g_lock;
        std::string g_path;
        std::atomic<bool> g_on{true};
        std::array<float, 16> g_matrix{};
        std::vector<bozo::render::Vertex> g_vertices;
        std::array<uint32_t, 4> g_offered{}; // by player, the colour of the item in reach, 0 none or a common one

        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(value));
            return value;
        }

        // The game knows only magic (a suffix, "of Embers") and named items. Its random items also get a material (rusty, oak,
        // elven), which is an attribute like any other, and a required level: neither says anything until the material is a fine one.
        mods::Rarity rarity(const uint8_t *rdram, uint32_t item, bool named)
        {
            if (const mods::Item *own = mods::item(rdram, item))
                return own->rarity;
            if (mods::legendary(rdram, item))
                return mods::Rarity::Legendary;
            if (named)
                return mods::Rarity::Unique;
            bool magic = get<uint8_t>(rdram, item + kSuffix) != 0xff, fine = false;
            for (uint32_t i = 0; i < 4; ++i) {
                const auto attribute = get<int16_t>(rdram, item + kAttributes + i * 8);
                magic |= attribute != -1 && std::ranges::find(kMaterial, attribute) == std::end(kMaterial);
                fine |= (attribute == kArmorBonus || attribute == kDamageIncrease) && get<int16_t>(rdram, item + kAttributes + i * 8 + 2) >= kFine;
            }
            return magic && fine ? mods::Rarity::Rare : magic || fine ? mods::Rarity::Magic : mods::Rarity::Common;
        }

        // A line of the box: pieces beside each other, some behind a picture.
        struct Piece
        {
            std::u16string text;
            uint32_t colour;
            std::shared_ptr<const bozo::render::Texture> icon = nullptr;
        };
        using Line = std::vector<Piece>;

        // One number a player can compare: its words without the figures (or none, with a picture), the middle of a range.
        struct Stat
        {
            std::u16string name;
            double value;
            std::shared_ptr<const bozo::render::Texture> icon;
            bool lighter = false; // less is better
        };
        std::optional<Stat> stat(const Piece &piece, bool lighter)
        {
            Stat out{{}, 0.0, piece.icon, lighter};
            std::vector<double> values;
            const std::u16string &t = piece.text;
            for (size_t i = 0; i < t.size();) {
                const auto digit = [&](size_t at) { return at < t.size() && t[at] >= u'0' && t[at] <= u'9'; };
                const bool minus = t[i] == u'-' && digit(i + 1) && !(i && digit(i - 1));
                if (!digit(i) && !minus) {
                    if (t[i] != u'+' && !(t[i] == u'-' && i && digit(i - 1)))
                        out.name += t[i];
                    ++i;
                    continue;
                }
                std::string number;
                do
                    number += char(t[i++]);
                while (digit(i) || (i < t.size() && t[i] == u'.' && digit(i + 1)));
                values.push_back(std::strtod(number.c_str(), nullptr));
            }
            if (values.empty())
                return std::nullopt;
            for (const double value : values)
                out.value += value / double(values.size());
            return out;
        }

        struct Description
        {
            std::vector<Line> lines;
            size_t names = 0; // how many of them are its name
            std::vector<Stat> stats;
        };

        // The game's own words for an item, as its box in the shop writes them for this player: what they lack is red.
        Description describe(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t player, uint32_t item, uint32_t colour)
        {
            constexpr int32_t kX = 320, kTop = 100, kAttributesFrom = kTop + 0x28;
            std::vector<Line> lines;
            std::vector<overlay::Print> printed;
            const auto call = [&](uint32_t function, std::initializer_list<uint32_t> arguments) {
                R5900Context own = *ctx; // its own context: it runs through to its return
                setRegU32(&own, 29, (getRegU32(ctx, 29) - 0x200u) & ~0xfu);
                uint32_t reg = 4;
                for (const uint32_t value : arguments)
                    setRegU32(&own, reg++, value);
                bozo_call_indirect(rdram, &own, rt, function);
                return getRegU32(&own, 2);
            };
            std::u16string name;
            const uint32_t text = call(kGetName, {item, 1u});
            for (uint32_t i = 0; i < 128 && get<uint16_t>(rdram, text + i * 2); ++i)
                name += char16_t(get<uint16_t>(rdram, text + i * 2));
            if (const int32_t count = get<int16_t>(rdram, item + kCount); count > 1)
                for (const char c : " x" + std::to_string(count))
                    name += char16_t(c);
            const auto width = [&](std::u16string_view t) { return overlay::label(rdram, ctx, kLayer, 0, 0, t, 0, kTextSize); };
            while (width(name) > kWidest) { // onto more lines, at the last space that fits
                size_t space = name.size();
                do
                    space = space ? name.rfind(u' ', space - 1) : name.npos;
                while (space != name.npos && width(name.substr(0, space)) > kWidest);
                if (space == name.npos || !space)
                    break;
                lines.push_back({{name.substr(0, space), colour}});
                name.erase(0, space + 1);
            }
            lines.push_back({{name, colour}});
            const size_t names = lines.size();

            const auto count = get<uint32_t>(rdram, kPrinted + player * 4);
            overlay::record(&printed);
            call(kItemStats, {player, uint32_t(kX), uint32_t(kTop), item, 0x80u, 0x80u, 0u});
            overlay::record(nullptr);
            std::memcpy(rdram + kPrinted + player * 4, &count, sizeof(count));
            // First its numbers, on one line behind the menus' pictures: a weapon's weight and damage, an armour's armour and weight.
            using overlay::Icon;
            const uint32_t entry = get<uint32_t>(rdram, item);
            const int8_t type = get<int8_t>(rdram, entry + kType);
            std::vector<Icon> icons{Icon::Weight};
            if (type == 0)
                icons.push_back(get<uint32_t>(rdram, entry + kSkill) == 1 ? Icon::Blunt : Icon::Damage);
            else if (type == 1)
                icons.insert(icons.begin(), Icon::Armor);
            size_t numbers = 0;
            std::vector<Stat> stats;
            int32_t row = -1;
            for (overlay::Print &line : printed) {
                Piece piece{std::move(line.text), line.colour == kLacking ? 0x803030f0u : line.colour}; // the menus' red is too dark on the world
                const bool number = numbers < icons.size() && line.top < kAttributesFrom;
                if (number)
                    piece.icon = overlay::icon(icons[numbers++]);
                if (!piece.text.starts_with(u"Required"))
                    if (auto known = stat(piece, number && icons[numbers - 1] == Icon::Weight))
                        stats.push_back(std::move(*known));
                if ((number && numbers > 1) || (!number && line.top == row))
                    lines.back().push_back(std::move(piece));
                else
                    lines.push_back({std::move(piece)});
                row = line.top;
            }
            return {std::move(lines), names, std::move(stats)};
        }

        // What the player wears where this item would go: 0 none, nothing for what is not worn.
        std::optional<uint32_t> worn(const uint8_t *rdram, uint32_t player, uint32_t entry)
        {
            const uint32_t at = kPlayers + player * kPlayerSize;
            const auto type = get<uint8_t>(rdram, entry + kType), slot = get<uint8_t>(rdram, entry + kSlot);
            if (slot > 14) // 15: potions, stones and the like
                return std::nullopt;
            const auto in = [&](uint32_t s) { return get<uint32_t>(rdram, at + kWorn + s * 4); };
            if (type == 0 && slot != 8) { // 8: arrows
                const auto kind = get<uint8_t>(rdram, entry + kClass);
                return get<uint32_t>(rdram, at + kWornWeapon + (kind == 4 || kind == 6 ? 4u : 0u)); // bows, thrown ones
            }
            if (slot == 5 && in(5) && !in(6)) // a second ring goes on the free finger
                return 0u;
            return in(slot);
        }

        // How the item differs from the one worn: better green, worse red.
        std::vector<Line> compare(const std::vector<Stat> &now, const std::vector<Stat> &worn)
        {
            std::vector<Line> out(1);
            const auto add = [&](const Stat &s, double by) {
                if (std::fabs(by) < 0.05)
                    return;
                char figure[32];
                std::snprintf(figure, sizeof figure, "%+.1f", by);
                std::string text = figure;
                if (text.ends_with(".0"))
                    text.resize(text.size() - 2);
                std::u16string words(text.begin(), text.end());
                words = s.name.ends_with(u": ") ? s.name + words : words + s.name; // "Attack Bonus: +3", "+5 Strength Bonus"
                Piece piece{std::move(words), (by > 0) != s.lighter ? 0x8050d050u : 0x804040f0u, s.icon};
                if (s.icon)
                    out.front().push_back(std::move(piece)); // the numbers beside each other
                else
                    out.push_back({std::move(piece)});
            };
            const auto same = [](const Stat &s) { return [&s](const Stat &other) { return other.name == s.name && other.icon == s.icon; }; };
            for (const Stat &s : now) {
                const auto it = std::find_if(worn.begin(), worn.end(), same(s));
                add(s, s.value - (it == worn.end() ? 0.0 : it->value));
            }
            for (const Stat &s : worn)
                if (std::none_of(now.begin(), now.end(), same(s)))
                    add(s, -s.value);
            if (out.front().empty())
                out.erase(out.begin());
            return out;
        }

        // A place above an item on the 2D screen; w is not above 0 behind the camera.
        struct Spot
        {
            float x, y, w;
        };
        Spot spot(const std::array<float, 3> &at)
        {
            const auto &m = g_matrix;
            const auto row = [&](size_t i) { return at[0] * m[i] + at[1] * m[4 + i] + (at[2] + 20.0f) * m[8 + i] + m[12 + i]; };
            const float w = row(3); // the 3D's screen: centred, twice as wide in x
            return {320.0f + row(0) / w / 2, 224.0f + row(1) / w, w};
        }
        bool seen(const Spot &s) { return s.w > 0.0f && std::fabs(s.x - 320.0f) < 320.0f * widescreen::extent() && std::fabs(s.y - 224.0f) < 224.0f; }

        // The game's own window, as around its pause menu, at half its size; a rule across it at `rule` unless that is 0.
        void panel(const uint8_t *rdram, const R5900Context *ctx, float x0, float y0, float x1, float y1, float rule)
        {
            constexpr float kTile = 16.0f, kInset = 2.0f, kCut = 7.0f; // the fill stays inside the rope of the corners
            const auto tile = [&](const char *name) -> std::shared_ptr<const bozo::render::Texture> {
                const uint32_t address = textures::findResource(rdram, getRegU32(ctx, 28), "interfac.lmp", name);
                return address ? overlay::texture(rdram, ctx, address) : nullptr;
            };
            const auto middle = tile("tilecenter.tex");
            if (!middle)
                return overlay::box(kLayer, x0, y0, x1, y1, 0x60080808u);
            overlay::picture(kLayer, tile("tiletopleft.tex"), x0, y0, x0 + kTile, y0 + kTile);
            overlay::picture(kLayer, tile("tiletopright.tex"), x1 - kTile, y0, x1, y0 + kTile);
            overlay::picture(kLayer, tile("tilebotleft.tex"), x0, y1 - kTile, x0 + kTile, y1);
            overlay::picture(kLayer, tile("tilebotright.tex"), x1 - kTile, y1 - kTile, x1, y1);
            overlay::picture(kLayer, tile("tiletop.tex"), x0 + kTile, y0, x1 - kTile, y0 + kTile);
            overlay::picture(kLayer, tile("tilebot.tex"), x0 + kTile, y1 - kTile, x1 - kTile, y1);
            overlay::picture(kLayer, tile("tileleft.tex"), x0, y0 + kTile, x0 + kTile, y1 - kTile);
            overlay::picture(kLayer, tile("tileright.tex"), x1 - kTile, y0 + kTile, x1, y1 - kTile);

            using bozo::render::Vertex;
            const auto corner = [&](float x, float y, uint32_t colour) {
                Vertex v{};
                v.x = x, v.y = y;
                v.u = (x - x0) / 320.0f, v.v = (y - y0) / 224.0f;
                v.rgba = colour;
                return v;
            };
            const overlay::Clip all{-2000.0f, 0.0f, 2000.0f, 448.0f};
            if (rule != 0.0f) { // gold, gone at both ends
                const float half = (x0 + x1) / 2;
                std::vector<Vertex> line;
                for (const auto &[end, y] : {std::pair{x0 + kPad, rule}, std::pair{x1 - kPad, rule}})
                    for (const Vertex &v : {corner(end, y, 0x00486878u), corner(half, y, 0x80486878u), corner(half, y + 1, 0x80486878u),
                                            corner(end, y, 0x00486878u), corner(half, y + 1, 0x80486878u), corner(end, y + 1, 0x00486878u)})
                        line.push_back(v);
                overlay::queue(kLayer, nullptr, std::move(line), all);
            }
            const float l = x0 + kInset, r = x1 - kInset, t = y0 + kInset, b = y1 - kInset;
            const std::array<std::array<float, 2>, 8> edge = {{{l + kCut, t}, {r - kCut, t}, {r, t + kCut}, {r, b - kCut},
                                                               {r - kCut, b}, {l + kCut, b}, {l, b - kCut}, {l, t + kCut}}};
            std::vector<Vertex> fill;
            for (size_t i = 1; i + 1 < edge.size(); ++i)
                for (const size_t k : {size_t(0), i, i + 1})
                    fill.push_back(corner(edge[k][0], edge[k][1], 0x70505050u));
            overlay::queue(kLayer, middle, std::move(fill), all);
        }

        // The box over the item, on the picture.
        void tooltip(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t player, uint32_t object)
        {
            Spot place = spot(get<std::array<float, 3>>(rdram, object + kPosition));
            if (place.w <= 0.0f)
                place = {320.0f, 448.0f, 1.0f};
            const uint32_t item = object + kItem, entry = get<uint32_t>(rdram, item);
            const Look &look = kLooks[size_t(rarity(rdram, item, entry >= kNamed && entry < kNamedEnd))];
            const uint32_t colour = 0x80000000u | (look.colour >> 1 & 0x7f7f7fu); // 2D: 0x80 is full
            if (&look != &kLooks[0])
                g_offered[player] = colour;
            Description described = describe(rdram, ctx, rt, player, item, colour);
            std::vector<Line> &lines = described.lines;
            lines.insert(lines.begin() + ptrdiff_t(described.names), {{std::u16string(look.name), colour}});
            const size_t names = described.names + 1;
            if (const auto other = worn(rdram, player, entry)) {
                constexpr uint32_t kGrey = 0x80606870u;
                if (!*other)
                    lines.push_back({{u"Nothing worn there yet", kGrey}});
                else {
                    const Description own = describe(rdram, ctx, rt, player, *other, kGrey);
                    std::vector<Line> change = compare(described.stats, own.stats);
                    lines.push_back({{change.empty() ? u"As good as what you wear:" : u"Compared with what you wear:", kGrey}});
                    lines.insert(lines.end(), own.lines.begin(), own.lines.begin() + ptrdiff_t(own.names));
                    lines.insert(lines.end(), change.begin(), change.end());
                }
            }
            constexpr float kGap = 4.0f, kBetween = 12.0f; // after a picture, between pieces
            const auto width = [&](const Piece &piece) {
                return overlay::label(rdram, ctx, kLayer, 0, 0, piece.text, 0, kTextSize) + (piece.icon ? kIcon + kGap : 0.0f);
            };
            float wide = 0.0f;
            std::vector<float> widths;
            for (const Line &line : lines) {
                float sum = kBetween * float(line.size() - 1);
                for (const Piece &piece : line)
                    sum += width(piece);
                wide = std::max(wide, widths.emplace_back(sum));
            }
            const float half = wide / 2 + kPad, high = float(int32_t(lines.size()) * kLine) + (lines.size() > names ? kRule : 0.0f) + 2 * kPad - 2;
            const float edge = 320.0f * widescreen::extent() - half - 8.0f;
            const float x = 320.0f + std::clamp(place.x - 320.0f, -edge, edge);
            const float top = std::clamp(place.y - high, 8.0f, 440.0f - high);
            for (size_t i = 0; i < lines.size(); ++i) { // the 2D list draws the last queued first
                float at = x - widths[i] / 2;
                const float y = top + kPad - 5 + float(int32_t(i) * kLine) + (i >= names ? kRule : 0.0f);
                for (const Piece &piece : lines[i]) {
                    overlay::picture(kLayer, piece.icon, at, y + 4, at + kIcon, y + 4 + kIcon);
                    overlay::label(rdram, ctx, kLayer, at + (piece.icon ? kIcon + kGap : 0.0f), y, piece.text, piece.colour, kTextSize);
                    at += width(piece) + kBetween;
                }
            }
            panel(rdram, ctx, x - half, top, x + half, top + high, lines.size() > names ? top + kPad + float(int32_t(names) * kLine) + 1 : 0.0f);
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

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        g_vertices.clear();
        g_offered = {};
        struct Near
        {
            bool shown;
            std::array<float, 3> at;
            float distance = kNear;
            uint32_t object = 0;
        };
        std::array<Near, 4> near{};
        // msg_draw offers nothing to pick up while a menu or the save screen is open; the boxes would show behind those.
        const uint32_t gp = getRegU32(ctx, 28);
        const bool menu = get<uint32_t>(rdram, gp - kMenuOpen) || get<uint32_t>(rdram, gp - kBrowserOpen);
        const uint32_t panels = menu ? 0u : overlay::panels();
        for (uint32_t i = 0; i < near.size(); ++i) {
            const uint32_t object = get<uint32_t>(rdram, kPlayers + i * kPlayerSize + kPlayerObject);
            near[i].shown = (panels >> i & 1u) && object;
            near[i].at = get<std::array<float, 3>>(rdram, object + kPosition);
        }
        if (!beams() && !panels)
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
                if (!named && (entry < kPlain || entry >= kPlainEnd || ((entry - kPlain) & 63u)))
                    continue;
                const auto at = get<std::array<float, 3>>(rdram, object + kPosition);
                if (beams())
                    beam(at, eye, kLooks[size_t(rarity(rdram, object + kItem, named))]);
                const bool hidden = panels && !seen(spot(at));
                for (Near &player : near) {
                    float away = std::hypot(at[0] - player.at[0], at[1] - player.at[1], at[2] - player.at[2]);
                    if (hidden && away > kReach)
                        away += kUnseen;
                    if (player.shown && away < player.distance && std::fabs(at[2] - player.at[2]) < kNearHeight)
                        player.distance = away, player.object = object;
                }
            }
        }
        for (uint32_t i = 0; i < near.size(); ++i)
            if (near[i].object && std::none_of(near.begin(), near.begin() + i, [&](const Near &other) { return other.object == near[i].object; }))
                tooltip(rdram, ctx, rt, i, near[i].object);
    }

    uint32_t offered(uint32_t player) { return player < g_offered.size() ? g_offered[player] : 0u; }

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
