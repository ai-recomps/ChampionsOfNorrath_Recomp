// The memory card on the host (BozoEngine's libs/mc.cpp with cmake/bozo_engine_fetch.cmake's fix): a save replaces the
// old one only when the game closes it, and one the disk refuses leaves the old one.
#include "bozo/libs/mc.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>

namespace fs = std::filesystem;
using bozo::libs::McCard;

static void check(bool ok, const char *what)
{
    if (ok)
        return;
    std::fprintf(stderr, "FAILED: %s\n", what);
    std::exit(1);
}

static std::string read(const fs::path &p)
{
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static void set(McCard &card, const std::string &path, const std::string &data)
{
    card.find(path)->data.assign(data.begin(), data.end());
}

int main()
{
    const fs::path root = fs::temp_directory_path() / ("con-saves-tests-" + std::to_string(std::random_device{}()));
    const fs::path host = root / "mc0", part = root / "mc0.part", save = host / "BASLUS" / "slot0";
    McCard card;
    card.format(host.string(), {});
    card.create("BASLUS", true, {});
    check(card.changed("BASLUS", true) && fs::is_directory(host / "BASLUS"), "the folder is made");
    card.create("BASLUS/slot0", false, {});
    set(card, "BASLUS/slot0", "old");
    check(card.changed("BASLUS/slot0", false) && !fs::exists(save), "nothing in the card before the game closes the file");
    check(card.changed("BASLUS/slot0", true) && read(save) == "old" && !fs::exists(part), "closed: the save is there");

    set(card, "BASLUS/slot0", "new, half");
    check(card.changed("BASLUS/slot0", false) && read(save) == "old", "the old save stays while the new one is written");
    McCard again;
    again.format(host.string(), {});
    check(again.list("").size() == 1 && again.list("BASLUS").size() == 1 && again.find("BASLUS/slot0")->data.size() == 3,
          "a crash there: the next start finds the old save, and no other file");
    set(card, "BASLUS/slot0", "new, whole");
    check(card.changed("BASLUS/slot0", false) && card.changed("BASLUS/slot0", true) && read(save) == "new, whole", "replaced");

    // The disk refuses (a folder where the temporary file goes): an error, the old save on the disk and on the card, and
    // the close that follows does not write.
    fs::create_directories(part / "x");
    set(card, "BASLUS/slot0", "refused");
    check(!card.changed("BASLUS/slot0", false), "a refused write is an error");
    check(read(save) == "new, whole" && card.find("BASLUS/slot0")->data.size() == 10, "the old save is kept");
    check(card.changed("BASLUS/slot0", true) && read(save) == "new, whole", "the close after it changes nothing");
    card.create("BASLUS/slot1", false, {});
    check(!card.changed("BASLUS/slot1", false) && !card.exists("BASLUS/slot1"), "a refused new save is not on the card");
    fs::remove_all(root);
    std::puts("con-saves-tests: pass");
}
