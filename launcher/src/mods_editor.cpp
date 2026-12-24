#include "mods_editor.h"

#include "imgui.h"
#include "platform.h"
#include "ui.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

namespace fs = std::filesystem;
namespace mods = con::mods;
using ui::S;

namespace
{
    constexpr float kLabel = 130;
    constexpr std::array<const char *, 4> kTabs = {"Items", "Abilities", "Classes", "Legendary finds"};
    constexpr std::array<unsigned, 5> kRarityColors = {0xffffff, 0x5a9cff, 0xffd820, 0xc060ff, 0xff8a28}; // as the beams

    std::string contents(const fs::path &path)
    {
        std::ifstream in(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    mods::File parsed(const std::string &text)
    {
        std::istringstream in(text);
        return mods::parse(in);
    }

    void label(const char *text)
    {
        if (!*text)
            return ImGui::SetCursorPosX(S(kLabel));
        ImGui::AlignTextToFramePadding();
        ui::text(text, 18, ui::color::inkDim);
        ImGui::SameLine(S(kLabel));
    }

    void note(const char *text, unsigned rgb = ui::color::inkFaint) { ui::textWrapped(text, 16, rgb); }

    // What mods.ini cannot hold does not get in: # and ; start a comment there, and only plain characters work.
    int plainOnly(ImGuiInputTextCallbackData *data)
    {
        const auto *banned = static_cast<const char *>(data->UserData);
        return data->EventChar < 32 || data->EventChar > 126 || std::string_view(banned).find(char(data->EventChar)) != std::string_view::npos;
    }

    void input(const char *title, const char *id, std::string &value, size_t most, bool name = false)
    {
        label(title);
        std::array<char, 128> text{};
        value.copy(text.data(), std::min(value.size(), text.size() - 1));
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText(id, text.data(), std::min(most + 1, text.size()), ImGuiInputTextFlags_CallbackCharFilter, plainOnly,
                             const_cast<char *>(name ? "#;[]," : "#;")))
            value = text.data();
    }

    // A number that stays in its range.
    bool number(const char *id, int &value, int low, int high, float width = 90)
    {
        ImGui::SetNextItemWidth(S(width));
        int typed = value;
        if (!ImGui::InputInt(id, &typed, 0))
            return false;
        value = std::clamp(typed, low, high);
        return true;
    }

    void percent(const char *title, const char *id, int &value, int low)
    {
        label(title);
        number(id, value, low, 1000);
        ImGui::SameLine();
        ui::text("%", 18, ui::color::inkDim);
    }

    void chance(const char *id, double &value)
    {
        ImGui::SetNextItemWidth(S(90));
        float typed = float(value);
        if (ImGui::InputFloat(id, &typed, 0, 0, "%.1f"))
            value = int(std::clamp(typed, 0.0f, 100.0f) * 10.0f + 0.5f) / 10.0;
        ImGui::SameLine();
        ui::text("of 100", 18, ui::color::inkDim);
    }

    bool combo(const char *id, const std::string &shown, float width = -FLT_MIN)
    {
        ImGui::SetNextItemWidth(width);
        if (!ImGui::BeginCombo(id, shown.c_str(), ImGuiComboFlags_HeightLarge))
            return false;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(S(8), S(6)));
        return true;
    }
    void endCombo()
    {
        ImGui::PopStyleVar();
        ImGui::EndCombo();
    }

    // A name nobody has yet: "New item", "New item 2"...
    template <typename List> std::string freeName(const List &list, const std::string &name)
    {
        for (int i = 1;; ++i) {
            const std::string wanted = i == 1 ? name : name + " " + std::to_string(i);
            if (std::none_of(list.begin(), list.end(), [&](const auto &e) { return mods::plain(e.name) == mods::plain(wanted); }))
                return wanted;
        }
    }
}

void ModsEditor::open(const std::string &userFolder)
{
    const Tab was = tab;
    *this = {};
    tab = was;
    shown = true;
    folder_ = plat::path(userFolder);
    file_ = parsed(contents(folder_ / "mods.ini"));
    left_ = std::move(file_.errors);
    file_.errors.clear();
    saved_ = mods::write(file_);

    std::istringstream names(contents(folder_ / "mods-items.txt"));
    std::vector<std::string> *list = nullptr;
    for (std::string line; std::getline(names, line);) {
        line = mods::trim(line);
        if (line.rfind("---", 0) == 0) {
            list = line.find("Weapons") != std::string::npos   ? &bases_[0]
                   : line.find("Armor") != std::string::npos   ? &bases_[1]
                   : line.find("Potions") != std::string::npos ? &bases_[2]
                                                               : nullptr;
            for (size_t c = 0; c < mods::kClasses.size() && !list; ++c)
                if (line.find(mods::kClasses[c]) != std::string::npos)
                    list = &places_[c];
        } else if (list && !line.empty())
            list->push_back(line);
    }
}

