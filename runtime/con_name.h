// The character name screen (playerSelectionTask's name pad, select mode 4) takes the PC keyboard: letters, digits and
// space type into the name, Backspace erases, Enter is Done. The pad and its on-screen grid still work.
#pragma once

namespace con::name
{
    // Any thread: a key typed (a letter, a digit, ' ', 8 for Backspace, 13 for Enter); dropped unless naming().
    void typed(char key);
    // Any thread: the name pad ran in the last quarter second (the keyboard's pad bindings stand down for typing keys).
    bool naming();
}
