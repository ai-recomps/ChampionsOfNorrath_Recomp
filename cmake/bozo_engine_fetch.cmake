# The BozoEngine release cmake/bozo_engine.json pins, in BozoEngine/ beside cmake/: the release's archive, SHA-256
# checked, unpacked, and the version and hash in BozoEngine/.release. Included by bozo.cmake without BOZO_ENGINE_DIR, or
# on its own: cmake [-DBOZO_ENGINE_DOWNLOADS=<dir>] -P cmake/bozo_engine_fetch.cmake. BOZO_ENGINE_DOWNLOADS is where the
# archive goes (default build/).
cmake_minimum_required(VERSION 3.20)
get_filename_component(bozo_engine_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(READ "${CMAKE_CURRENT_LIST_DIR}/bozo_engine.json" bozo_engine_pin)
string(JSON bozo_engine_version GET "${bozo_engine_pin}" version)
string(JSON bozo_engine_sha256 GET "${bozo_engine_pin}" sha256)
set(bozo_engine_tree "${bozo_engine_root}/BozoEngine")

# CoN's fixes to the release, applied on unpacking (bozo_engine_fix): libc++ (llvm-mingw, the Windows build) has no
# clock_cast, and std::max needs <algorithm>; the window shows a 3D frame with the 2D published with it, always (CoN
# publishes both every frame: the newest 2D over an older frame flickered between screens); and on clang/64-bit Windows
# stops are thrown, not jumped (0.7.63's __builtin_longjmp returns with the wrong frame pointer; BozoEngine 0.7.64 has
# the fix); and present() calls the picture pass (bozo/con_picture.cpp) over the 3D, before ReShade and the 2D, in the window
# and in captures; and the recompiled code's loads and stores have only the RAM case inline (a fifth off its compile time, a
# quarter off its size); and a draw's depth is clamped, not wrapped: past the far distance (the over-the-shoulder camera sees that
# far) it came round to the nearest, over everything; and anti-aliasing, texture smoothing and upscaled textures are on
# until the player says otherwise, and the upscaled copies get a fine grain where the texture has any; and a save replaces the
# old one only when the game closes the file, all of it written (it was written over in place, 16 KB at a time), and a write
# the disk refuses is an error to the game, the old save kept; and the level's meshes stay on the GPU and are lit there
# (Renderer::drawKept); and the recompiled code calls the PS2 float arithmetic optimised (BOZO_OPS_CALLED, con_ops.cpp)
# instead of building it unoptimised with itself. The tag in .release makes a tree unpacked without them be unpacked again.
set(bozo_engine_want "${bozo_engine_version} ${bozo_engine_sha256} con-fixes-13")
function(bozo_engine_fix file old new)
    file(READ "${file}" text)
    string(FIND "${text}" "${old}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "BozoEngine: ${file} has changed, CoN's fix no longer applies: drop it from bozo_engine_fetch.cmake")
    endif()
    string(REPLACE "${old}" "${new}" text "${text}")
    file(WRITE "${file}" "${text}")
endfunction()
set(bozo_engine_have "")
if(EXISTS "${bozo_engine_tree}/.release")
    file(READ "${bozo_engine_tree}/.release" bozo_engine_have)
    string(STRIP "${bozo_engine_have}" bozo_engine_have)
elseif(EXISTS "${bozo_engine_tree}")
    file(GLOB bozo_engine_entries "${bozo_engine_tree}/*" "${bozo_engine_tree}/.*")
    if(bozo_engine_entries)
        message(FATAL_ERROR "BozoEngine: ${bozo_engine_tree} is not a pinned release (the old submodule's checkout?): "
                            "move it away (to build on it there: -DBOZO_ENGINE_DIR=<its new place>)")
    endif()
endif()

if(NOT bozo_engine_have STREQUAL bozo_engine_want)
    if(NOT BOZO_ENGINE_DOWNLOADS)
        set(BOZO_ENGINE_DOWNLOADS "${bozo_engine_root}/build")
    endif()
    set(bozo_engine_name "BozoEngine-${bozo_engine_version}")
    set(bozo_engine_archive "${BOZO_ENGINE_DOWNLOADS}/${bozo_engine_name}.tar.gz")
    set(bozo_engine_url
        "https://github.com/TheBozos/BozoEngine/releases/download/v${bozo_engine_version}/${bozo_engine_name}.tar.gz")
    message(STATUS "BozoEngine ${bozo_engine_version}: ${bozo_engine_url}")
    file(DOWNLOAD "${bozo_engine_url}" "${bozo_engine_archive}" EXPECTED_HASH SHA256=${bozo_engine_sha256}
         TLS_VERIFY ON STATUS bozo_engine_status)
    list(GET bozo_engine_status 0 bozo_engine_code)
    if(bozo_engine_code)
        list(GET bozo_engine_status 1 bozo_engine_error)
        message(FATAL_ERROR "BozoEngine ${bozo_engine_version}: ${bozo_engine_error}")
    endif()
    set(bozo_engine_unpack "${bozo_engine_root}/.BozoEngine-unpack")
    file(REMOVE_RECURSE "${bozo_engine_tree}" "${bozo_engine_unpack}")
    file(ARCHIVE_EXTRACT INPUT "${bozo_engine_archive}" DESTINATION "${bozo_engine_unpack}")
    file(GLOB_RECURSE bozo_engine_files LIST_DIRECTORIES false "${bozo_engine_unpack}/*")
    file(TOUCH_NOCREATE ${bozo_engine_files})
    set(bozo_engine_src "${bozo_engine_unpack}/${bozo_engine_name}/runtime")
    bozo_engine_fix("${bozo_engine_src}/app/panel.cpp"
        "std::chrono::clock_cast<std::chrono::system_clock>(written)"
        "std::chrono::time_point_cast<std::chrono::system_clock::duration>(\n            written - decltype(written)::clock::now() + std::chrono::system_clock::now())")
    bozo_engine_fix("${bozo_engine_src}/libs/libraries_state.cpp"
        "#include \"bozo/ee/dispatcher.h\""
        "#include <algorithm>\n#include \"bozo/ee/dispatcher.h\"")
    # clang/64-bit Windows: stops are thrown, not jumped (BozoEngine 0.7.64's ee/dispatcher.cpp fix).
    string(CONCAT dispatcher_stops_new
        "    // clang on 64-bit Windows comes back from __builtin_longjmp with the wrong frame pointer (the function's frame base\n"
        "    // is offset from the address __builtin_setjmp saved, so this and ctx are read from the wrong slots): stops are\n"
        "    // thrown there.\n"
        "#if defined(__clang__) && defined(_WIN64)\n"
        "    constexpr bool kStopsCanJump = false;\n"
        "#else\n"
        "    constexpr bool kStopsCanJump = true;\n"
        "#endif\n\n"
        "    // Its own function, not inlined: after the jump back nothing of runFrame's locals is relied on (only what was set")
    bozo_engine_fix("${bozo_engine_src}/ee/dispatcher.cpp"
        "    // Its own function, not inlined: after the jump back nothing of runFrame's locals is relied on (only what was set"
        "${dispatcher_stops_new}")
    bozo_engine_fix("${bozo_engine_src}/ee/dispatcher.cpp"
        "        if (jumpStops)\n            ended = enterCatchingStops(ctx);"
        "        if (jumpStops && kStopsCanJump)\n            ended = enterCatchingStops(ctx);")
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp"
        "if (interpolate && m_shown && m_shown->overlay && published && published->overlay == overlay)"
        "if (m_shown && m_shown->overlay)")
    # The picture pass: a slot of its own (ReShade has setBeforeOverlay's), given the picture's place in the framebuffer.
    string(CONCAT picture_slot
        "        struct PictureTarget\n"
        "        {\n"
        "            unsigned framebuffer;       // bound; the picture is at x, y (from the bottom left), width by height\n"
        "            int x, y, width, height;\n"
        "            unsigned scene;             // the 3D's own framebuffer, maybe multisampled (its depth: DEPTH24_STENCIL8), 0 when there is none\n"
        "            int sceneWidth, sceneHeight;\n"
        "        };\n"
        "        using PicturePass = void (*)(const PictureTarget &target);\n"
        "        void setPicturePass(PicturePass pass) { m_picturePass = pass; } // before the first present()\n"
        "        using BeforeOverlay = void (*)(void *user, int width, int height);\n")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/render/renderer.h"
        "        using BeforeOverlay = void (*)(void *user, int width, int height);\n"
        "${picture_slot}")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/render/renderer.h"
        "        BeforeOverlay m_beforeOverlay = nullptr; // present thread\n"
        "        PicturePass m_picturePass = nullptr;\n        BeforeOverlay m_beforeOverlay = nullptr; // present thread\n")
    string(CONCAT picture_call
        "            const bool inject = m_beforeOverlay && gpu.presentTo == 0u;\n"
        "            if (!inject && !m_picturePass)\n"
        "                return;\n"
        "            if (m_picturePass)\n"
        "                m_picturePass({gpu.presentTo, viewport[0] + static_cast<int>(std::lround(x)),\n"
        "                               viewport[1] + viewport[3] - static_cast<int>(std::lround(y + height)),\n"
        "                               static_cast<int>(std::lround(width)), static_cast<int>(std::lround(height)),\n"
        "                               overlayOnly ? 0u : gpu.drawFbo(), gpu.targetWidth, gpu.targetHeight});\n"
        "            if (inject)\n"
        "                m_beforeOverlay(m_beforeOverlayUser, viewport[2], viewport[3]);\n")
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp"
        "            if (!m_beforeOverlay || gpu.presentTo != 0u)\n                return;\n            m_beforeOverlay(m_beforeOverlayUser, viewport[2], viewport[3]);\n"
        "${picture_call}")
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp"
        "    float gz = c.z / c.w;\n    gz -= (uDepthMax + 1.0) * floor(gz / (uDepthMax + 1.0));\n    float z = clamp(gz / uDepthMax, 0.0, 1.0);\n    gl_Position = vec4(ndc * w, (1.0 - 2.0 * z) * w, w);"
        "    // CoN: linear in clip space, so triangles that pass behind the camera keep their depth; GL clamps the ends.\n    gl_Position = vec4(ndc * w, w - 2.0 * c.z / uDepthMax, w);")
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp"
        "                g.Enable(gl::kDepthTest);\n"
        "                g.Enable(gl::kDepthTest);\n                g.Enable(0x864F); // GL_DEPTH_CLAMP\n")
    set(video_settings "${bozo_engine_src}/include/bozo/app/video_settings.h")
    bozo_engine_fix("${video_settings}" "        render::TextureUpscale textureUpscale;" "        render::TextureUpscale textureUpscale{2};")
    bozo_engine_fix("${video_settings}" "        int textureSmoothing = 0;" "        int textureSmoothing = 16;")
    bozo_engine_fix("${video_settings}" "        int antiAliasing = 0;" "        int antiAliasing = 4;")
    # A console texture close up is a blur however it is scaled: a grain at the copy's own size, as strong as the texture
    # is rough there (none on what is flat or see-through), stands in for the detail it never had.
    set(grain [=[
        void addGrain(const Image &image, uint8_t factor, std::vector<uint32_t> &out)
        {
            const uint32_t width = image.width * factor, height = image.height * factor;
            const auto noise = [](uint32_t x, uint32_t y) {
                uint32_t h = x * 0x9e3779b1u ^ y * 0x85ebca77u;
                h = (h ^ h >> 15) * 0x2c1b3c6du;
                h ^= h >> 13;
                return static_cast<float>(h & 0xffffu) / 32767.5f - 1.0f;
            };
            const auto soft = [&](uint32_t x, uint32_t y) { // three texels wide, without edges
                const uint32_t i = x / 3u + 7919u, j = y / 3u;
                const float u = static_cast<float>(x % 3u) / 3.0f, v = static_cast<float>(y % 3u) / 3.0f;
                return std::lerp(std::lerp(noise(i, j), noise(i + 1u, j), u), std::lerp(noise(i, j + 1u), noise(i + 1u, j + 1u), u), v);
            };
            std::vector<float> rough(image.features.size());
            for (int32_t y = 0; y < static_cast<int32_t>(image.height); ++y)
                for (int32_t x = 0; x < static_cast<int32_t>(image.width); ++x)
                {
                    const float here = image.features[image.at(x, y)].y;
                    float sum = 0.0f;
                    for (const auto &[dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                        sum += std::min(std::fabs(image.features[image.at(x + dx, y + dy)].y - here), 24.0f);
                    rough[image.at(x, y)] = sum * 0.25f;
                }
            for (uint32_t y = 0; y < height; ++y)
                for (uint32_t x = 0; x < width; ++x)
                {
                    const float grain = rough[static_cast<size_t>(y / factor) * image.width + x / factor] *
                                        (0.45f * noise(x, y) + 0.75f * soft(x, y));
                    uint32_t &texel = out[static_cast<size_t>(y) * width + x];
                    uint32_t rgba = texel & 0xff000000u;
                    for (uint32_t shift = 0; shift < 24u; shift += 8u)
                        rgba |= static_cast<uint32_t>(std::clamp(static_cast<float>(texel >> shift & 0xffu) + grain, 0.0f, 255.0f)) << shift;
                    texel = rgba;
                }
        }

]=])
    set(upscale_new [=[
    static Texture upscaleCoverage(const Texture &source, TextureUpscale upscale, bool wrapU, bool wrapV, bool grain);

    // Colour under alpha 0 means the alpha is no coverage (a shine mask, a filled cut-out): weighted by it that colour
    // came out in blocks. The two are scaled each on its own, as the GPU filters them.
    Texture upscaleTexture(const Texture &source, TextureUpscale upscale, bool wrapU, bool wrapV)
    {
        if (std::none_of(source.rgba.begin(), source.rgba.end(), [](uint32_t c) { return c != 0u && c >> 24 == 0u; }))
            return upscaleCoverage(source, upscale, wrapU, wrapV, true);
        Texture colour = source, mask = source;
        for (size_t i = 0; i < source.rgba.size(); ++i)
        {
            colour.rgba[i] = source.rgba[i] | 0xff000000u;
            mask.rgba[i] = (source.rgba[i] >> 24) * 0x010101u | 0xff000000u;
        }
        Texture out = upscaleCoverage(colour, upscale, wrapU, wrapV, true);
        const Texture alpha = upscaleCoverage(mask, upscale, wrapU, wrapV, false);
        const auto join = [](std::vector<uint32_t> &to, const std::vector<uint32_t> &from) {
            for (size_t i = 0; i < to.size(); ++i)
                to[i] = (to[i] & 0xffffffu) | from[i] << 24;
        };
        join(out.rgba, alpha.rgba);
        for (size_t l = 0; l + source.levels.size() < out.levels.size(); ++l) // the source's own follow
            join(out.levels[l], alpha.levels[l]);
        return out;
    }

    static Texture upscaleCoverage(const Texture &source, TextureUpscale upscale, bool wrapU, bool wrapV, bool grain)
    {
]=])
    bozo_engine_fix("${bozo_engine_src}/render/texture_upscale.cpp"
        "    Texture upscaleTexture(const Texture &source, TextureUpscale upscale, bool wrapU, bool wrapV)
    {
"
        "${upscale_new}")
    # The workers still run while the program exits, and used this table after it was destroyed.
    bozo_engine_fix("${bozo_engine_src}/render/texture_upscale.cpp"
        "            static std::unordered_map<int, Coverage> tables;"
        "            static auto &tables = *new std::unordered_map<int, Coverage>; // never destroyed: workers outlive main()")
    bozo_engine_fix("${bozo_engine_src}/render/texture_upscale.cpp"
        "        std::vector<uint32_t> halve(" "${grain}        std::vector<uint32_t> halve(")
    bozo_engine_fix("${bozo_engine_src}/render/texture_upscale.cpp"
        "            scaleEdge(source, image, factor, out.rgba);
        uint32_t w"
        "            scaleEdge(source, image, factor, out.rgba);
        if (grain)
            addGrain(image, factor, out.rgba);
        uint32_t w")
    # Memory access: RAM inline, the scratchpad and the rest in a function (loadFar, storeFar).
    string(CONCAT load_old
        "    template <typename T>\n"
        "    BOZO_INLINE T load(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr)\n"
        "    {\n"
        "        if (BOZO_LIKELY(addr <= kRamSize - sizeof(T)))\n"
        "            return loadRaw<T>(rdram + addr);\n"
        "        if (BOZO_LIKELY(addr - kScratchpadAt <= kScratchpadSize - sizeof(T)))\n"
        "            return loadRaw<T>(rdram + kScratchpadInFlat + (addr - kScratchpadAt));\n"
        "        return loadSlow<T>(rdram, ctx, rt, addr);\n"
        "    }\n")
    string(CONCAT load_new
        "    template <typename T>\n"
        "    BOZO_NOINLINE T loadFar(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr)\n"
        "    {\n"
        "        if (BOZO_LIKELY(addr - kScratchpadAt <= kScratchpadSize - sizeof(T)))\n"
        "            return loadRaw<T>(rdram + kScratchpadInFlat + (addr - kScratchpadAt));\n"
        "        return loadSlow<T>(rdram, ctx, rt, addr);\n"
        "    }\n"
        "    template <typename T>\n"
        "    BOZO_INLINE T load(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr)\n"
        "    {\n"
        "        typedef T __attribute__((__may_alias__, __aligned__(1))) Unaligned;\n"
        "        if (BOZO_LIKELY(addr <= kRamSize - sizeof(T)))\n"
        "            return *reinterpret_cast<const Unaligned *>(rdram + addr);\n"
        "        return loadFar<T>(rdram, ctx, rt, addr);\n"
        "    }\n")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_mem.h" "${load_old}" "${load_new}")
    string(CONCAT store_old
        "    template <typename T>\n"
        "    BOZO_INLINE void store(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr, T v)\n"
        "    {\n"
        "        if (BOZO_LIKELY(addr <= kRamSize - sizeof(T)))\n"
        "            storeRaw<T>(rdram + addr, v);\n"
        "        else if (BOZO_LIKELY(addr - kScratchpadAt <= kScratchpadSize - sizeof(T)))\n"
        "            storeRaw<T>(rdram + kScratchpadInFlat + (addr - kScratchpadAt), v);\n"
        "        else\n"
        "            storeSlow<T>(rdram, ctx, rt, addr, v);\n"
        "    }\n")
    string(CONCAT store_new
        "    template <typename T>\n"
        "    BOZO_NOINLINE void storeFar(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr, T v)\n"
        "    {\n"
        "        if (BOZO_LIKELY(addr - kScratchpadAt <= kScratchpadSize - sizeof(T)))\n"
        "            storeRaw<T>(rdram + kScratchpadInFlat + (addr - kScratchpadAt), v);\n"
        "        else\n"
        "            storeSlow<T>(rdram, ctx, rt, addr, v);\n"
        "    }\n"
        "    template <typename T>\n"
        "    BOZO_INLINE void store(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t addr, T v)\n"
        "    {\n"
        "        typedef T __attribute__((__may_alias__, __aligned__(1))) Unaligned;\n"
        "        if (BOZO_LIKELY(addr <= kRamSize - sizeof(T)))\n"
        "            *reinterpret_cast<Unaligned *>(rdram + addr) = v;\n"
        "        else\n"
        "            storeFar<T>(rdram, ctx, rt, addr, v);\n"
        "    }\n")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_mem.h" "${store_old}" "${store_new}")
    # Saves (tests/con_saves_tests.cpp).
    string(CONCAT mc_h_old
        "        void changed(const std::string &path); // written back to the host file\n")
    string(CONCAT mc_h_new
        "        // Written back to the host: into <host>.part, which replaces the file once `finished` (the game closed it).\n"
        "        // False: the host refused it. The entry is again what the host has (or gone), so `path`'s Entry is not valid.\n"
        "        bool changed(const std::string &path, bool finished);\n")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/libs/mc.h" "${mc_h_old}" "${mc_h_new}")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/libs/mc.h"
        "        std::string host_;\n" "        std::string host_;\n        std::set<std::string> unfinished_;\n")
    bozo_engine_fix("${bozo_engine_src}/include/bozo/libs/mc.h" "#include <map>\n" "#include <map>\n#include <set>\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp"
        "#include <windows.h>\n#endif\n" "#include <windows.h>\n#include <fcntl.h>\n#include <io.h>\n#else\n#include <fcntl.h>\n#include <unistd.h>\n#endif\n#include <chrono>\n#include <thread>\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp"
        "        std::string normalize(const std::string &name)\n"
        "        constexpr int32_t kFull = -3; // sceMcResFullDevice\n\n        std::string normalize(const std::string &name)\n")
    string(CONCAT mc_mkdir_old
        "                    card.changed(name);\n"
        "                    r = 0;\n")
    string(CONCAT mc_mkdir_new
        "                    r = card.changed(name, true) ? 0 : kFull;\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_mkdir_old}" "${mc_mkdir_new}")
    string(CONCAT mc_open_old
        "                    card.changed(name);\n"
        "                }\n"
        "                if (e && !e->directory)\n"
        "                {\n"
        "                    if (mode & 0x400) // TRUNC\n"
        "                        e->data.clear();\n"
        "                    const")
    string(CONCAT mc_open_new
        "                    if (!card.changed(name, false))\n"
        "                    {\n"
        "                        e = nullptr;\n"
        "                        r = kFull;\n"
        "                    }\n"
        "                }\n"
        "                if (e && !e->directory && (mode & 0x400)) // TRUNC\n"
        "                {\n"
        "                    e->data.clear();\n"
        "                    if (!card.changed(name, false))\n"
        "                    {\n"
        "                        e = nullptr;\n"
        "                        r = kFull;\n"
        "                    }\n"
        "                }\n"
        "                if (e && !e->directory)\n"
        "                {\n"
        "                    const")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_open_old}" "${mc_open_new}")
    string(CONCAT mc_close_old
        "                l.mc.card(it->second.port).changed(it->second.path);\n"
        "                l.mc.files.erase(it);\n"
        "                r = 0;\n")
    string(CONCAT mc_close_new
        "                r = l.mc.card(it->second.port).changed(it->second.path, true) ? 0 : kFull;\n"
        "                l.mc.files.erase(it);\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_close_old}" "${mc_close_new}")
    string(CONCAT mc_write_old
        "                    l.mc.card(it->second.port).changed(it->second.path);\n"
        "                    r = static_cast<int32_t>(size);\n")
    string(CONCAT mc_write_new
        "                    r = l.mc.card(it->second.port).changed(it->second.path, false) ? static_cast<int32_t>(size) : kFull;\n"
        "                    if (r == kFull)\n                        l.mc.files.erase(it); // the game never closes a file whose write failed, and its next open must get 0\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_write_old}" "${mc_write_new}")
    string(CONCAT mc_changed_old
        "    void McCard::changed(const std::string &path)\n"
        "    {\n"
        "        if (host_.empty())\n"
        "            return;\n"
        "        const Entry *e = find(path);\n"
        "        if (!e)\n"
        "            return;\n"
        "        std::error_code ec;\n"
        "        const fs::path p = fs::path(host_) / path;\n"
        "        if (e->directory)\n"
        "            fs::create_directories(p, ec);\n"
        "        else\n"
        "        {\n"
        "            fs::create_directories(p.parent_path(), ec);\n"
        "            std::ofstream out(p, std::ios::binary | std::ios::trunc);\n"
        "            out.write(reinterpret_cast<const char *>(e->data.data()), static_cast<std::streamsize>(e->data.size()));\n"
        "        }\n"
        "    }\n")
    string(CONCAT mc_changed_new
        "    bool McCard::changed(const std::string &path, bool finished)\n"
        "    {\n"
        "        if (host_.empty())\n"
        "            return true;\n"
        "        Entry *e = find(path);\n"
        "        if (!e)\n"
        "            return true;\n"
        "        std::error_code ec;\n"
        "        const fs::path p = fs::path(host_) / path;\n"
        "        if (e->directory)\n"
        "        {\n"
        "            fs::create_directories(p, ec);\n"
        "            if (fs::is_directory(p, ec))\n"
        "                return true;\n"
        "            entries_.erase(path);\n"
        "            return false;\n"
        "        }\n"
        "        if (finished && !unfinished_.count(path)) // only read, or its write failed\n"
        "            return true;\n"
        "        unfinished_.insert(path);\n"
        "        const fs::path part = host_ + \".part\"; // beside the card: everything inside it is an entry\n"
        "        fs::create_directories(p.parent_path(), ec);\n"
        "        std::ofstream out(part, std::ios::binary | std::ios::trunc);\n"
        "        out.write(reinterpret_cast<const char *>(e->data.data()), static_cast<std::streamsize>(e->data.size()));\n"
        "        out.close();\n"
        "        bool ok = !out.fail();\n"
        "        if (ok && !finished)\n"
        "            return true;\n"
        "        unfinished_.erase(path);\n"
        "        if (ok)\n"
        "            ok = onDisk(part);\n"
        "        if (ok)\n"
        "        {\n"
        "            fs::rename(part, p, ec);\n"
        "            for (int i = 0; ec && i < 10; ++i) // a virus scanner can hold the new file for a moment\n"
        "            {\n"
        "                std::this_thread::sleep_for(std::chrono::milliseconds(50));\n"
        "                fs::rename(part, p, ec);\n"
        "            }\n"
        "            ok = !ec;\n"
        "        }\n"
        "        if (ok)\n"
        "            return true;\n"
        "        std::fprintf(stderr, \"[mc] %s could not be written, the old one is kept\\n\", p.string().c_str());\n"
        "        fs::remove(part, ec);\n"
        "        std::ifstream in(p, std::ios::binary);\n"
        "        if (in)\n"
        "            e->data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());\n"
        "        else\n"
        "            entries_.erase(path);\n"
        "        return false;\n"
        "    }\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_changed_old}" "${mc_changed_new}")
    string(CONCAT mc_sync_old
        "        std::string resolve(McState &state,int port,const std::string &path) {\n")
    string(CONCAT mc_sync_new
        "        // The file's bytes on the disk itself: a power cut after the rename must not leave an empty save.\n"
        "        bool onDisk(const fs::path &p)\n"
        "        {\n"
        "#ifdef _WIN32\n"
        "            const int f = _wopen(p.c_str(), _O_RDWR | _O_BINARY);\n"
        "            const bool ok = f >= 0 && _commit(f) == 0;\n"
        "            if (f >= 0)\n"
        "                _close(f);\n"
        "#else\n"
        "            const int f = ::open(p.c_str(), O_RDWR);\n"
        "            const bool ok = f >= 0 && fsync(f) == 0;\n"
        "            if (f >= 0)\n"
        "                ::close(f);\n"
        "#endif\n"
        "            return ok;\n"
        "        }\n"
        "\n"
        "        std::string resolve(McState &state,int port,const std::string &path) {\n")
    bozo_engine_fix("${bozo_engine_src}/libs/mc.cpp" "${mc_sync_old}" "${mc_sync_new}")
    # Meshes the GPU keeps (Renderer::drawKept): sent once, and lit in the vertex shader from the game's lights.
    bozo_engine_fix("${bozo_engine_src}/include/bozo/render/renderer.h" [==[
    struct FrameDraws
]==] [==[
    // A mesh the GPU keeps: sent the first time it is drawn, given up when its last owner is. Not changed once drawn.
    struct KeptMesh
    {
        std::vector<Vertex> vertices;
        std::vector<std::array<float, 3>> normals, places; // one per vertex, or none: what KeptLight reads
    };

    // The light on a kept mesh, colours 0..255, worked out per vertex on the GPU.
    struct KeptLight
    {
        enum Kind : int
        {
            Own,    // the vertices' own colours
            Facing, // base + the four colours by how far the normal faces directions `at`
            Near,   // base + the four colours by distance from `at` to the vertex's place: `at`'s fourth is the squared reach
        } kind = Own;
        float base[4] = {}, at[4][4] = {}, colour[4][4] = {}, falloff[4] = {}, floor[4] = {1, 1, 1, 1};
        // Reflected surroundings instead of the vertices' texture coordinates: the normal's x, y and z times the first three
        // (u, v), plus the fourth's first two and its other two times the vertex's place on the screen.
        bool mirror = false;
        float reflect[4][4] = {};
    };

    struct FrameDraws
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/render/renderer.h" [==[
        void continueFrame(const Screen &screen);
]==] [==[
        void drawKept(const Material &material, const float matrix[16], std::shared_ptr<const KeptMesh> mesh, const KeptLight &light,
                      std::shared_ptr<const Texture> texture);
        void continueFrame(const Screen &screen);
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/render/renderer.h" [==[
            std::shared_ptr<const Texture> texture;
        };
]==] [==[
            std::shared_ptr<const Texture> texture;
            std::shared_ptr<const KeptMesh> kept; // drawKept's: first and count are in it, not in the frame's vertices
            KeptLight light;
        };
]==])
    bozo_engine_fix("${bozo_engine_src}/render/renderer.cpp" [==[
            if (batch.first + static_cast<size_t>(batch.count) <= frame.vertices.size())
]==] [==[
            if (batch.kept)
            {
                h = hash::xxh64(&batch.light, sizeof(batch.light), h);
                h = hash::xxh64(batch.kept->vertices.data(), batch.count * sizeof(Vertex), h);
            }
            else if (batch.first + static_cast<size_t>(batch.count) <= frame.vertices.size())
]==])
    bozo_engine_fix("${bozo_engine_src}/render/renderer.cpp" [==[
    void Renderer::continueFrame(const Screen &screen)
]==] [==[
    void Renderer::drawKept(const Material &material, const float matrix[16], std::shared_ptr<const KeptMesh> mesh, const KeptLight &light,
                            std::shared_ptr<const Texture> texture)
    {
        if (!mesh || mesh->vertices.empty())
            return;
        // What reads a batch's vertices on the CPU reads the frame's.
        if (material.gsBlend || material.lines || material.imageProcessing || material.target ||
            material.destinationAlpha != Material::DestinationAlpha::Off)
            throw std::invalid_argument("a kept mesh takes a plain material");
        Batch batch;
        batch.material = material;
        std::memcpy(batch.matrix, matrix, sizeof(batch.matrix));
        batch.texture = std::move(texture);
        batch.count = static_cast<uint32_t>(mesh->vertices.size());
        batch.kept = std::move(mesh);
        batch.light = light;
        std::memcpy(batch.clip, m_clip, sizeof(batch.clip));
        batch.group = m_streamDraws ? m_group : 0u;
        m_building.batches.push_back(std::move(batch));
    }

    void Renderer::continueFrame(const Screen &screen)
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
layout(location = 4) in float aQ;
uniform int uUseQ;
]==] [==[
layout(location = 4) in float aQ;
layout(location = 5) in vec3 aNormal;
layout(location = 6) in vec3 aPlace;
uniform int uLight; // KeptLight
uniform vec4 uLightBase;
uniform vec4 uLightAt[4];
uniform vec4 uLightColour[4];
uniform vec4 uLightFalloff;
uniform vec4 uLightFloor;
uniform int uMirror;
uniform vec4 uReflect[4];
vec4 lightColour()
{
    if (uLight == 0)
        return aCol;
    if (uLight == 1)
    {
        vec3 sum = uLightBase.rgb;
        for (int i = 0; i < 4; ++i)
            sum += max(dot(uLightAt[i].xyz, aNormal), 0.0) * uLightColour[i].rgb;
        return vec4(floor(clamp(sum, 0.0, 255.0)), 128.0) / 255.0;
    }
    vec4 amount = vec4(0.0), facing = vec4(0.0);
    bool lit = false;
    for (int i = 0; i < 4; ++i)
    {
        vec3 to = uLightAt[i].xyz - aPlace;
        float away = dot(to, to);
        amount[i] = max((away - uLightAt[i].w) * uLightFalloff[i], 0.0);
        facing[i] = away > 0.0 ? dot(to, aNormal) * 255.0 / (sqrt(away) * 32768.0) : 0.0;
        lit = lit || (uLightFloor[i] < 1.0 && away < uLightAt[i].w);
    }
    if (lit)
        amount *= min(max(facing, uLightFloor), 1.0);
    amount = min(amount, 1.0);
    vec4 sum = uLightBase;
    for (int i = 0; i < 4; ++i)
        sum += amount[i] * uLightColour[i];
    // As the chunk's vertex program packs it: rounded, held to 255, and below 0 black where lit, wrapped where not.
    ivec4 c = min(ivec4(sum + mix(vec4(0.5), vec4(-0.5), lessThan(sum, vec4(0.0)))), ivec4(255));
    for (int k = 0; k < 4; ++k)
        if (c[k] < 0)
            c[k] = lit ? 0 : (c[k] * 2) & 255;
    return vec4(c) / 255.0;
}
uniform int uUseQ;
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
    vCol = aCol;
    vFog = aFog;
    vColScreen = aCol;
]==] [==[
    vCol = lightColour();
    vFog = aFog;
    vColScreen = vCol;
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
    vUvQ = vec3(vec2(aUv.x * uUvMap.x + uUvMap.y, aUv.y * uUvMap.z + uUvMap.w) * q, q);
]==] [==[
    vec2 uv = aUv;
    if (uMirror != 0)
        uv = uReflect[0].xy * aNormal.x + uReflect[1].xy * aNormal.y + uReflect[2].xy * aNormal.z + uReflect[3].xy +
             (c.w > 0.0 ? s : vec2(0.0)) * uReflect[3].zw;
    vUvQ = vec3(vec2(uv.x * uUvMap.x + uUvMap.y, uv.y * uUvMap.z + uUvMap.w) * q, q);
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
        gl::GLuint vao = 0, vbo = 0;
        size_t vboBytes = 0;
]==] [==[
        gl::GLuint vao = 0, vbo = 0;
        size_t vboBytes = 0;
        gl::GLint locLight = -1, locLightBase = -1, locLightAt = -1, locLightColour = -1, locLightFalloff = -1, locLightFloor = -1,
                   locMirror = -1, locReflect = -1;
        struct Kept
        {
            std::weak_ptr<const KeptMesh> mesh;
            gl::GLuint vao = 0, vbo = 0;
        };
        std::unordered_map<const KeptMesh *, Kept> kept;

        static void drop(Kept &k)
        {
            const gl::Api &g = gl::api();
            if (k.vao)
                g.DeleteVertexArrays(1, &k.vao);
            if (k.vbo)
                g.DeleteBuffers(1, &k.vbo);
            k = Kept{};
        }

        // The kept meshes no one owns any more.
        void sweepKept()
        {
            std::erase_if(kept, [](auto &entry) {
                if (!entry.second.mesh.expired())
                    return false;
                drop(entry.second);
                return true;
            });
        }

        // Binds a kept mesh's vertex array, its vertices sent the first time.
        void bindKept(const std::shared_ptr<const KeptMesh> &mesh)
        {
            const gl::Api &g = gl::api();
            Kept &k = kept[mesh.get()];
            if (k.vao && !k.mesh.expired())
                return g.BindVertexArray(k.vao);
            drop(k); // (another mesh's, given up, that had this address)
            k.mesh = mesh;
            const size_t count = mesh->vertices.size(), first = count * sizeof(Vertex), each = count * sizeof(mesh->normals[0]);
            g.GenVertexArrays(1, &k.vao);
            g.BindVertexArray(k.vao);
            g.GenBuffers(1, &k.vbo);
            g.BindBuffer(gl::kArrayBuffer, k.vbo);
            g.BufferData(gl::kArrayBuffer, static_cast<gl::GLsizeiptr>(first + 2u * each), nullptr, 0x88E4); // GL_STATIC_DRAW
            g.BufferSubData(gl::kArrayBuffer, 0, static_cast<gl::GLsizeiptr>(first), mesh->vertices.data());
            const auto attribute = [&](gl::GLuint index, gl::GLint size, gl::GLenum type, gl::GLboolean normalized, size_t stride, size_t at) {
                g.VertexAttribPointer(index, size, type, normalized, static_cast<gl::GLsizei>(stride), reinterpret_cast<const void *>(at));
                g.EnableVertexAttribArray(index);
            };
            attribute(0, 3, gl::kFloat, gl::kFalse, sizeof(Vertex), 0);
            attribute(1, 2, gl::kFloat, gl::kFalse, sizeof(Vertex), 12);
            attribute(2, 4, gl::kUnsignedByte, gl::kTrue, sizeof(Vertex), 20);
            attribute(3, 1, gl::kFloat, gl::kFalse, sizeof(Vertex), 24);
            attribute(4, 1, gl::kFloat, gl::kFalse, sizeof(Vertex), 28);
            gl::GLuint index = 5;
            for (const auto *values : {&mesh->normals, &mesh->places})
            {
                if (values->size() == count)
                {
                    const size_t at = first + (index - 5u) * each;
                    g.BufferSubData(gl::kArrayBuffer, static_cast<gl::GLintptr>(at), static_cast<gl::GLsizeiptr>(each), values->data());
                    attribute(index, 3, gl::kFloat, gl::kFalse, sizeof((*values)[0]), at);
                }
                ++index;
            }
        }
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
            locM = g.GetUniformLocation(shader, "uM");
]==] [==[
            locM = g.GetUniformLocation(shader, "uM");
            locLight = g.GetUniformLocation(shader, "uLight");
            locLightBase = g.GetUniformLocation(shader, "uLightBase");
            locLightAt = g.GetUniformLocation(shader, "uLightAt");
            locLightColour = g.GetUniformLocation(shader, "uLightColour");
            locLightFalloff = g.GetUniformLocation(shader, "uLightFalloff");
            locLightFloor = g.GetUniformLocation(shader, "uLightFloor");
            locMirror = g.GetUniformLocation(shader, "uMirror");
            locReflect = g.GetUniformLocation(shader, "uReflect");
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
            for (auto &[copy, c] : sharedCopies)
                g.DeleteTextures(1, &c.id);
]==] [==[
            for (auto &[mesh, k] : kept)
                drop(k);
            kept.clear();
            for (auto &[copy, c] : sharedCopies)
                g.DeleteTextures(1, &c.id);
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
        const size_t bytes = frame->vertices.size() * sizeof(Vertex);
]==] [==[
        if (!gpu.kept.empty())
            gpu.sweepKept();
        const size_t bytes = frame->vertices.size() * sizeof(Vertex);
]==])
    bozo_engine_fix("${bozo_engine_src}/render/present_gl.cpp" [==[
            g.Uniform4fv(gpu.locM, 4, matrix);
]==] [==[
            g.Uniform4fv(gpu.locM, 4, matrix);
            g.Uniform1i(gpu.locLight, batch.kept ? static_cast<int>(batch.light.kind) : 0);
            g.Uniform1i(gpu.locMirror, batch.kept && batch.light.mirror ? 1 : 0);
            if (batch.kept && batch.light.mirror)
                g.Uniform4fv(gpu.locReflect, 4, batch.light.reflect[0]);
            if (batch.kept)
            {
                gpu.bindKept(batch.kept);
                if (batch.light.kind != KeptLight::Own)
                {
                    g.Uniform4fv(gpu.locLightBase, 1, batch.light.base);
                    g.Uniform4fv(gpu.locLightAt, 4, batch.light.at[0]);
                    g.Uniform4fv(gpu.locLightColour, 4, batch.light.colour[0]);
                    g.Uniform4fv(gpu.locLightFalloff, 1, batch.light.falloff);
                    g.Uniform4fv(gpu.locLightFloor, 1, batch.light.floor);
                }
            }
            else
                g.BindVertexArray(gpu.vao);
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_fpu.h" [==[
    inline uint32_t expOf(uint32_t x) { return (x >> 23) & 0xFFu; }
]==] [==[
#ifdef BOZO_OPS_CALLED
    // The recompiled code is built without optimisation, where every helper below would be a slow call of its own: it only
    // declares them, and the port's con_ops.cpp has them optimised.
    uint32_t expOf(uint32_t x);
    uint32_t mantOf(uint32_t x);
    uint32_t hostBits(float f);
    float hostFloat(uint32_t u);
    bool isZero(uint32_t x);
    bool normal(uint32_t x);
    bool eq(uint32_t a, uint32_t b);
    bool lt(uint32_t a, uint32_t b);
    bool le(uint32_t a, uint32_t b);
    uint32_t add(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t sub(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t mul(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t addNearest(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t subNearest(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t div(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t sqrt(uint32_t x, uint32_t &flags);
    uint32_t rsqrt(uint32_t a, uint32_t b, uint32_t &flags);
    uint32_t max(uint32_t a, uint32_t b);
    uint32_t min(uint32_t a, uint32_t b);
    uint32_t toInt(uint32_t x);
    uint32_t fromInt(uint32_t i);
    uint32_t fromFixed(uint32_t i, int fractionBits);
    uint32_t toFixed(uint32_t x, int fractionBits);
#else
    inline uint32_t expOf(uint32_t x) { return (x >> 23) & 0xFFu; }
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_fpu.h" [==[
        return toInt((x & ~(0xFFu << 23)) | (static_cast<uint32_t>(e) << 23));
    }
]==] [==[
        return toInt((x & ~(0xFFu << 23)) | (static_cast<uint32_t>(e) << 23));
    }
#endif
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_vu0.h" [==[
    BOZO_NOINLINE void addExact(R5900Context *ctx, Vec &d, Vec s, Vec t, uint32_t dest) { fmac(ctx, d, s, t, dest, addf); }
]==] [==[
#ifdef BOZO_OPS_CALLED // (ops_fpu.h)
    void add(R5900Context *ctx, Vec &d, const Vec &s, const Vec &t, uint32_t dest);
    void sub(R5900Context *ctx, Vec &d, const Vec &s, const Vec &t, uint32_t dest);
    void mul(R5900Context *ctx, Vec &d, const Vec &s, const Vec &t, uint32_t dest);
    void madd(R5900Context *ctx, Vec &d, const Vec &acc, const Vec &s, const Vec &t, uint32_t dest);
    void msub(R5900Context *ctx, Vec &d, const Vec &acc, const Vec &s, const Vec &t, uint32_t dest);
    inline void max(Vec &d, Vec s, Vec t, uint32_t dest) { apply(d, s, t, dest, ps2f::max); }
    inline void mini(Vec &d, Vec s, Vec t, uint32_t dest) { apply(d, s, t, dest, ps2f::min); }
#else
    BOZO_NOINLINE void addExact(R5900Context *ctx, Vec &d, Vec s, Vec t, uint32_t dest) { fmac(ctx, d, s, t, dest, addf); }
]==])
    bozo_engine_fix("${bozo_engine_src}/include/bozo/ops_vu0.h" [==[
#undef BOZO_VU0_FAST
]==] [==[
#undef BOZO_VU0_FAST
#endif
]==])
    file(WRITE "${bozo_engine_unpack}/${bozo_engine_name}/.release" "${bozo_engine_want}\n")
    file(RENAME "${bozo_engine_unpack}/${bozo_engine_name}" "${bozo_engine_tree}")
    file(REMOVE_RECURSE "${bozo_engine_unpack}")
endif()