std::string ModsEditor::problem() const
{
    const std::string text = mods::write(file_);
    const std::vector<std::string> errors = parsed(text).errors;
    if (errors.empty())
        return "";
    // "line 12: what": the section that line is in says more to someone who does not see the file.
    const std::string &error = errors.front();
    const size_t colon = error.find(": ");
    const int at = std::atoi(error.c_str() + 5);
    std::istringstream lines(text);
    std::string section, line;
    for (int i = 0; i < at && std::getline(lines, line); ++i)
        if (!line.empty() && line.front() == '[')
            section = line.substr(1, line.size() - 2);
    const size_t space = section.find(' ');
    if (space != std::string::npos && mods::plain(section.substr(space)).empty())
        return "Every " + section.substr(0, space) + " needs a name.";
    return (space == std::string::npos ? "" : section.substr(space + 1) + ": ") + error.substr(colon + 2) + ".";
}

bool ModsEditor::save()
{
    const fs::path path = folder_ / "mods.ini", fresh = folder_ / "mods.ini.new";
    const std::string text = mods::write(file_), was = contents(path);
    std::error_code error;
    failed_ = true;
    fs::create_directories(folder_, error);
    // A file written by hand has notes or lines this page would lose: that one stays, under another name.
    std::string kept;
    if (!was.empty() && was != mods::kTemplate && mods::write(parsed(was)) != was) {
        fs::path old = folder_ / "mods-old.ini";
        for (int i = 2; fs::exists(old, error); ++i)
            old = folder_ / ("mods-old-" + std::to_string(i) + ".ini");
        if (!fs::copy_file(path, old, error)) {
            message_ = "Not saved: your old mods.ini could not be copied.";
            return false;
        }
        kept = " Your old file is kept as " + plat::str(old.filename()) + ".";
    }
    {
        std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        if (!out) {
            message_ = "Not saved: the file could not be written.";
            return false;
        }
    }
    fs::rename(fresh, path, error);
    if (error) {
        message_ = "Not saved: mods.ini could not be replaced.";
        return false;
    }
    failed_ = false;
    saved_ = text;
    left_.clear();
    message_ = "Saved. The game reads it at its next start." + kept;
    return true;
}

void ModsEditor::leave(bool andQuit)
{
    quitAfter_ = andQuit;
    if (changed())
        ask_ = true;
    else {
        shown = false;
        quit = andQuit;
    }
}

void ModsEditor::add()
{
    int &at = selected_[size_t(tab)];
    if (tab == Tab::Items) {
        mods::Item item;
        item.name = freeName(file_.items, "New item");
        item.base = "longsword";
        item.attributes = {"firedamage5-10"};
        file_.items.push_back(item);
        at = int(file_.items.size()) - 1;
    } else if (tab == Tab::Abilities) {
        mods::Ability ability;
        ability.name = freeName(file_.abilities, "New ability");
        ability.base = mods::skillNumber("Shock of Frost");
        file_.abilities.push_back(ability);
        at = int(file_.abilities.size()) - 1;
    } else {
        mods::Class c;
        c.name = freeName(file_.classes, "New class");
        c.base = 0;
        file_.classes.push_back(c);
        at = int(file_.classes.size()) - 1;
    }
}

void ModsEditor::remove(size_t index)
{
    if (tab == Tab::Items)
        file_.items.erase(file_.items.begin() + long(index));
    else if (tab == Tab::Classes)
        file_.classes.erase(file_.classes.begin() + long(index));
    else {
        file_.abilities.erase(file_.abilities.begin() + long(index));
        for (mods::Class &c : file_.classes)
            for (int32_t &ability : c.abilities) // -2 - i is ability i of the file
                if (const int32_t own = -2 - ability; own == int32_t(index))
                    ability = -1;
                else if (own > int32_t(index))
                    ++ability;
    }
}

