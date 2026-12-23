#include "con_picture.h"

#include "con_world.h"

#include "bozo/render/gl.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace con::picture
{
    namespace
    {
        namespace gl = bozo::render::gl;
        using con::menu::Picture;
        using Target = bozo::render::Renderer::PictureTarget;

        std::mutex g_lock;
        Picture g_settings;
        std::string g_path;

        Picture clamped(Picture p)
        {
            p.contrast = std::clamp(p.contrast, 50, 150);
            p.saturation = std::clamp(p.saturation, 0, 200);
            p.gamma = std::clamp(p.gamma, 50, 200);
            p.glow = std::clamp(p.glow, 0, 3);
            p.shading = std::clamp(p.shading, 0, 3);
            p.relief = std::clamp(p.relief, 0, 3);
            p.sharpness = std::clamp(p.sharpness, 0, 3);
            return p;
        }

        // ---- The pass (present thread) ----------------------------------------------------------------------------
        constexpr const char *kVertex = R"(#version 330 core
out vec2 uv;
void main()
{
    uv = vec2(gl_VertexID == 1 ? 2.0 : 0.0, gl_VertexID == 2 ? 2.0 : 0.0);
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
)";
        // Halves the picture; the first time keeping only what is bright (a soft knee, by the brightest channel, so a
        // coloured flame or spell glows as well as a white one).
        constexpr const char *kDown = R"(#version 330 core
in vec2 uv;
out vec4 colour;
uniform sampler2D uTexture;
uniform vec2 uTexel;
uniform float uBright;
vec3 at(vec2 d)
{
    vec3 c = texture(uTexture, uv + d * uTexel).rgb;
    if (uBright > 0.0)
    {
        float m = max(c.r, max(c.g, c.b));
        c *= smoothstep(0.3, 0.9, m);
    }
    return c;
}
void main()
{
    colour = vec4((at(vec2(-1.0, -1.0)) + at(vec2(1.0, -1.0)) + at(vec2(-1.0, 1.0)) + at(vec2(1.0, 1.0))) * 0.25, 1.0);
}
)";
        // Doubles a smaller level, blended by its alpha over the next one up.
        constexpr const char *kUp = R"(#version 330 core
in vec2 uv;
out vec4 colour;
uniform sampler2D uTexture;
uniform vec2 uTexel;
vec3 at(float x, float y) { return texture(uTexture, uv + vec2(x, y) * uTexel).rgb; }
void main()
{
    vec3 c = at(0.0, 0.0) * 4.0 + (at(-1.0, 0.0) + at(1.0, 0.0) + at(0.0, -1.0) + at(0.0, 1.0)) * 2.0 +
             at(-1.0, -1.0) + at(1.0, -1.0) + at(-1.0, 1.0) + at(1.0, 1.0);
    colour = vec4(c / 16.0, 0.7);
}
)";
        // Depth shading: how much of the space over each point is taken by what stands near it (McGuire's Scalable Ambient
        // Obscurance estimator), from the depth alone, so corners, feet and the undersides of things darken a little.
        // Out: the light left, and the distance for the blur.
        constexpr const char *kShade = R"(#version 330 core
