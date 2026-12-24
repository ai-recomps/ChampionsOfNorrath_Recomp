#include "con_textures.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string>
#include <utility>

namespace con::textures
{
    namespace
    {
        constexpr uint16_t kVq = 0x0001, kTiles = 0x0100;
        constexpr uint32_t kHeader = 0x40, kBlock = 16;
        constexpr uint32_t kPaletteBytes = 0x400, kSuccessors = 0x400, kCodeCount = 0xc00;
        constexpr int kMaxCode = 16, kFastBits = 8;

        struct Bytes
        {
            const uint8_t *data;
            size_t size;
            bool has(size_t offset, size_t count) const { return offset <= size && count <= size - offset; }
            uint16_t u16(size_t offset) const
            {
                uint16_t value;
                std::memcpy(&value, data + offset, 2);
                return value;
            }
            uint32_t u32(size_t offset) const
            {
                uint32_t value;
                std::memcpy(&value, data + offset, 4);
                return value;
            }
        };

        class VqBits
        {
        public:
            VqBits(Bytes cell, size_t offset) : cell_(cell), at_(offset) {}
            uint32_t peek()
            {
                while (count_ < 32) {
                    const uint64_t byte = at_ < cell_.size ? cell_.data[at_] : 0;
                    ++at_;
                    buffer_ |= byte << (56 - count_);
                    count_ += 8;
                }
                return uint32_t(buffer_ >> 32);
            }
            void skip(int bits)
            {
                buffer_ = bits >= 64 ? 0 : buffer_ << bits;
                count_ -= bits;
            }
            uint32_t raw(int bits)
            {
                if (!bits)
                    return 0;
                const uint32_t value = peek() >> (32 - bits);
                skip(bits);
                return value;
            }

        private:
            Bytes cell_;
            size_t at_;
            uint64_t buffer_ = 0;
            int count_ = 0;
        };

        struct VqHuffman
        {
            int shortest = 0;
            std::vector<std::pair<uint32_t, int32_t>> levels;

            bool read(Bytes cell, size_t &offset)
            {
                if (!cell.has(offset, 4))
                    return false;
                shortest = int32_t(cell.u32(offset));
                offset += 4;
                for (;;) {
                    if (!cell.has(offset, 8))
                        return false;
                    const uint32_t limit = cell.u32(offset);
                    const int32_t index = int32_t(cell.u32(offset + 4));
                    offset += 8;
                    if (index == -1)
                        break;
                    levels.emplace_back(limit, index);
                }
                return shortest >= 0 && !levels.empty() && shortest + int(levels.size()) - 1 <= 32;
            }
            int32_t decode(VqBits &bits) const
            {
                const uint32_t window = bits.peek();
                size_t level = 0;
                for (size_t i = 0; i < levels.size(); ++i)
                    if (levels[i].first <= window)
                        level = i;
                const auto &[limit, index] = levels[level];
                const int length = shortest + int(level);
                bits.skip(length);
                return index + int32_t((uint64_t(window - limit)) >> (32 - length));
            }
        };

        uint32_t fieldBits(uint32_t count)
        {
            uint32_t bits = 0;
            for (; count; count >>= 1)
                ++bits;
            return std::max(bits, 1u);
        }

        uint32_t clutOrder(uint32_t index)
        {
            return (index & ~0x18u) | (index & 0x08u) << 1 | (index & 0x10u) >> 1;
        }
    }

    struct Cell::Tables
    {
        std::array<uint32_t, 256> palette{};
        VqHuffman vectors;
        std::vector<std::array<uint8_t, 4>> codebook;

        const uint8_t *successors = nullptr;
        std::vector<uint16_t> symbols;
        std::array<int32_t, kMaxCode + 1> first{}, last{};
        std::array<std::pair<uint16_t, uint8_t>, 1u << kFastBits> fast{};