void ModsEditor::pickBase(std::string &base)
{
    if (!combo("##base", base.empty() ? "Choose an item of the game" : base))
        return;
    if (ImGui::IsWindowAppearing()) {
        filter_.clear();
        ImGui::SetKeyboardFocusHere();
    }
    std::array<char, 40> text{};
    filter_.copy(text.data(), text.size() - 1);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputTextWithHint("##filter", "Type to search", text.data(), text.size()))
        filter_ = text.data();
    const std::string wanted = mods::plain(filter_);
    constexpr std::array<const char *, 3> kGroups = {"Weapons", "Armor and shields", "Potions, jewelry and the rest"};
    bool found = false;
    for (size_t group = 0; group < bases_.size(); ++group) {
        bool headed = false;
        for (const std::string &name : bases_[group]) {
            if (!wanted.empty() && name.find(wanted) == std::string::npos)
                continue;
            if (!headed)
                ui::text(kGroups[group], 16, ui::color::gold);
            headed = found = true;
            ImGui::PushID(int(group));
            if (ImGui::Selectable(name.c_str(), name == base)) {
                base = name;
            }
            ImGui::PopID();
        }
    }
    if (!found)
        note("Nothing in the game has that name.");
    endCombo();
}

// An attribute as its kind and its numbers: "firedamage5-10" is "firedamaged-d", 5 and 10.
void ModsEditor::drawAttribute(std::string &attribute)
{
    std::string form;
    std::vector<int> numbers;
    for (size_t i = 0; i < attribute.size();) {
        if (!std::isdigit(uint8_t(attribute[i]))) {
            form += attribute[i++];
            continue;
        }
        int value = 0;
        for (; i < attribute.size() && std::isdigit(uint8_t(attribute[i])); ++i)
            value = value * 10 + (attribute[i] - '0');
        numbers.push_back(value);
        form += 'd';
    }
    auto kind = std::find_if(mods::kForms.begin(), mods::kForms.end(), [&](const mods::Form &f) { return f.word == form; });
    if (kind == mods::kForms.end())
        kind = mods::kForms.begin();
    bool edited = false;
    if (combo("##kind", std::string(kind->title), S(214))) {
        for (auto f = mods::kForms.begin(); f != mods::kForms.end(); ++f)
            if (ImGui::Selectable(std::string(f->title).c_str(), f == kind)) {
                kind = f;
                edited = true;
            }
        endCombo();
    }
    // The word's own letters end where its numbers start: a d before - or , or the end stands for one.
    const auto isNumber = [&](size_t i) {
        const std::string_view word = kind->word;
        return word[i] == 'd' && (i + 1 == word.size() || word[i + 1] == '-' || word[i + 1] == ',');
    };
    size_t count = 0;
    for (size_t i = 0; i < kind->word.size(); ++i)
        count += isNumber(i);
    while (numbers.size() < count)
        numbers.push_back(numbers.empty() ? 5 : numbers.back());
    numbers.resize(count);
    const int most = kind->word == "attackspeedd" ? 4 : kind->word == "requiredclassd" ? 5 : 999;
    for (size_t i = 0; i < count; ++i) {
        ImGui::SameLine(0, S(8));
        ImGui::PushID(int(i));
        edited |= number("##n", numbers[i], kind->word == "attackspeedd" ? 1 : 0, most, 58);
        ImGui::PopID();
    }
    if (!edited)
        return;
    attribute.clear();
    size_t next = 0;
    for (size_t i = 0; i < kind->word.size(); ++i)
        attribute += isNumber(i) ? std::to_string(std::min(numbers[next++], most)) : std::string(1, kind->word[i]);
}

