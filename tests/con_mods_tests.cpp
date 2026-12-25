// mods.ini: what a player's file means, and what the game says of the lines it cannot use.
#include "con_mods_file.h"

#include <cstdio>
#include <sstream>

namespace
{
    int g_failures = 0;
    void check(bool ok, const char *what)
    {
        if (!ok) {
            std::fprintf(stderr, "failed: %s\n", what);
            ++g_failures;
        }
    }
    con::mods::File read(const std::string &text)
    {
        std::istringstream in(text);
        return con::mods::parse(in);
    }
}

int main()
{
    using namespace con::mods;
    check(read(std::string(kTemplate)).errors.empty() && read(std::string(kTemplate)).items.empty(), "the template does nothing by itself");

    // The template's examples, switched on.
    std::string on;
    std::istringstream lines{std::string(kTemplate)};
    for (std::string line; std::getline(lines, line);)
        on += (line.size() > 1 && line[0] == '#' && line[1] != ' ' ? line.substr(1) : line) + "\n";
    const File file = read(on);
    for (const std::string &error : file.errors)
        std::fprintf(stderr, "template: %s\n", error.c_str());
    check(file.errors.empty(), "the template's examples are correct");
    check(file.items.size() == 1 && file.items[0].name == "Frostbrand" && file.items[0].base == "longsword" &&
              file.items[0].attributes.size() == 3 && file.items[0].high == 35 && file.items[0].chance == 2.0, "the example item");
    check(file.abilities.size() == 1 && file.abilities[0].base == 23 && file.abilities[0].damage == 200, "the example ability");
    check(file.classes.size() == 1 && file.classes[0].base == 0 && file.classes[0].stats == std::array<int32_t, 4>{2, 3, 0, 0} &&
              file.classes[0].abilities == std::vector<int32_t>{-2, -1, -1, 56}, "the example class");

    check(attribute("fireburst5,20-30") && attribute("requiredlevel12") && attribute("poisonburst3,40"), "the game's attributes");
    check(!attribute("firedamage5") && !attribute("requiredlevel") && !attribute("speed10") && !attribute("") &&
              !attribute("mesh1234567") && attribute("attackspeed4") && !attribute("attackspeed5") && !attribute("attackspeed15"),
          "not the game's attributes");

    const File windows = read("\xef\xbb\xbf[item A]\r\nbase = Long Sword\r\nattributes = critical5+mesh2, armorbonus3\r\nchance = 0.5%\r\nlevel=4\r\n");
    check(windows.errors.empty() && windows.items.size() == 1 && windows.items[0].base == "longsword" &&
              windows.items[0].attributes.size() == 3 && windows.items[0].chance == 0.5 && windows.items[0].low == 4, "a file from Notepad");

    for (const char *bad : {"base = x", "[item A]\nbase = club", "[thing A]", "[item]", "[item A", "]", "[]", "[item A]\nnonsense",
                            "[ability A]\nbase = firestorm", "[ability A]", "[class A]\nbase = Monk", "[ability Shock]\nbase = shock",
                            "[class A]\nbase = Wizard\nabilities = Nothing", "[class A]\nbase = Wizard\nabilities = Blunt",
                            "[class A]\nbase = Wizard\nstrength = 999999999999", "[item A]\nbase = club\nattributes = critical1\nchance = -1",
                            "[item A]\nbase = club\nattributes = critical1\nlevel = 9-3", "[item A]\nbase = club\nattributes = critical1\nchance =",
                            "[item A]\nbase = club\nattributes = critical1 critical2 critical3 critical4 critical5",
                            "[class Wizard]\nbase = Wizard", "[item \xc3\xa9]\nbase = club\nattributes = critical1"})
        check(!read(bad).errors.empty(), bad);
    check(read("[item A]\nbase = club\nattributes = critical1\nlevel = 9-3").items.size() == 1, "one bad line costs that line only");
    const File kept = read("[ability A]\n[ability B]\nbase = shock\n[class C]\nbase = Cleric\nabilities = B");
    check(kept.abilities.size() == 2 && kept.classes[0].abilities == std::vector<int32_t>{-3}, "a broken ability keeps its place");
    check(read("[item A]\n[item a]").errors.size() >= 2, "a name twice");
    check(classMark("Frost Knight") == classMark("frost knight") && classMark("Frost Knight") > 0 && classMark("Monk") != classMark("Frost Knight"),
          "a class's mark follows its name");

    // The launcher's editor: what it writes reads back the same.
    File edited = file;
    edited.legendaryChance = 2.5;
    edited.legendaryPower = 150;
    edited.items[0].chance = 0.5;
    edited.items.push_back({"Bow of Ash", "longbow", {"fireburst5,20-30", "requiredlevel12"}, 3, 9, 0, 100.0, Rarity::Unique});
    const std::string written = write(edited);
    const File again = read(written);
    check(again.errors.empty() && write(again) == written, "written and read back the same");
    check(again.legendaryChance == 2.5 && again.legendaryPower == 150 && again.items.size() == 2 && again.items[0].chance == 0.5 &&
              again.items[1].attributes == edited.items[1].attributes && again.items[1].low == 3 && again.items[1].high == 9 &&
              again.items[1].rarity == Rarity::Unique && again.abilities[0].base == 23 && again.abilities[0].description == file.abilities[0].description &&
              again.classes[0].abilities == file.classes[0].abilities && again.classes[0].stats == file.classes[0].stats,
          "nothing is lost when the editor saves");
    check(read("").legendaryChance == 1.0 && read("[legendary]\nchance = 0").legendaryChance == 0.0 &&
              !read("[legendary]\npower = 5").errors.empty() && !read("[legendary]\nrarity = 1").errors.empty(), "the Legendary tier's settings");
    check(stamp(read(""), "1") == stamp(read(std::string(kTemplate)), "1") && stamp(file, "1") == stamp(read("# mine\n" + on), "1"),
          "comments do not keep players apart");
    check(stamp(read(""), "1") != stamp(read(""), "2") && stamp(read(""), "1") != stamp(read("[legendary]\nchance = 1.1"), "1") &&
              stamp(file, "1") != stamp(edited, "1"), "another version or other loot does");
    for (const Form &form : kForms) {
        std::string word(form.word); // every d a 3: attackspeed3, fireburst3,3-3
        for (size_t i = 0; i < word.size(); ++i)
            if (word[i] == 'd' && (i + 1 == word.size() || word[i + 1] == '-' || word[i + 1] == ','))
                word[i] = '3';
        check(attribute(word), word.c_str());
    }
    if (!g_failures)
        std::puts("mods.ini: all checks passed");
    return g_failures ? 1 : 0;
}