        bool readVq(Bytes cell, uint32_t offset)
        {
            if (!cell.has(offset, 4))
                return false;
            const uint32_t colours = cell.u16(offset), count = cell.u16(offset + 2);
            size_t at = size_t(offset) + 4;
            if (colours > palette.size() || !cell.has(at, colours * 4u))
                return false;
            std::memcpy(palette.data(), cell.data + at, colours * 4u);
            at += colours * 4u;
            VqHuffman texels;
            if (!texels.read(cell, at) || !vectors.read(cell, at))
                return false;
            VqBits bits(cell, at);
            codebook.resize(count);
            for (auto &vector : codebook)
                for (auto &texel : vector) {
                    const int32_t symbol = texels.decode(bits);
                    if (symbol < 0 || symbol > 255)
                        return false;
                    texel = uint8_t(symbol);
                }
            return true;
        }

        bool readTiles(Bytes cell, uint32_t offset)
        {
            if (!cell.has(offset, kCodeCount + 4))
                return false;
            for (uint32_t i = 0; i < palette.size(); ++i)
                palette[i] = cell.u32(size_t(offset) + clutOrder(i) * 4);
            successors = cell.data + offset + kSuccessors;
            const uint32_t count = cell.u32(size_t(offset) + kCodeCount);
            const size_t at = size_t(offset) + kCodeCount + 4;
            const size_t firstAt = at + size_t(count) * 2, lastAt = firstAt + 18 * 4;
            if (!cell.has(lastAt, 17 * 4))
                return false;
            symbols.resize(count);
            std::memcpy(symbols.data(), cell.data + at, size_t(count) * 2);
            for (int k = 0; k <= kMaxCode; ++k) {
                first[k] = int32_t(cell.u32(firstAt + size_t(k) * 4));
                last[k] = int32_t(cell.u32(lastAt + size_t(k) * 4));
            }
            for (uint32_t prefix = 0; prefix < fast.size(); ++prefix)
                for (int k = 1; k <= kFastBits; ++k) {
                    const int32_t top = int32_t(prefix >> (kFastBits - k));
                    if (last[k] >= top) {
                        const int64_t symbol = int64_t(top) + first[k];
                        if (symbol < 0 || symbol >= int64_t(count))
                            return false;
                        fast[prefix] = {symbols[size_t(symbol)], uint8_t(k)};
                        break;
                    }
                }
            return true;
        }

        bool tile(Bytes cell, uint32_t offset, uint8_t *texels) const
        {
            static constexpr int kNeighbours[5] = {-1, -16, -17, -15, -2};
            uint32_t position = 0;
            uint8_t previous = 0;
            for (int i = 0; i < 256; ++i) {
                const size_t word = size_t(offset) + (position >> 4) * 2;
                if (!cell.has(word, 4))
                    return false;
                const uint32_t window = uint32_t(cell.u16(word)) << 16 | cell.u16(word + 2);
                const uint32_t top = (window << (position & 15)) >> 16;
                uint32_t symbol = fast[top >> 8].first;
                int length = fast[top >> 8].second;
                if (!length) {
                    length = kFastBits + 1;
                    while (length <= kMaxCode && last[length] < int32_t(top >> (16 - length)))
                        ++length;
                    if (length > kMaxCode)
                        return false;
                    const int64_t at = int64_t(top >> (16 - length)) + first[length];
                    if (at < 0 || at >= int64_t(symbols.size()))
                        return false;
                    symbol = symbols[size_t(at)];
                }
                position += uint32_t(length);
                uint8_t value;
                if (symbol < 0x100) {
                    value = uint8_t(symbol);
                } else if (symbol < 0x105) {
                    const int from = i + kNeighbours[symbol - 0x100];
                    if (from < 0)
                        return false;
                    value = texels[from];
                } else if (symbol < 0x10d) {
                    value = successors[size_t(previous) * 8 + (symbol - 0x105)];
                } else {
                    return false;
                }
                texels[i] = value;
                previous = value;
            }
            return true;
        }
    };

    Cell::Cell(std::vector<uint8_t> bytes) : bytes_(std::move(bytes)) {}
    Cell::~Cell() = default;

    uint32_t Cell::count() const
    {
        const Bytes cell{bytes_.data(), bytes_.size()};
        return cell.has(0, 4) ? cell.u32(0) : 0;
    }

