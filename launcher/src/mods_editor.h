#pragma once

#include "con_mods_file.h"

#include <array>
#include <filesystem>
#include <string>
#include <vector>

// CoN Editor's pages (editor_main.cpp): the player's own items, abilities and classes and the Legendary tier, in the game's
// mods.ini (runtime/con_mods_file.h reads and writes it).
struct ModsEditor
{
    enum class Tab { Items, Abilities, Classes, Legendary };

    bool quit = false; // the player closed the window and has answered about their changes
    Tab tab = Tab::Items;

    void open(const std::string &userFolder);
    void draw(float width, float height);
    bool changed() const { return con::mods::write(file_) != saved_; }
    void close(); // quits, but asks first when there are changes
    bool save();
    void add(); // one more of the page shown (not on Legendary)

private:
    bool drawItem(con::mods::Item &item);
    bool drawAbility(con::mods::Ability &ability, size_t index);
    bool drawClass(con::mods::Class &c);
    void drawLegendary();
    void drawAttribute(std::string &attribute);
    void pickBase(std::string &base);
    void remove(size_t index);
    std::string problem() const; // why the game could not use the file as it is now, else ""

    std::filesystem::path folder_;
    con::mods::File file_;
    std::string saved_, message_, filter_;
    bool failed_ = false, ask_ = false;
    std::vector<std::string> left_; // lines of a hand-written file that could not be read
    std::array<int, 4> selected_{};
    std::array<std::vector<std::string>, 3> bases_;  // from mods-items.txt: weapons, armor, the rest
    std::array<std::vector<std::string>, 5> places_; // and each class's ability tree
};