in vec2 uv;
out vec4 colour;
uniform sampler2D uTexture; // depth
uniform vec2 uTexel;
uniform vec4 uEye;
uniform float uStrength;
const float kRadius = 60.0, kFar = 2048.0; // world units: a character is about 50 tall
const float kWidest = 0.12;
const int kSamples = 16;
vec3 place(vec2 at)
{
    // A quarter of a (half size) pixel aside: the middle of a full size one, not the edge between two.
    float away = uEye.y / max((1.0 - texture(uTexture, at + uTexel * 0.25).r) * 4096.0 - uEye.x, 1.0);
    return vec3((at * 2.0 - 1.0) * uEye.zw, 1.0) * away;
}
vec3 slope(vec3 p, vec2 d) // the nearer neighbour's side: not across an edge
{
    vec3 a = place(uv + d) - p, b = p - place(uv - d);
    return abs(a.z) < abs(b.z) ? a : b;
}
void main()
{
    vec3 p = place(uv);
    vec3 n = normalize(cross(slope(p, vec2(0.0, uTexel.y)), slope(p, vec2(uTexel.x, 0.0))));
    // Of the picture's height. Close up (character selection) the reach shrinks with it, in the world too: a whole figure
    // within reach of itself went black.
    float across = min(kRadius / (p.z * uEye.w) * 0.5, kWidest), radius = across * 2.0 * p.z * uEye.w;
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    float turn = float((cell.x * 4 + cell.y * 7 + cell.x * cell.y * 3) & 15) / 16.0 * 6.2831853;
    float sum = 0.0;
    for (int i = 0; i < kSamples; ++i)
    {
        float r = (float(i) + 0.5) / float(kSamples), a = float(i) * 2.3999632 + turn;
        vec2 at = uv + vec2(cos(a) * uTexel.x / uTexel.y, sin(a)) * r * across;
        if (at != clamp(at, 0.0, 1.0))
            continue;
        vec3 v = place(at) - p;
        float vv = dot(v, v), f = max(1.0 - vv / (radius * radius), 0.0);
        sum += f * f * f * max((dot(v, n) - 0.002 * p.z) * radius / (vv + 4.0), 0.0);
    }
    float light = clamp(1.0 - uStrength * sum / float(kSamples), 0.0, 1.0);
    light = mix(light, 1.0, smoothstep(900.0, 1500.0, p.z)); // the fog there has no shade
    float far = clamp(p.z / kFar, 0.0, 1.0) * 255.0;
    colour = vec4(light, floor(far) / 255.0, fract(far), 1.0);
}
)";
        // The 4 x 4 turns averaged out, not across an edge.
        constexpr const char *kSmooth = R"(#version 330 core
out vec4 colour;
uniform sampler2D uTexture;
void main()
{
    ivec2 here = ivec2(gl_FragCoord.xy), last = textureSize(uTexture, 0) - 1;
    vec3 c = texelFetch(uTexture, here, 0).rgb;
    float away = c.g + c.b / 255.0, sum = 0.0, weight = 0.0;
    for (int y = -2; y < 2; ++y)
        for (int x = -2; x < 2; ++x)
        {
            vec3 s = texelFetch(uTexture, clamp(here + ivec2(x, y), ivec2(0), last), 0).rgb;
            float w = max(1.0 - abs(s.g + s.b / 255.0 - away) * 100.0, 0.001);
            sum += s.r * w;
            weight += w;
        }
    colour = vec4(sum / weight);
}
)";
        // Contrast is a power about a dark pivot, not a line about the middle: the game's nights sit below it and a line
        // would sink them to black.
        constexpr const char *kFinal = R"(#version 330 core