    bool Cell::decode(uint32_t index, bozo::render::Texture &out)
    {
        const Bytes cell{bytes_.data(), bytes_.size()};
        if (index >= count())
            return false;
        const size_t header = size_t(index + 1) * kHeader;
        if (!cell.has(header, kHeader))
            return false;
        const uint32_t width = cell.u16(header), height = cell.u16(header + 2);
        const uint16_t flags = cell.u16(header + 8);
        const uint32_t payload = cell.u32(header + 0x10);
        if (!(flags & (kVq | kTiles)) || !cell.has(payload, 4))
            return false;
        const uint32_t shared = cell.u32(payload);

        auto &slot = tables_[shared];
        if (!slot) {
            auto tables = std::make_unique<Tables>();
            if (!((flags & kVq) ? tables->readVq(cell, shared) : tables->readTiles(cell, shared))) {
                tables_.erase(shared);
                return false;
            }
            slot = std::move(tables);
        }
        const Tables &tables = *slot;

        out.width = width;
        out.height = height;
        out.rgba.assign(size_t(width) * height, tables.palette[0]);

        if (flags & kVq) {
            const uint32_t xBits = fieldBits((width + kBlock - 1) / kBlock), yBits = fieldBits((height + kBlock - 1) / kBlock);
            VqBits bits(cell, size_t(payload) + 4);
            for (;;) {
                const uint32_t x0 = bits.raw(xBits), y0 = bits.raw(yBits), x1 = bits.raw(xBits), y1 = bits.raw(yBits);
                if (x1 < x0 || (x1 == x0 && y1 <= y0))
                    return true;
                for (uint32_t blockY = y0; blockY < y1; ++blockY)
                    for (uint32_t blockX = x0; blockX < x1; ++blockX) {
                        const uint32_t left = blockX * kBlock, top = blockY * kBlock;
                        const uint32_t right = std::min(left + kBlock, width), bottom = std::min(top + kBlock, height);
                        VqBits reference(cell, 0);
                        VqBits *source = &bits;
                        if (bits.raw(1)) {
                            const uint32_t at = bits.raw(24);
                            reference = VqBits(cell, at >> 3);
                            reference.raw(int(at & 7));
                            reference.raw(1);
                            source = &reference;
                        }
                        for (uint32_t y = top; y < bottom; y += 2)
                            for (uint32_t x = left; x < right; x += 2) {
                                const int32_t vector = tables.vectors.decode(*source);
                                if (vector < 0 || size_t(vector) >= tables.codebook.size())
                                    return false;
                                const auto &texels = tables.codebook[size_t(vector)];
                                for (uint32_t k = 0; k < 4; ++k) {
                                    const uint32_t px = x + (k & 1), py = y + (k >> 1);
                                    if (px < right && py < bottom)
                                        out.rgba[size_t(py) * width + px] = tables.palette[texels[k]];
                                }
                            }
                    }
            }
        }

        size_t at = size_t(payload) + 4;
        for (;;) {
            if (!cell.has(at, 1))
                return false;
            if (cell.data[at] == 0xff)
                return true;
            if (!cell.has(at, 4))
                return false;
            const int x0 = int8_t(cell.data[at]), y0 = int8_t(cell.data[at + 1]);
            const int x1 = int8_t(cell.data[at + 2]), y1 = int8_t(cell.data[at + 3]);
            at += 4;
            if (x0 < 0 || y0 < 0)
                return false;
            for (int blockY = y0; blockY <= y1; ++blockY)
                for (int blockX = x0; blockX <= x1; ++blockX) {
                    if (!cell.has(at, 4))
                        return false;
                    uint8_t texels[256];
                    if (!tables.tile(cell, cell.u32(at), texels))
                        return false;
                    at += 4;
                    const uint32_t left = uint32_t(blockX) * kBlock, top = uint32_t(blockY) * kBlock;
                    for (uint32_t y = top; y < std::min(top + kBlock, height); ++y)
                        for (uint32_t x = left; x < std::min(left + kBlock, width); ++x)
                            out.rgba[size_t(y) * width + x] = tables.palette[texels[(y - top) * kBlock + (x - left)]];
                }
        }
    }

    namespace
    {
        constexpr uint32_t kRamBytes = 0x2000000u;
        constexpr uint16_t kRelocated = 0xa7fb;
        constexpr uint32_t kT32 = 0x00, kT8 = 0x13, kT4 = 0x14;

