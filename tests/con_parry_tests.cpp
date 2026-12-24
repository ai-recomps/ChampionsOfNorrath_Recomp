// The parry's timing: the first quarter of a second of a rested block, and only of melee attacks.
#include "con_parry.h"

#include <cstdio>

int main()
{
    int failures = 0;
    const auto check = [&](bool ok, const char *what) {
        if (!ok)
            std::printf("FAILED: %s\n", what), ++failures;
    };
    using namespace con::parry;
    const auto after = [](int frames) { return kRested - float(frames) / 60.0f; };
    check(inTime(8, after(0)) && inTime(8, after(14)), "as the block begins");
    check(!inTime(8, after(16)) && !inTime(8, after(600)), "a block held");
    check(!inTime(8, 0.0f) && !inTime(8, 14.0f / 60.0f), "Block pressed again and again");
    check(!inTime(2, kRested) && !inTime(11, kRested), "not blocking");
    check(melee(0x1) && melee(0x4) && melee(0x40008) && melee(0x90008), "blows");
    check(!melee(0x2a) && !melee(0x40) && !melee(0x400) && !melee(0xc040), "arrows and spells");
    return failures ? 1 : 0;
}