in vec2 uv;
out vec4 colour;
uniform sampler2D uTexture;
uniform sampler2D uGlowTexture;
uniform sampler2D uShadeTexture;
uniform float uShade, uGlow, uGamma, uContrast, uSaturation, uSharp;
uniform vec2 uTexel;
uniform sampler2D uDepth;
uniform float uRelief;
uniform vec4 uEye, uUp;
uniform vec4 uLights[4]; // place, squared reach
uniform vec2 uLightPowers[4]; // falloff, strength
vec3 place(vec2 at) // a point of the picture in view space
{
    float away = uEye.y / max((1.0 - texture(uDepth, at).r) * 4096.0 - uEye.x, 1.0);
    return vec3((at * 2.0 - 1.0) * uEye.zw, 1.0) * away;
}
vec3 slope(vec3 p, vec2 d) // the nearer neighbour's side: not across an edge
{
    vec3 a = place(uv + d) - p, b = p - place(uv - d);
    return abs(a.z) < abs(b.z) ? a : b;
}
// How high the texture stands there: what is painted light sticks out. Past an edge, as high as here.
float painted(vec2 at)
{
    return log(dot(texture(uTexture, at).rgb, vec3(0.299, 0.587, 0.114)) + 0.04);
}
float height(vec2 at, float z, float here)
{
    float h = clamp(painted(at), here - 0.3, here + 0.3); // a black outline is no canyon
    return mix(h, here, smoothstep(0.02, 0.05, abs(place(at).z / z - 1.0)));
}
// The painted surface lit as if it had that shape: the light it gains or loses against the flat one, from the game's own
// nearest lights and a little from above.
float relief()
{
    vec3 p = place(uv), x = slope(p, vec2(uTexel.x, 0.0)), y = slope(p, vec2(0.0, uTexel.y));
    vec3 across = cross(y, x);
    float size = max(length(across), 1e-6), here = painted(uv);
    vec3 n = across / size;
    // Over about a texel of the game's, not a pixel: close up that shows the filter's facets.
    float reach = clamp(0.8 / max(2.0 * uTexel.y * uEye.w * p.z, 1e-6), 1.0, 8.0);
    vec2 rise = vec2(0.0);
    for (int s = -1; s <= 1; ++s)
    {
        vec2 dx = uTexel * reach * vec2(1.0, 0.7 * float(s)), dy = uTexel * reach * vec2(0.7 * float(s), 1.0);
        rise += vec2(height(uv + dx, p.z, here) - height(uv - dx, p.z, here),
                     height(uv + dy, p.z, here) - height(uv - dy, p.z, here)) / (6.0 * reach);
    }
    vec3 tilt = (rise.x * cross(y, n) + rise.y * cross(n, x)) / size * uRelief;
    vec3 bent = normalize(n - tilt * min(1.0, 0.8 / max(length(tilt), 1e-6)));
    float flatLight = 1.0 + 0.6 * max(dot(n, uUp.xyz), 0.0), light = 1.0 + 0.6 * max(dot(bent, uUp.xyz), 0.0);
    for (int l = 0; l < 4; ++l)
    {
        vec3 to = uLights[l].xyz - p;
        float d2 = dot(to, to), share = clamp((uLights[l].w - d2) * uLightPowers[l].x, 0.0, 1.0) * uLightPowers[l].y;
        to /= sqrt(max(d2, 1.0));
        flatLight += share * max(dot(n, to), 0.0);
        light += share * max(dot(bent, to), 0.0);
    }
    return mix(light / flatLight, 1.0, smoothstep(500.0, 900.0, p.z));
}
void main()
{
    vec3 c = texture(uTexture, uv).rgb;
    float lit = uRelief > 0.0 ? mix(relief(), 1.0, smoothstep(0.45, 0.85, max(c.r, max(c.g, c.b)))) : 1.0;
    if (uSharp > 0.0) // less where there is contrast already: no halos (after AMD's contrast adaptive sharpening)
    {
        vec3 a = texture(uTexture, uv - vec2(uTexel.x, 0.0)).rgb, b = texture(uTexture, uv + vec2(uTexel.x, 0.0)).rgb;
        vec3 d = texture(uTexture, uv - vec2(0.0, uTexel.y)).rgb, e = texture(uTexture, uv + vec2(0.0, uTexel.y)).rgb;
        vec3 low = min(c, min(min(a, b), min(d, e))), high = max(c, max(max(a, b), max(d, e)));
        vec3 w = -uSharp * sqrt(clamp(min(low, 1.0 - high) / max(high, 0.001), 0.0, 1.0));
        c = clamp((c + (a + b + d + e) * w) / (1.0 + 4.0 * w), 0.0, 1.0);
    }
    c *= lit;
    if (uShade > 0.0) // not over what gives light itself: flames and spells have no depth of their own
        c *= mix(texture(uShadeTexture, uv).r, 1.0, smoothstep(0.45, 0.85, max(c.r, max(c.g, c.b))));
    c += texture(uGlowTexture, uv).rgb * uGlow * (1.0 - c);
    c = pow(max(c, 0.0), vec3(1.0 / uGamma));
    const float pivot = 0.3;
    float luma = dot(c, vec3(0.299, 0.587, 0.114));
    // On the brightness, not per channel: contrast leaves the hue and saturation to their own setting.
    float wanted = luma < pivot ? pivot * pow(luma / pivot, uContrast)
                                : 1.0 - (1.0 - pivot) * pow((1.0 - min(luma, 1.0)) / (1.0 - pivot), uContrast);
    c *= luma > 0.0 ? wanted / luma : 1.0;
    c = mix(vec3(wanted), c, uSaturation);
    float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    colour = vec4(clamp(c + (noise - 0.5) / 255.0, 0.0, 1.0), 1.0);
}
)";

        struct Program
        {
            gl::GLuint id = 0;
            gl::GLint at(const char *name) const { return gl::api().GetUniformLocation(id, name); }
        };

        gl::GLuint shader(gl::GLenum type, const char *text)
        {
            const gl::Api &g = gl::api();
            const gl::GLuint id = g.CreateShader(type);
            g.ShaderSource(id, 1, &text, nullptr);
            g.CompileShader(id);
            gl::GLint ok = 0;
            g.GetShaderiv(id, gl::kCompileStatus, &ok);
            if (!ok)
            {
                char log[1024] = "";
                g.GetShaderInfoLog(id, sizeof log, nullptr, log);
                std::fprintf(stderr, "con: picture shader: %s\n", log);
            }
            return id;
        }

        bool build(Program &p, const char *fragment)
        {
            const gl::Api &g = gl::api();
            const gl::GLuint v = shader(gl::kVertexShader, kVertex), f = shader(gl::kFragmentShader, fragment);
            p.id = g.CreateProgram();
            g.AttachShader(p.id, v);
            g.AttachShader(p.id, f);
            g.LinkProgram(p.id);
            g.DeleteShader(v);
            g.DeleteShader(f);
            gl::GLint ok = 0;
            g.GetProgramiv(p.id, gl::kLinkStatus, &ok);
            return ok != 0;
        }

        struct Image
        {
            gl::GLuint texture = 0, framebuffer = 0;
            int width = 0, height = 0;

            void size(int w, int h, bool depth = false)
            {
                const gl::Api &g = gl::api();
                if (!texture)
                {
                    g.GenTextures(1, &texture);
                    g.GenFramebuffers(1, &framebuffer);
                }
                g.BindTexture(gl::kTexture2D, texture);
                if (w == width && h == height)
                    return;
                width = w, height = h;
                g.TexImage2D(gl::kTexture2D, 0, gl::GLint(depth ? gl::kDepth24Stencil8 : gl::kRgba8), w, h, 0,
                             depth ? gl::kDepthStencil : gl::kRgba, depth ? gl::kUnsignedInt248 : gl::kUnsignedByte, nullptr);
                const gl::GLint filter = gl::GLint(depth ? gl::kNearest : gl::kLinear);
                g.TexParameteri(gl::kTexture2D, gl::kTextureMinFilter, filter);
                g.TexParameteri(gl::kTexture2D, gl::kTextureMagFilter, filter);
                g.TexParameteri(gl::kTexture2D, gl::kTextureWrapS, gl::GLint(gl::kClampToEdge));
                g.TexParameteri(gl::kTexture2D, gl::kTextureWrapT, gl::GLint(gl::kClampToEdge));
                g.BindFramebuffer(gl::kFramebuffer, framebuffer);
                g.FramebufferTexture2D(gl::kFramebuffer, depth ? gl::kDepthStencilAttachment : gl::kColorAttachment0, gl::kTexture2D,
                                       texture, 0);
            }
            void drawInto() const
            {
                gl::api().BindFramebuffer(gl::kFramebuffer, framebuffer);
                gl::api().Viewport(0, 0, width, height);
            }
        };

        constexpr int kLevels = 8;
        struct Gpu
        {
            bool tried = false, ready = false;
            gl::GLuint vao = 0;
            Program down, up, shade, smooth, final;
            Image scene, levels[kLevels], depth, shades[2];
        } g_gpu; // the window's one context, for the program's life

        void triangle(const Program &p, const Image &from)
        {
            const gl::Api &g = gl::api();
            g.UseProgram(p.id);
            g.BindTexture(gl::kTexture2D, from.texture);
            g.Uniform1i(p.at("uTexture"), 0);
            g.Uniform2f(p.at("uTexel"), 1.0f / float(from.width), 1.0f / float(from.height));
        }

        void draw(const Target &t)
        {
            const Picture p = settings();
            const con::world::Eye eye = con::world::eye();
            if (!t.scene || !eye.world || t.width < 16 || t.height < 16 || p == Picture{100, 100, 100, 0, 0, 0, 0})
                return;
            const gl::Api &g = gl::api();
            Gpu &gpu = g_gpu;
            if (!gpu.tried)
            {
                gpu.tried = true;
                g.GenVertexArrays(1, &gpu.vao);
                gpu.ready = build(gpu.down, kDown) && build(gpu.up, kUp) && build(gpu.shade, kShade) && build(gpu.smooth, kSmooth) &&
                            build(gpu.final, kFinal);
                if (!gpu.ready)
                    std::fprintf(stderr, "con: the picture options are off (shader)\n");
            }
            if (!gpu.ready)
                return;
            g.Disable(gl::kDepthTest);
            g.Disable(gl::kStencilTest);
            g.Disable(gl::kScissorTest);
            g.Disable(gl::kCullFace);
            g.Disable(gl::kBlend);
            g.ColorMask(gl::kTrue, gl::kTrue, gl::kTrue, gl::kTrue);
            g.ActiveTexture(gl::kTexture0);
            g.BindVertexArray(gpu.vao);

            gpu.scene.size(t.width, t.height);
            g.BindFramebuffer(gl::kFramebuffer, t.framebuffer);
            g.CopyTexSubImage2D(gl::kTexture2D, 0, 0, 0, t.x, t.y, t.width, t.height);

            constexpr float kShades[] = {0.0f, 0.7f, 1.4f, 2.4f};
            constexpr float kRelief[] = {0.0f, 1.5f, 3.0f, 5.0f}, kSharp[] = {0.0f, 0.08f, 0.13f, 0.18f};
            const bool shade = p.shading && eye.depthOffset > 0.0f, relief = p.relief && eye.depthOffset > 0.0f;
            const float values[4] = {eye.depthScale, eye.depthOffset, eye.halfWidth, eye.halfHeight};
            if (shade || relief)
            {
                gpu.depth.size(t.sceneWidth, t.sceneHeight, true);
                g.BindFramebuffer(gl::kReadFramebuffer, t.scene);
                g.BindFramebuffer(gl::kDrawFramebuffer, gpu.depth.framebuffer);
                g.BlitFramebuffer(0, 0, t.sceneWidth, t.sceneHeight, 0, 0, t.sceneWidth, t.sceneHeight, gl::kDepthBufferBit, gl::kNearest);
            }
            if (shade)
            {
                for (Image &image : gpu.shades)
                    image.size(t.width / 2, t.height / 2);
                gpu.shades[0].drawInto();
                triangle(gpu.shade, gpu.depth);
                g.Uniform2f(gpu.shade.at("uTexel"), 2.0f / float(t.width), 2.0f / float(t.height));
                g.Uniform4fv(gpu.shade.at("uEye"), 1, values);
                g.Uniform1f(gpu.shade.at("uStrength"), kShades[p.shading]);
                g.DrawArrays(gl::kTriangles, 0, 3);
                gpu.shades[1].drawInto();
                triangle(gpu.smooth, gpu.shades[0]);
                g.DrawArrays(gl::kTriangles, 0, 3);
            }

            if (p.glow)
            {
                // Down to about twelve rows whatever the resolution, so the glow is as wide in the picture at any size.
                int count = 0;
                for (int w = t.width / 2, h = t.height / 2; count < kLevels && h >= 12 && w >= 12; ++count, w /= 2, h /= 2)
                {
                    const Image &from = count ? gpu.levels[count - 1] : gpu.scene;
                    gpu.levels[count].size(w, h);
                    gpu.levels[count].drawInto();
                    triangle(gpu.down, from);
                    g.Uniform1f(gpu.down.at("uBright"), count ? 0.0f : 1.0f);
                    g.DrawArrays(gl::kTriangles, 0, 3);
                }
                g.Enable(gl::kBlend);
                g.BlendEquation(gl::kFuncAdd);
                g.BlendFunc(gl::kSrcAlpha, gl::kOneMinusSrcAlpha);
                for (int i = count - 1; i > 0; --i)
                {
                    gpu.levels[i - 1].drawInto();
                    triangle(gpu.up, gpu.levels[i]);
                    g.DrawArrays(gl::kTriangles, 0, 3);
                }
                g.Disable(gl::kBlend);
            }

            g.BindFramebuffer(gl::kFramebuffer, t.framebuffer);
            g.Viewport(t.x, t.y, t.width, t.height);
            g.ActiveTexture(gl::kTexture0 + 1);
            g.BindTexture(gl::kTexture2D, p.glow ? gpu.levels[0].texture : 0);
            g.ActiveTexture(gl::kTexture0 + 2);
            g.BindTexture(gl::kTexture2D, shade ? gpu.shades[1].texture : 0);
            g.ActiveTexture(gl::kTexture0 + 3);
            g.BindTexture(gl::kTexture2D, relief ? gpu.depth.texture : 0);
            g.ActiveTexture(gl::kTexture0);
            triangle(gpu.final, gpu.scene);
            constexpr float kGlow[] = {0.0f, 0.5f, 1.0f, 1.8f};
            g.Uniform1i(gpu.final.at("uShadeTexture"), 2);
            g.Uniform1f(gpu.final.at("uShade"), shade ? 1.0f : 0.0f);
            g.Uniform1i(gpu.final.at("uGlowTexture"), 1);
            g.Uniform1f(gpu.final.at("uGlow"), kGlow[p.glow]);
            g.Uniform1f(gpu.final.at("uRelief"), relief ? kRelief[p.relief] : 0.0f);
            for (size_t i = 0; i < eye.lights.size(); ++i) {
                const con::world::Light &light = eye.lights[i];
                const float place[4] = {light.at[0], light.at[1], light.at[2], light.reach2};
                const std::string at = "[" + std::to_string(i) + "]";
                g.Uniform4fv(gpu.final.at(("uLights" + at).c_str()), 1, place);
                g.Uniform2f(gpu.final.at(("uLightPowers" + at).c_str()), light.falloff, light.strength);
            }
            g.Uniform4fv(gpu.final.at("uEye"), 1, values);
            g.Uniform1i(gpu.final.at("uDepth"), 3);
            const float up[4] = {eye.up[0], eye.up[1], eye.up[2], 0.0f};
            g.Uniform4fv(gpu.final.at("uUp"), 1, up);
            g.Uniform1f(gpu.final.at("uSharp"), kSharp[p.sharpness]);
            g.Uniform1f(gpu.final.at("uGamma"), float(p.gamma) / 100.0f);
            g.Uniform1f(gpu.final.at("uContrast"), float(p.contrast) / 100.0f);
            g.Uniform1f(gpu.final.at("uSaturation"), float(p.saturation) / 100.0f);
            g.DrawArrays(gl::kTriangles, 0, 3);
            for (gl::GLenum unit : {3, 2, 1, 0})
            {
                g.ActiveTexture(gl::kTexture0 + unit);
                g.BindTexture(gl::kTexture2D, 0);
            }
        }
    }

    void install(const std::string &configDir)
    {
        const char *named = std::getenv("CON_PICTURE_CONFIG");
        g_path = named && *named ? named : configDir.empty() ? "" : (std::filesystem::path(configDir) / "picture.ini").string();
        std::ifstream in(g_path);
        Picture p;
        for (std::string line; std::getline(in, line);)
        {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || line[0] == '#')
                continue;
            const std::string key = line.substr(0, eq);
            char *end = nullptr;
            const int value = int(std::strtol(line.c_str() + eq + 1, &end, 10));
            if (end == line.c_str() + eq + 1)
                continue;
            if (key == "contrast")
                p.contrast = value;
            else if (key == "saturation")
                p.saturation = value;
            else if (key == "gamma")
                p.gamma = value;
            else if (key == "glow")
                p.glow = value;
            else if (key == "shading")
                p.shading = value;
            else if (key == "relief")
                p.relief = value;
            else if (key == "sharpness")
                p.sharpness = value;
        }
        g_settings = clamped(p);
        bozo::render::Renderer::instance().setPicturePass(&draw);
    }

    Picture settings()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        return g_settings;
    }

    void set(const Picture &picture)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        const Picture p = clamped(picture);
        if (p == g_settings)
            return;
        g_settings = p;
        if (g_path.empty())
            return;
        std::ofstream out(g_path, std::ios::trunc);
        out << "# The 3D picture's look, set on the Display page: percent (100 as the game drew it), the others 0 to 3.\n"
            << "contrast=" << p.contrast << "\nsaturation=" << p.saturation << "\ngamma=" << p.gamma << "\nglow=" << p.glow
            << "\nshading=" << p.shading << "\nrelief=" << p.relief << "\nsharpness=" << p.sharpness << "\n";
    }
}