bool ModsEditor::drawItem(mods::Item &item)
{
    input("Name", "##name", item.name, mods::kMaxItemName, true);
    label("Looks like");
    if (!bases_[0].empty())
        pickBase(item.base);
    else {
        std::array<char, 64> text{};
        item.base.copy(text.data(), text.size() - 1);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText("##base", text.data(), text.size()))
            item.base = mods::plain(text.data());
        note("Start the game once: after that you can choose from all its items here.", ui::color::wip);
    }
    const bool known = bases_[0].empty() || std::any_of(bases_.begin(), bases_.end(), [&](const std::vector<std::string> &names) {
        return std::find(names.begin(), names.end(), item.base) != names.end();
    });
    if (!known)
        note("The game has no item with this name: choose one from the list.", ui::color::danger);
    label("Rarity");
    ImGui::PushStyleColor(ImGuiCol_Text, ui::vec(kRarityColors[size_t(item.rarity)]));
    const auto title = [](std::string_view name) { return std::string(1, char(std::toupper(name[0]))) + std::string(name.substr(1)); };
    if (combo("##rarity", title(mods::kRarities[size_t(item.rarity)]), S(200))) {
        for (size_t i = 0; i < mods::kRarities.size(); ++i) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::vec(kRarityColors[i]));
            if (ImGui::Selectable(title(mods::kRarities[i]).c_str(), i == size_t(item.rarity)))
                item.rarity = mods::Rarity(i);
            ImGui::PopStyleColor();
        }
        endCombo();
    }
    ImGui::PopStyleColor();
    label("Found at level");
    if (number("##low", item.low, 1, 99, 72))
        item.high = std::max(item.high, item.low);
    ImGui::SameLine();
    ui::text("to", 18, ui::color::inkDim);
    ImGui::SameLine();
    number("##high", item.high, 1, 99, 72);
    if (ImGui::IsItemDeactivatedAfterEdit())
        item.high = std::max(item.high, item.low);
    label("Chance");
    chance("##chance", item.chance);
    ImGui::SameLine();
    ui::text("finds become this item", 18, ui::color::inkDim);
    for (size_t i = 0; i < item.attributes.size(); ++i) {
        label(i ? "" : "Attributes");
        ImGui::PushID(int(i));
        drawAttribute(item.attributes[i]);
        bool gone = false;
        if (item.attributes.size() > 1) {
            ImGui::SameLine(0, S(8));
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(7));
            gone = ui::button("Remove", ImVec2(0, 0), ui::Kind::Quiet, true, 17);
        }
        ImGui::PopID();
        if (gone)
            item.attributes.erase(item.attributes.begin() + long(i--));
    }
    if (item.attributes.size() < mods::kMaxAttributes) {
        label("");
        if (ui::button("+ Add an attribute", ImVec2(0, 0), ui::Kind::Quiet, true, 17))
            item.attributes.push_back("strengthbonus5");
    }
    return ui::button("Delete this item", ImVec2(0, 0), ui::Kind::Danger, true, 17);
}

bool ModsEditor::drawAbility(mods::Ability &ability, size_t index)
{
    input("Name", "##name", ability.name, mods::kMaxName, true);
    label("Copy of");
    if (combo("##base", ability.base ? std::string(mods::kSkills[size_t(ability.base)].name) : "Choose an ability of the game")) {
        std::vector<size_t> order;
        for (size_t i = 1; i < mods::kSkills.size(); ++i)
            if (mods::kSkills[i].copy)
                order.push_back(i);
        std::sort(order.begin(), order.end(), [](size_t a, size_t b) { return mods::kSkills[a].name < mods::kSkills[b].name; });
        for (const size_t i : order)
            if (ImGui::Selectable(std::string(mods::kSkills[i].name).c_str(), int32_t(i) == ability.base))
                ability.base = int32_t(i);
        endCombo();
    }
    input("Description", "##text", ability.description, mods::kMaxText);
    percent("Power", "##power", ability.damage, 1);
    percent("Mana cost", "##cost", ability.cost, 0);
    percent("Cooldown", "##cooldown", ability.cooldown, 10);
    note("100 % is as strong, costly and slow as the original. Give the ability to a class to use it.");
    if (index + 1 < file_.abilities.size())
        note("Saved characters know an ability by its place in this list: after deleting this one they have the next one instead.",
             ui::color::wip);
    return ui::button("Delete this ability", ImVec2(0, 0), ui::Kind::Danger, true, 17);
}

