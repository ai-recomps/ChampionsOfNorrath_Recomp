// The over-the-shoulder camera's aim: shots from the player meet the middle of the view, the stick rests, and only skills
// with a direction turn the player.
#include "con_camera.h"

#include <cstdio>
#include <cstdlib>

int main()
{
    int failures = 0;
    const auto check = [&](bool ok, const char *what) {
        if (!ok)
            std::printf("FAILED: %s\n", what), ++failures;
    };
    using namespace con::camera;
    // Straight behind the player: exactly the view's direction, also across the end of the 16 bits.
    check(aimHeading({-100, 0}, {1, 0}, {0, 0}, 100, 300) == 0, "ahead along x");
    check(std::abs(aimHeading({0, -100}, {0, 1}, {0, 0}, 100, 300) - 0x4000) <= 1, "ahead along y");
    check(std::abs(int(aimHeading({100, 0}, {-1, 0}, {0, 0}, 100, 300))) >= 0x7fff, "ahead along -x");
    // Over the right shoulder (the view 30 to the right, -y): a little to the right, and there at 300.
    const float turned = aimHeading({-100, -30}, {1, 0}, {0, 0}, 100, 300) * (3.14159265f / 32768.0f);
    check(std::fabs(std::tan(turned) * 300.0f + 30.0f) < 0.1f, "meets the view at the reach");
    // Looking down: the same heading as level.
    check(aimHeading({-100, -30}, {0.5f, 0}, {0, 0}, 100, 300) == aimHeading({-100, -30}, {1, 0}, {0, 0}, 100, 300), "pitch");
    check(stickCurve(0.1f) == 0.0f && stickCurve(-1.0f) == -1.0f && stickCurve(1.2f) == 1.0f && stickCurve(0.5f) < 0.5f, "stick");
    check(aimedSkill(43) && aimedSkill(37) && !aimedSkill(55) && aimedSkill(35) && aimedSkill(49) && !aimedSkill(53) && !aimedSkill(-1), "aimed skills");
    check(shotSkill(37) && shotSkill(1) && !shotSkill(34) && !shotSkill(35) && !shotSkill(49) && !shotSkill(43) && !shotSkill(47) && !shotSkill(50), "skills with a crosshair");
    // A creature 100 ahead, 10 wide and 60 high.
    check(std::fabs(pastUpright({0, 0, 30}, {200, 0, 0}, {100, 8, 0}, 10, 60) - 0.5f) < 1e-4f, "a creature in the way");
    check(pastUpright({0, 0, 30}, {200, 0, 0}, {100, 20, 0}, 10, 60) == 1.0f && pastUpright({0, 0, 80}, {200, 0, 0}, {100, 0, 0}, 10, 60) == 1.0f &&
          pastUpright({0, 0, 30}, {-200, 0, 0}, {100, 0, 0}, 10, 60) == 1.0f && pastUpright({0, 0, 30}, {0, 0, -50}, {100, 0, 0}, 10, 60) == 1.0f, "past a creature");
    check(std::fabs(pastUpright({0, 0, 130}, {200, 0, -200}, {100, 0, 0}, 10, 60) - 0.5f) < 1e-4f, "a creature below");
    // A wall 60 behind, seen from both sides; beside it, behind the start and past the end are free.
    const std::array<float, 3> a{-60, -50, -50}, b{-60, 50, -50}, c{-60, 0, 80};
    check(std::fabs(freeBefore({0, 0, 0}, {-120, 0, 0}, a, b, c) - 0.5f) < 1e-4f, "wall in the way");
    check(std::fabs(freeBefore({-120, 0, 0}, {120, 0, 0}, a, b, c) - 0.5f) < 1e-4f, "wall from its other side");
    check(freeBefore({0, 200, 0}, {-120, 0, 0}, a, b, c) == 1.0f && freeBefore({0, 0, 0}, {120, 0, 0}, a, b, c) == 1.0f &&
          freeBefore({0, 0, 0}, {-50, 0, 0}, a, b, c) == 1.0f && freeBefore({0, 0, 0}, {0, 10, 0}, a, b, c) == 1.0f, "free");
    // A blade across the lower half, near: not the middle's five points, but more than a third of the picture.
    std::array<float, 16> flat{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0}; // (x, y, z) to (x, y, w = z)
    const auto sheet = [](float x0, float y0, float x1, float y1, float z) {
        std::vector<bozo::render::Vertex> v(6);
        const float at[6][2] = {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y0}, {x1, y1}, {x0, y1}};
        for (int i = 0; i < 6; ++i)
            v[i].x = at[i][0] * z, v[i].y = at[i][1] * z, v[i].z = z;
        return v;
    };
    const uint64_t half = cover(flat, sheet(-650, 40, 650, 230, 50), 75, 640);
    check(!fillsMiddle(half) && solidity(half) == 0.0f, "a blade over the lower half");
    check(fillsMiddle(cover(flat, sheet(-650, -230, 650, 230, 50), 75, 640)), "all of it");
    const float side = solidity(cover(flat, sheet(-650, -230, -300, 230, 50), 75, 640));
    check(side > 0.0f && side < 1.0f && solidity(0) == 1.0f, "one side");
    check(cover(flat, sheet(-650, -230, 650, 230, 100), 75, 640) == 0 && cover(flat, sheet(-650, -230, 650, 230, -50), 75, 640) == 0, "far or behind");
    check(reaches(flat, {-650, -230, 50}, {650, 230, 200}, 75) && !reaches(flat, {-650, -230, 100}, {650, 230, 200}, 75) &&
              !reaches(flat, {-650, -230, -90}, {650, 230, -50}, 75), "a box far or behind");
    return failures != 0;
}
