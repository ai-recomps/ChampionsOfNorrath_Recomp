// CoN Editor (con-editor on Linux): the player's own items, abilities and classes and the Legendary finds, in the
// game's mods.ini. A program of its own beside the launcher, with the launcher's look (ui.cpp, window.cpp).
//
// --shots <dir> [--ui-scale <n>]: a test. Adds one of each, takes a picture of every page and of the
// question on closing there, saves mods.ini in the user folder (set PS2X_USER_DIR) and ends; exit code 1 when it was not saved.

#include "config.h"
#include "mods_editor.h"
#include "platform.h"
#include "ui.h"
#include "window.h"

#include "imgui.h"

#include <algorithm>
#include <cstdlib>
#include <iterator>

using ui::S;

int main(int, char **)
{
    std::string shots;
    float uiScale = 0;
    const std::vector<std::string> args = plat::arguments();
    for (size_t i = 0; i + 1 < args.size(); ++i) {
        if (args[i] == "--shots")
            shots = args[i + 1];
        else if (args[i] == "--ui-scale")
            uiScale = float(std::atof(args[i + 1].c_str()));
    }

    const std::string user = plat::userDirectory();
    LauncherConfig config; // only for its motion setting
    config.load(plat::str(plat::path(user) / "launcher.ini"));
    ModsEditor editor;
    editor.open(user);

    std::string error;
    if (!win::open("CoN Editor", 1120, 760, uiScale, error)) {
        plat::messageBox("CoN Editor", error);
        return 1;
    }
    win::setMinimumSize(int(980 * ui::scale), int(700 * ui::scale));
    ImGui::StyleColorsDark();
    ui::setup();

    constexpr const char *kPages[] = {"items", "abilities", "classes", "legendary", "closing"};
    constexpr int kFrames = 10; // per page of the test: the layout settles in a few
    bool saved = false;
    const double start = plat::now();
    for (int frame = 0; !editor.quit; ++frame) {
        if (win::pollEvents())
            editor.close();
        std::string shot;
        if (!shots.empty()) {
            const int page = frame / kFrames;
            if (page == int(std::size(kPages))) {
                saved = editor.save();
                break;
            }
            const bool first = frame % kFrames == 0;
            if (page < 4)
                editor.tab = ModsEditor::Tab(page);
            if (first && page < 3)
                editor.add();
            else if (first && page == 4)
                editor.close(); // there are changes: it asks, and stays open
            if (frame % kFrames == kFrames - 1)
                shot = plat::str(plat::path(shots) / (std::string(kPages[page]) + ".png"));
        }
        win::beginFrame();
        const double time = plat::now() - start;
        ui::drawBackground(time, config.motion);
        const float width = float(win::width()), height = float(win::height()), margin = S(32), pad = 30;
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(width, height));
        ImGui::Begin("##root", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);
        const float card = std::min(width - 2 * margin, S(1200));
        ImGui::SetCursorScreenPos(ImVec2((width - card) / 2, margin));
        ui::beginCard(card, pad);
        editor.draw(card - 2 * S(pad), height - 2 * margin - 2 * S(pad));
        ui::endCard();
        ImGui::End();
        win::endFrame(shot);
    }
    win::close();
    return shots.empty() || saved ? 0 : 1;
}