bool ModsEditor::drawClass(mods::Class &c)
{
    input("Name", "##name", c.name, mods::kMaxClassName, true);
    label("Based on");
    if (combo("##base", c.base < 0 ? "Choose a class of the game" : std::string(mods::kClasses[size_t(c.base)]), S(260))) {
        for (size_t i = 0; i < mods::kClasses.size(); ++i)
            if (ImGui::Selectable(std::string(mods::kClasses[i]).c_str(), int32_t(i) == c.base))
                c.base = int32_t(i);
        endCombo();
    }
    input("Description", "##text", c.description, mods::kMaxLine);
    input("Strengths", "##strengths", c.strengths, mods::kMaxLine);
    input("Weaknesses", "##weaknesses", c.weaknesses, mods::kMaxLine);
    constexpr std::array<const char *, 4> kTitles = {"Strength", "Intelligence", "Dexterity", "Stamina"};
    for (size_t i = 0; i < c.stats.size(); ++i) {
        if (i % 2)
            ImGui::SameLine(S(kLabel + 110)), ImGui::AlignTextToFramePadding(), ui::text(kTitles[i], 18, ui::color::inkDim), ImGui::SameLine(S(kLabel + 210));
        else
            label(kTitles[i]);
        ImGui::PushID(int(i));
        number("##stat", c.stats[i], -10, 20, 72);
        ImGui::PopID();
    }
    note("Added to the starting values, from -10 to 20.");

    ui::text("Ability tree, by the level each place needs", 18, ui::color::goldHi);
    const std::vector<std::string> *places = c.base >= 0 ? &places_[size_t(c.base)] : nullptr;
    const size_t count = std::max(places && !places->empty() ? places->size() : size_t(14), c.abilities.size());
    std::vector<size_t> order;
    for (size_t i = 1; i < mods::kSkills.size(); ++i)
        if (mods::kSkills[i].tree)
            order.push_back(i);
    std::sort(order.begin(), order.end(), [](size_t a, size_t b) { return mods::kSkills[a].name < mods::kSkills[b].name; });
    for (size_t i = 0; i < count; ++i) {
        const int32_t now = i < c.abilities.size() ? c.abilities[i] : -1;
        const std::string original = places && i < places->size() ? (*places)[i] : "The original";
        label(("Place " + std::to_string(i + 1)).c_str());
        ImGui::PushID(int(i) + 100);
        int32_t wanted = now;
        const std::string shown = now == -1  ? original
                                  : now < -1 ? file_.abilities[size_t(-2 - now)].name + "  (instead of " + original + ")"
                                             : std::string(mods::kSkills[size_t(now)].name) + "  (instead of " + original + ")";
        if (combo("##place", shown)) {
            if (ImGui::Selectable(("Keep: " + original).c_str(), now == -1))
                wanted = -1;
            if (!file_.abilities.empty())
                ui::text("Your own", 16, ui::color::gold);
            for (size_t a = 0; a < file_.abilities.size(); ++a) {
                ImGui::PushID(int(a));
                if (ImGui::Selectable(file_.abilities[a].name.c_str(), now == -2 - int32_t(a)))
                    wanted = -2 - int32_t(a);
                ImGui::PopID();
            }
            ui::text("The game's", 16, ui::color::gold);
            for (const size_t s : order)
                if (ImGui::Selectable(std::string(mods::kSkills[s].name).c_str(), now == int32_t(s)))
                    wanted = int32_t(s);
            endCombo();
        }
        ImGui::PopID();
        if (wanted != now) {
            c.abilities.resize(std::max(c.abilities.size(), i + 1), -1);
            c.abilities[i] = wanted;
            while (!c.abilities.empty() && c.abilities.back() == -1)
                c.abilities.pop_back();
        }
    }
    note("An ability can be in the tree once; a second time, the place keeps its original. A saved character knows its class by "
         "name: after a new name it plays on as the class yours is based on.");
    return ui::button("Delete this class", ImVec2(0, 0), ui::Kind::Danger, true, 17);
}

void ModsEditor::drawLegendary()
{
    ui::text("Legendary weapons and armor", 22, kRarityColors[4]);
    ui::textWrapped("Now and then a weapon or a piece of armor you find is Legendary: an orange beam, an orange name and four "
                    "strong attributes that fit the level you play at.", 18, ui::color::ink);
    label("Chance");
    chance("##chance", file_.legendaryChance);
    ImGui::SameLine();
    ui::text("weapons and armor found; 0 for none", 18, ui::color::inkDim);
    percent("Strength", "##power", file_.legendaryPower, 10);
    note("100 % is about as strong as the game's own best items of that level. Your own items can be Legendary too: choose it "
         "as their rarity.");
}