        struct Upload
        {
            uint32_t format = 0, x = 0, y = 0, width = 0, height = 0;
            size_t data = 0;
        };

        bool readUploads(Bytes memory, size_t at, size_t end, std::vector<Upload> &uploads)
        {
            Upload current;
            while (at + 16 <= end) {
                if (!memory.has(at, 16))
                    return false;
                uint64_t tag;
                std::memcpy(&tag, memory.data + at, 8);
                at += 16;
                const uint32_t loops = uint32_t(tag & 0x7fff), kind = uint32_t(tag >> 58) & 3, registers = uint32_t(tag >> 60) & 15;
                if (kind == 0) {
                    const size_t entries = size_t(loops) * (registers ? registers : 16);
                    if (!memory.has(at, entries * 16))
                        return false;
                    for (size_t i = 0; i < entries; ++i, at += 16) {
                        uint64_t value, id;
                        std::memcpy(&value, memory.data + at, 8);
                        std::memcpy(&id, memory.data + at + 8, 8);
                        if ((id & 0xff) == 0x50)
                            current.format = uint32_t(value >> 56) & 63;
                        else if ((id & 0xff) == 0x51) {
                            current.x = uint32_t(value >> 32) & 0x7ff;
                            current.y = uint32_t(value >> 48) & 0x7ff;
                        } else if ((id & 0xff) == 0x52) {
                            current.width = uint32_t(value) & 0xfff;
                            current.height = uint32_t(value >> 32) & 0xfff;
                        }
                    }
                } else if (kind == 2) {
                    if (!memory.has(at, size_t(loops) * 16))
                        return false;
                    current.data = at;
                    uploads.push_back(current);
                    at += size_t(loops) * 16;
                } else {
                    return false;
                }
            }
            return true;
        }

        // A texture whose upload the game built at run time (an item icon): a DMA chain the header points to at +0x14 instead
        // of the inline payload. Its GIF stream runs across the chain's blocks, so they are joined into one buffer.
        bool joinChain(Bytes memory, uint32_t tag, std::vector<uint8_t> &out)
        {
            for (int guard = 0; guard < 256; ++guard) {
                tag &= kRamBytes - 1;
                if (!memory.has(tag, 16))
                    return false;
                const uint32_t head = memory.u32(tag), address = memory.u32(size_t(tag) + 4) & (kRamBytes - 1);
                const uint32_t qwc = head & 0xffff, id = (head >> 28) & 7;
                const size_t data = id == 0 || id == 3 || id == 4 ? address : size_t(tag) + 16;
                if (!memory.has(data, size_t(qwc) * 16))
                    return false;
                out.insert(out.end(), memory.data + data, memory.data + data + size_t(qwc) * 16);
                if (id == 0 || id == 6 || id == 7) // refe, ret (the chain is called), end
                    return true;
                if (id == 1 || id == 3 || id == 4)
                    tag = uint32_t(size_t(tag) + 16 + (id == 1 ? size_t(qwc) * 16 : 0));
                else if (id == 2)
                    tag = address;
                else
                    return false;
            }
            return false;
        }

        // Which texel of its 16x16 block byte k of an 8x8 block of 32-bit pixels is, as x + 16 * y.
        std::array<uint8_t, 256> makeBlockTexels()
        {
            std::array<uint8_t, 256> table{};
            size_t k = 0;
            for (uint32_t row = 0; row < 8; ++row)
                for (uint32_t column = 0; column < 8; ++column)
                    for (uint32_t byte = 0; byte < 4; ++byte) {
                        const uint32_t p = ((row >> 1) & 3) * 64 + ((column >> 1) & 3) * 16 + (row & 1) * 8 + (column & 1) * 4 + byte;
                        const uint32_t word = p >> 2;
                        const uint32_t low = ((word & 2) >> 1) | ((p & 1) << 1);
                        const uint32_t x = ((word & 1) | ((word & 0xc) >> 1) | ((p & 2) << 2)) ^ ((((p >> 6) & 1) ^ (low >> 1)) << 2);
                        const uint32_t y = (((p >> 6) & 3) << 2) | low;
                        table[k++] = uint8_t(x + 16 * y);
                    }
            return table;
        }
    }

