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
# until the player says otherwise, and the upscaled copies get a fine grain where the texture has any. The tag in .release makes a tree unpacked without them be unpacked again.
set(bozo_engine_want "${bozo_engine_version} ${bozo_engine_sha256} con-fixes-8")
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
    file(WRITE "${bozo_engine_unpack}/${bozo_engine_name}/.release" "${bozo_engine_want}\n")
    file(RENAME "${bozo_engine_unpack}/${bozo_engine_name}" "${bozo_engine_tree}")
    file(REMOVE_RECURSE "${bozo_engine_unpack}")
endif()