void ModsEditor::draw(float width, float height)
{
    const ImVec2 start = ImGui::GetCursorScreenPos();
    for (size_t i = 0; i < kTabs.size(); ++i) {
        if (i)
            ImGui::SameLine(0, S(10));
        if (ui::pill(kTabs[i], size_t(tab) == i))
            tab = Tab(i);
    }
    const float bottom = S(72), body = std::max(height - (ImGui::GetCursorScreenPos().y - start.y) - bottom, S(160));

    std::vector<std::string> names;
    size_t most = 0;
    if (tab == Tab::Items) {
        for (const auto &e : file_.items)
            names.push_back(e.name);
        most = mods::kMaxItems;
    } else if (tab == Tab::Abilities) {
        for (const auto &e : file_.abilities)
            names.push_back(e.name);
        most = mods::kMaxAbilities;
    } else if (tab == Tab::Classes) {
        for (const auto &e : file_.classes)
            names.push_back(e.name);
        most = mods::kMaxClasses;
    }
    if (tab != Tab::Legendary) {
        ImGui::BeginChild("##list", ImVec2(S(196), body));
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
        if (ui::button("+ Add", ImVec2(S(184), 0), ui::Kind::Normal, names.size() < most, 18)) {
            add();
            names.push_back("");
        }
        for (size_t i = 0; i < names.size(); ++i) {
            ImGui::PushID(int(i));
            const bool item = tab == Tab::Items && i < file_.items.size();
            ImGui::PushStyleColor(ImGuiCol_Text, ui::vec(item ? kRarityColors[size_t(file_.items[i].rarity)] : ui::color::ink));
            if (ImGui::Selectable(("  " + (names[i].empty() ? "(no name)" : names[i])).c_str(), selected_[size_t(tab)] == int(i), 0, ImVec2(S(184), S(30))))
                selected_[size_t(tab)] = int(i);
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        ImGui::EndChild();
        ImGui::SameLine(0, S(20));
    }
    ImGui::BeginChild("##form", ImVec2(start.x + width - ImGui::GetCursorScreenPos().x, body));
    ImGui::PushTextWrapPos(0);
    for (const std::string &line : left_)
        note(("Your file has something the game cannot use, and saving leaves it out (the old file is kept): " + line).c_str(), ui::color::wip);
    int &at = selected_[size_t(tab)];
    at = std::clamp(at, 0, std::max(int(names.size()) - 1, 0));
    ImGui::PushID(int(tab) * 1000 + at); // another entry: its own fields, not the one being typed in
    bool gone = false;
    if (tab == Tab::Legendary)
        drawLegendary();
    else if (names.empty())
        ui::textWrapped(tab == Tab::Items       ? "Your own items join what monsters and chests drop. Add the first one."
                        : tab == Tab::Abilities ? "Your own abilities are changed copies of the game's, for your own classes. Add the first one."
                                                : "Your own classes are on the list when you make a character. Add the first one.",
                        19, ui::color::ink);
    else if (tab == Tab::Items)
        gone = drawItem(file_.items[size_t(at)]);
    else if (tab == Tab::Abilities)
        gone = drawAbility(file_.abilities[size_t(at)], size_t(at));
    else
        gone = drawClass(file_.classes[size_t(at)]);
    ImGui::PopID();
    if (gone)
        remove(size_t(at));
    ImGui::PopTextWrapPos();
    ImGui::EndChild();

    const std::string wrong = problem();
    const bool change = changed();
    if (ui::button("Save", ImVec2(S(130), S(48)), ui::Kind::Primary, change && wrong.empty()))
        save();
    ImGui::SameLine(0, S(12));
    if (ui::button("Back", ImVec2(S(110), S(48))))
        leave(false);
    ImGui::SameLine(0, S(16));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(12));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + start.x + width - ImGui::GetCursorScreenPos().x);
    if (!wrong.empty())
        note(wrong.c_str(), ui::color::danger);
    else if (!change && !message_.empty())
        note(message_.c_str(), failed_ ? ui::color::danger : ui::color::good);
    else if (failed_)
        note(message_.c_str(), ui::color::danger);
    else
        note(change ? "Not saved yet." : "Everyone in an online game needs the same settings here.");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    if (ask_) {
        ImGui::OpenPopup("##unsaved");
        ask_ = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(28), S(24)));
    const ImVec2 centre = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(centre, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("##unsaved", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
        ui::text("Save your changes?", 26, ui::color::ink);
        const auto done = [&](bool left) {
            ImGui::CloseCurrentPopup();
            if (left) {
                shown = false;
                quit = quitAfter_;
            }
        };
        if (ui::button("Save", ImVec2(S(130), S(48)), ui::Kind::Primary, wrong.empty()))
            done(save());
        ImGui::SameLine(0, S(12));
        if (ui::button("Don't save", ImVec2(0, S(48)), ui::Kind::Danger))
            done(true);
        ImGui::SameLine(0, S(12));
        if (ui::button("Keep editing", ImVec2(0, S(48))) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            done(false);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}
