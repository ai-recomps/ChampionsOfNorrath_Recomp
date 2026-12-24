// Which drops are steps, and the height a player is drawn at over stairs, ledges, objects and in the air.
#include "con_feet.h"

#include <cmath>
#include <cstdio>

int main()
{
    int failures = 0;
    const auto check = [&](bool ok, const char *what) {
        if (!ok)
            std::printf("FAILED: %s\n", what), ++failures;
    };
    using namespace con::feet;
    check(steppedDown(99.85f, -9.0f, 9.0f, 92.0f) && steppedDown(99.85f, -9.0f, 9.0f, 88.0f), "a step down");
    check(!steppedDown(99.85f, -9.0f, 9.0f, 60.0f), "a ledge");
    check(!steppedDown(99.0f, -18.0f, 9.0f, 92.0f), "falling already");
    check(!steppedDown(100.0f, 0.0f, 9.0f, 92.0f), "at rest on an object");
    check(!steppedDown(99.85f, -9.0f, 9.0f, 99.85f), "on the floor");

    check(drawnAt(100, 0, 100, 100) == 100, "level floor");
    check(drawnAt(100, 0, 100, 90) == 90 && drawnAt(99.85f, -9, 92, 84) == 84, "stairs, standing and stepping down");
    check(drawnAt(120, 0, 100, 90) == 120, "on an object");
    check(drawnAt(150, -90, 100, 90) == 150 && drawnAt(124, -90, 100, 90) == 124, "in the air");
    check(std::fabs(drawnAt(118, -90, 100, 90) - 104) < 0.01f, "landing");
    check(drawnAt(90, 0, 100, 82) == 82, "the next step up in reach");
    return failures ? 1 : 0;
}