    namespace
    {
        constexpr uint32_t kLumps = 0x006cb280u;
        constexpr int32_t kLumpCount = -0x3a64, kGeneration = -0x3a68;

        uint32_t word(const uint8_t *rdram, uint32_t address)
        {
            uint32_t value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), 4);
            return value;
        }

        std::string text(const uint8_t *rdram, uint32_t address)
        {
            std::string out;
            for (uint32_t i = 0; i < 64; ++i) {
                const char c = char(rdram[(address + i) & 0x1ffffffu]);
                if (!c)
                    break;
                out += c;
            }
            return out;
        }
    }

    const bozo::render::Texture *mapped(const uint8_t *rdram, uint32_t gp, uint32_t map, Mapped &cache)
    {
        if (word(rdram, map) != word(rdram, gp + uint32_t(kGeneration)))
            return nullptr;
        const uint32_t lump = word(rdram, map + 0xc);
        if (!lump)
            return nullptr;
        if (lump != cache.lump || !cache.texture) {
            cache.texture.reset();
            cache.lump = lump;
            bozo::render::Texture decoded;
            if (!decodeLump(rdram, lump, decoded) || !decoded.width || !decoded.height)
                return nullptr;
            decoded.key = 0x5041525400000000ull | lump;
            decoded.version = 1;
            cache.texture = std::make_shared<bozo::render::Texture>(std::move(decoded));
        }
        return cache.texture.get();
    }

    uint32_t findResource(const uint8_t *rdram, uint32_t gp, const char *lumpName, const char *name)
    {
        const int32_t lumps = int32_t(word(rdram, gp + uint32_t(kLumpCount)));
        for (int32_t i = 0; i < lumps && i < 256; ++i) {
            const uint32_t entry = kLumps + uint32_t(i) * 0x28u;
            if (text(rdram, entry) != lumpName || (word(rdram, entry + 0x14) & 1u))
                continue;
            const uint32_t lump = word(rdram, entry + 0x10);
            if (!lump)
                return 0;
            uint16_t count;
            std::memcpy(&count, rdram + (lump & 0x1ffffffu), 2);
            for (uint32_t k = 0; k < count; ++k)
                if (text(rdram, word(rdram, lump + 4 + k * 12)) == name)
                    return word(rdram, lump + 4 + k * 12 + 4);
            return 0;
        }
        return 0;
    }

    uint64_t lumpKey(const uint8_t *rdram, uint32_t address)
    {
        uint64_t hash = 0xcbf29ce484222325ull ^ address;
        for (uint32_t i = 0; i < 0x20; ++i)
            hash = (hash ^ rdram[(address + 0x80 + i * 16) & 0x1ffffffu]) * 0x100000001b3ull;
        return hash;
    }

    bool decodeLump(const uint8_t *rdram, uint32_t address, bozo::render::Texture &out, size_t bytes)
    {
        static const std::array<uint8_t, 256> blockTexels = makeBlockTexels();
        Bytes memory{rdram, bytes};
        if (bytes == kRamBytes)
            address &= kRamBytes - 1;
        if (!memory.has(address, 0x40))
            return false;
        const uint32_t width = memory.u16(address), height = memory.u16(size_t(address) + 2);
        uint32_t qwords = memory.u16(size_t(address) + 6);
        const uint32_t format = (memory.u32(size_t(address) + 0xc) >> 6) & 63;
        uint32_t payload = memory.u32(size_t(address) + 0x10);
        payload = memory.u16(size_t(address) + 0xa) == kRelocated ? payload & (kRamBytes - 1) : address + payload;
        std::vector<Upload> uploads;
        const uint32_t chain = memory.u32(size_t(address) + 0x14);
        std::vector<uint8_t> joined;
        if (payload == 0 && chain) {
            if (!joinChain(memory, chain, joined))
                return false;
            memory = Bytes{joined.data(), joined.size()};
            payload = 0;
            qwords = uint32_t(joined.size() / 16);
        }
        const bool read = readUploads(memory, payload, size_t(payload) + size_t(qwords) * 16, uploads);
        if (!width || !height || !read || uploads.empty())
            return false;

        out.width = width;
        out.height = height;
        out.rgba.assign(size_t(width) * height, 0);
        const auto rows = [&](const Upload &u, auto &&texel) {
            for (uint32_t y = 0; y < u.height; ++y)
                for (uint32_t x = 0; x < u.width; ++x)
                    if (u.x + x < width && u.y + y < height)
                        texel(x, y, out.rgba[size_t(u.y + y) * width + u.x + x]);
        };

        if (format == kT32) {
            const Upload &u = uploads[0];
            if (!memory.has(u.data, size_t(u.width) * u.height * 4))
                return false;
            rows(u, [&](uint32_t x, uint32_t y, uint32_t &pixel) { pixel = memory.u32(u.data + (size_t(y) * u.width + x) * 4); });
            return true;
        }
        if ((format != kT8 && format != kT4) || uploads.size() < 2)
            return false;
        const Upload &colours = uploads[0];
        const uint32_t entries = format == kT8 ? 256 : 16;
        if (!memory.has(colours.data, entries * 4))
            return false;
        std::array<uint32_t, 256> palette{};
        for (uint32_t i = 0; i < entries; ++i)
            palette[i] = memory.u32(colours.data + (format == kT8 ? clutOrder(i) : i) * 4);
        out.rgba.assign(size_t(width) * height, palette[0]);

        for (size_t n = 1; n < uploads.size(); ++n) {
            const Upload &u = uploads[n];
            if (format == kT8 && u.format == kT32) {
                if (!memory.has(u.data, size_t(u.width) * u.height * 4))
                    return false;
                for (uint32_t y = 0; y < u.height; ++y)
                    for (uint32_t x = 0; x < u.width; ++x) {
                        const uint32_t px = u.x + x, py = u.y + y;
                        const uint32_t block = ((py & 7) * 8 + (px & 7)) * 4;
                        for (uint32_t byte = 0; byte < 4; ++byte) {
                            const uint32_t texel = blockTexels[block + byte];
                            const uint32_t tx = (px >> 3) * 16 + (texel & 15), ty = (py >> 3) * 16 + (texel >> 4);
                            if (tx < width && ty < height)
                                out.rgba[size_t(ty) * width + tx] = palette[memory.data[u.data + (size_t(y) * u.width + x) * 4 + byte]];
                        }
                    }
            } else if (format == kT4 && u.format == kT4) {
                if (!memory.has(u.data, (size_t(u.width) * u.height + 1) / 2))
                    return false;
                rows(u, [&](uint32_t x, uint32_t y, uint32_t &pixel) {
                    const size_t at = size_t(y) * u.width + x;
                    const uint8_t byte = memory.data[u.data + at / 2];
                    pixel = palette[at & 1 ? byte >> 4 : byte & 15];
                });
            } else {
                return false;
            }
        }
        return true;
    }

    std::vector<bozo::render::Texture> fromDisc(const std::string &image, const std::string &file, const std::vector<std::string> &names)
    {
        std::vector<bozo::render::Texture> textures(names.size());
        bozo::libs::DiscImage disc;
        std::string error;
        uint32_t sector = 0, size = 0;
        const std::string path = "BG/DATA/" + file;
        if (!disc.open(image, error) || (!disc.findFile(path, sector, size, 0) && !disc.findFile(path, sector, size, 1)))
            return textures;
        const uint32_t sectors = (size + bozo::libs::kSectorBytes - 1) / bozo::libs::kSectorBytes;
        std::vector<uint8_t> data(size_t(sectors) * bozo::libs::kSectorBytes);
        if (!disc.read(sector, sectors, data.data()))
            return textures;
        const Bytes view{data.data(), data.size()};
        for (size_t at = 4, i = 0; view.has(at, 12) && i < view.u16(0); at += 12, ++i)
            for (size_t n = 0; n < names.size(); ++n)
                if (const size_t name = view.u32(at), bytes = names[n].size() + 1;
                    view.has(name, bytes) && !std::memcmp(data.data() + name, names[n].c_str(), bytes))
                    if (!decodeLump(data.data(), view.u32(at + 4), textures[n], data.size()))
                        textures[n] = {};
        return textures;
    }

    void modelBlend(uint64_t alpha, bozo::render::Texture &texture, bozo::render::Material &material)
    {
        using Blend = bozo::render::Material::Blend;
        const uint32_t equation = uint32_t(alpha & 0xff);
        material.alphaTest = false;
        if (equation == 0x09) {
            material.blend = Blend::DestinationBySource;
            return;
        }
        if (equation == 0x48) {
            material.blend = Blend::Additive;
            return;
        }
        if (equation == 0x29) {
            material.blend = Blend::Additive;
            for (uint32_t &texel : texture.rgba)
                texel = (texel & 0xffffffu) | 0x80000000u;
            return;
        }
        material.blend = Blend::Alpha;
        material.alphaTest = true;
        material.alphaRef = 1;
        for (uint32_t &texel : texture.rgba)
            texel = (texel & 0xffffffu) | (0x80u - std::min(texel >> 24, 0x80u)) << 24;
        fillClear(texture);
    }

    void fillClear(bozo::render::Texture &texture)
    {
        const int width = int(texture.width), height = int(texture.height);
        std::vector<int> queue;
        std::vector<bool> known(texture.rgba.size());
        for (size_t i = 0; i < texture.rgba.size(); ++i)
            if (texture.rgba[i] >> 24) {
                known[i] = true;
                queue.push_back(int(i));
            }
        if (queue.size() == texture.rgba.size())
            return;
        for (size_t next = 0; next < queue.size(); ++next) {
            const int at = queue[next], x = at % width, y = at / width;
            for (const int to : {y * width + (x + 1) % width, y * width + (x + width - 1) % width, (y + 1) % height * width + x,
                                 (y + height - 1) % height * width + x})
                if (!known[size_t(to)]) {
                    known[size_t(to)] = true;
                    texture.rgba[size_t(to)] = texture.rgba[size_t(at)] & 0xffffffu;
                    queue.push_back(to);
                }
        }
    }

    bool Level::open(const std::string &image, const std::string &name, std::string &error)
    {
        static std::atomic<uint64_t> serial{0};
        if (!disc_.open(image, error))
            return false;
        const std::string path = "BG/DATA/" + name + ".TEX";
        uint32_t bytes = 0;
        if (!disc_.findFile(path, firstSector_, bytes, 0) && !disc_.findFile(path, firstSector_, bytes, 1)) {
            error = path + " is not on the disc";
            return false;
        }
        std::vector<uint8_t> directory(32 * bozo::libs::kSectorBytes);
        if (!disc_.read(firstSector_, 32, directory.data())) {
            error = "cannot read " + path;
            return false;
        }
        const Bytes view{directory.data(), std::min<size_t>(directory.size(), bytes)};
        for (size_t at = 4;; at += 12) {
            if (!view.has(at, 12)) {
                error = path + ": no end to its directory";
                return false;
            }
            const int32_t id = int32_t(view.u32(at));
            if (id == -1 || id == -2)
                break;
            extents_[id] = {view.u32(at + 4), view.u32(at + 8)};
            cellIds_.push_back(id);
        }
        serial_ = ++serial;
        return true;
    }

    Cell *Level::cell(int32_t id)
    {
        if (const auto found = cells_.find(id); found != cells_.end())
            return &found->second;
        const auto extent = extents_.find(id);
        if (extent == extents_.end() || extent->second.offset % bozo::libs::kSectorBytes)
            return nullptr;
        const uint32_t sectors = (extent->second.size + bozo::libs::kSectorBytes - 1) / bozo::libs::kSectorBytes;
        std::vector<uint8_t> bytes(size_t(sectors) * bozo::libs::kSectorBytes);
        if (!disc_.read(firstSector_ + extent->second.offset / bozo::libs::kSectorBytes, sectors, bytes.data()))
            return nullptr;
        bytes.resize(extent->second.size);
        return &cells_.try_emplace(id, std::move(bytes)).first->second;
    }

    std::shared_ptr<const bozo::render::Texture> Level::texture(int32_t cellId, uint32_t index)
    {
        static std::atomic<uint64_t> version{0};
        Cell *source = cell(cellId);
        auto texture = std::make_shared<bozo::render::Texture>();
        if (!source || !source->decode(index, *texture))
            return nullptr;
        texture->key = serial_ << 48 | uint64_t(uint32_t(cellId)) << 24 | index;
        texture->version = ++version;
        return texture;
    }
}
