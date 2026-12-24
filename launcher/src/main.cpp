// CoN Launcher: what a player double-clicks. Their disc image is checked, the game is built from it on their PC
// (scripts/con_build.py run by the build kit's Python, in the background), then started. The look is dark fantasy:
// a warm near-black with an ember glow, gold on parchment, Cinzel for the title and headings (ui.cpp), drawn with Dear
// ImGui in an SDL3 window (ImGui's own SDL3 and OpenGL 3 backends; window.h).
//
// The release folder it expects (its own folder, or --release <dir>):
//   CoN Launcher.exe (con-launcher on Linux)
//   source\   the ChampionsOfNorrath_Recomp code (scripts\con_build.py, BozoEngine\...)
//   kit\      the build kit (kit\python\python.exe, the compiler...); on Linux only kit_manifest.json and deps\, the
//             system's python3 and compiler doing the rest
//   build\    con_build's work folder (made here)
//   game\     the game folder the build stages (made here): norrath.exe (con on Linux), the disc's ELF, disc.iso
// The player's settings: launcher.ini in the game's user folder (%APPDATA%\CoN_Recomp, ~/.local/share/con_recomp on
// Linux, or PS2X_USER_DIR), next to the game's video.ini, which the Settings tab writes in the game's format.
//
// --selftest <iso> --shots <dir>: the whole flow without a hand on it, a screenshot of each screen (see selftest()).

#include "build_model.h"
#include "config.h"
#include "mods_editor.h"
#include "platform.h"
#include "ui.h"
#include "update_order.h"

#include "window.h"
#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <vector>

namespace fs = std::filesystem;
using ui::S;

// The release's version and source commit (CMake's LAUNCHER_VERSION / LAUNCHER_COMMIT, from scripts/make_release.py).
// "installed" (the Windows release): read from source\release.ini at start, so the exe is the same file in every release
// until the launcher's own code changes, and an update leaves it alone.
#ifndef CON_VERSION
#define CON_VERSION "dev"
#endif
#ifndef CON_COMMIT
#define CON_COMMIT ""
#endif
static const char *kVersion = CON_VERSION;
static const char *kCommit = CON_COMMIT;
// The update check: the releases of the project's public downloads page on GitHub (a list of releases, no sign-in, each
// with tag_name, prerelease and draft). A pre-release is a test release, offered only to players who opted in.
static const char *kReleasesApi = "https://api.github.com/repos/ai-recomps/ChampionsOfNorrath_Recomp/releases?per_page=30";
static const char *kReleasePagePrefix = "https://github.com/ai-recomps/ChampionsOfNorrath_Recomp/releases/tag/";
// A release's files (the Update button): <prefix><tag>/ChampionsOfNorrath_Recomp-<version>.zip and its .sha256, the address
// made here from the tag like the page's, never one read from the API's response.
static const char *kReleaseDownloadPrefix = "https://github.com/ai-recomps/ChampionsOfNorrath_Recomp/releases/download/";
#ifdef _WIN32
static std::string releaseZipName(const std::string &version) { return "ChampionsOfNorrath_Recomp-" + version + ".zip"; }
static const wchar_t *kGameExeName = L"norrath.exe";
#else
static std::string releaseZipName(const std::string &version) { return "ChampionsOfNorrath_Recomp-" + version + "-linux.tar.gz"; }
static const wchar_t *kGameExeName = L"con";
#endif

static const char *stepTitle(const std::string &id)
{
    if (id == "verify")
        return "Checking the disc";
    if (id == "extract")
        return "Reading the disc's files";
    if (id == "configure")
        return "Configuring the build";
    if (id == "compile")
        return "Compiling (the long part)";
    if (id == "stage")
        return "Assembling the game folder";
    return id.c_str();
}

static std::string fmtDuration(double seconds)
{
    const int s = std::max(0, static_cast<int>(std::lround(seconds)));
    char buf[32];
    if (s >= 3600)
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else
        std::snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
    return buf;
}

static std::string fileName(const std::string &path)
{
    return plat::str(plat::path(path).filename());
}

static bool exists(const std::string &path)
{
    std::error_code ec;
    return fs::exists(plat::path(path), ec);
}

// ---- versions and the update check ----
using update_order::newerVersion;
using update_order::newestRelease;

// Runs in a thread; the UI polls the result. Offline, a proxy refusing, GitHub's rate limit, no release yet (404):
// all "could not tell", said only when the player pressed the button.
struct UpdateCheck
{
    enum class State
    {
        Idle,
        Running,
        Latest,    // this is the newest release
        Available, // a newer one: version, page
        Failed     // could not tell
    };
    std::mutex mutex;
    State state = State::Idle;
    std::string version, page, error, tag;
    bool manual = false; // the button: say the outcome, even "you have the latest"
    std::thread worker;

    void start(const std::string &url, bool byHand, bool withTests)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (state == State::Running)
                return;
            state = State::Running;
            manual = byHand;
        }
        if (worker.joinable())
            worker.join();
        worker = std::thread([this, url, withTests]
                             {
            std::string body, err;
            long status = 0;
            const bool ok = plat::httpGet(url, std::string("CoN-Launcher/") + kVersion, body, status, err);
            const std::string tag = ok && status == 200 ? newestRelease(body, withTests) : std::string();
            // Only a plain tag goes into the page's address (the link is ours, never one read from the response).
            const bool plain = !tag.empty() && tag.size() < 64 &&
                               tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-+") == std::string::npos;
            std::lock_guard<std::mutex> lock(mutex);
            if (!plain)
            {
                state = State::Failed;
                error = !ok ? err : status == 404 || status == 200 ? "no release published yet" : "HTTP " + std::to_string(status);
                return;
            }
            version = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
            this->tag = tag;
            page = kReleasePagePrefix + tag;
            state = newerVersion(tag, kVersion) ? State::Available : State::Latest; });
    }

    State get(std::string *v = nullptr, std::string *p = nullptr, std::string *e = nullptr, bool *byHand = nullptr,
              std::string *t = nullptr)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (t)
            *t = tag;
        if (v)
            *v = version;
        if (p)
            *p = page;
        if (e)
            *e = error;
        if (byHand)
            *byHand = manual;
        return state;
    }

    ~UpdateCheck()
    {
        if (worker.joinable())
            worker.detach(); // a check still waiting on the network does not hold the launcher's exit
    }
};

// name = value lines (source\release.ini from scripts/make_release.py, game\built_from.ini from con_build).
static std::string iniValue(const std::string &file, const char *name)
{
    std::ifstream in(plat::path(file));
    std::string line;
    const std::string key = name;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#')
            continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t'))
            k.pop_back();
        const size_t first = v.find_first_not_of(" \t");
        v = first == std::string::npos ? "" : v.substr(first);
        if (k == key)
            return v;
    }
    return {};
}

// The section of a Keep a Changelog file for a version ("## [0.1.0] - date" up to the next "## "), without its
// heading and link references; "" when the file or the section is missing.
static std::string changelogSection(const std::string &file, std::string version)
{
    if (!version.empty() && (version[0] == 'v' || version[0] == 'V'))
        version.erase(0, 1);
    std::ifstream in(plat::path(file));
    std::string line, out;
    bool inside = false;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.rfind("## ", 0) == 0)
        {
            if (inside)
                break;
            std::string v = line.substr(3);
            v.erase(0, v.find_first_not_of(" ["));
            v = v.substr(0, v.find_first_of("] \t"));
            if (!v.empty() && (v[0] == 'v' || v[0] == 'V'))
                v.erase(0, 1);
            inside = v == version;
            continue;
        }
        if (inside && !(line.size() > 1 && line[0] == '[' && line.find("]: ") != std::string::npos))
            out += line + "\n";
    }
    const size_t first = out.find_first_not_of(" \t\n"), last = out.find_last_not_of(" \t\n");
    return first == std::string::npos ? std::string() : out.substr(first, last - first + 1);
}

// Markdown's emphasis and code marks out of a changelog line (the launcher draws plain text).
static std::string plainMarkdown(std::string s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '`' || (s[i] == '*' && i + 1 < s.size() && s[i + 1] == '*'))
        {
            if (s[i] == '*')
                ++i;
            continue;
        }
        // [text](url) -> text
        if (s[i] == '[')
        {
            const size_t close = s.find("](", i);
            const size_t end = close == std::string::npos ? close : s.find(')', close);
            if (end != std::string::npos)
            {
                out += s.substr(i + 1, close - i - 1);
                i = end;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

// ---- the launcher ----

enum class Phase
{
    Incomplete, // source\ or kit\ missing
    Welcome,    // no disc yet
    Ready,      // a disc: prepare or play
    Building,
    Failed,
};

struct Paths
{
    std::string release, source, kit, python, script, buildOut, buildLogs, game, gameExe, iso;
    std::string releaseIni, builtFrom; // the source's release stamp, and the one of the code the game was built from
    std::string user, launcherIni, videoIni, logs, crashes;
};

struct App
{
    Paths p;
    LauncherConfig cfg;
    VideoConfig video;
    Phase phase = Phase::Welcome;
    std::string missingPart; // Incomplete: what is not there
    bool missingPython = false; // Linux: no python3 on the PATH

    // The disc check (con_build.py --check).
    plat::Process checker;
    bool checking = false;
    std::string checkingPath, discError, discErrorDetail;

    // The build.
    plat::Process builder;
    BuildModel model;
    bool building = false, cancelled = false;
    bool playAfterBuild = false; // Play pressed after an update: the game starts once the rebuild is done
    std::string notice; // a line under the Play card (done, stopped)
    unsigned noticeColor = ui::color::good;

    // The game.
    plat::Process game;
    bool gameRunning = false, hidden = false;
    // Started by RecompLauncher (RECOMPLAUNCHER=1): it installs the updates, so this launcher never does.
    bool managed = false;
    std::set<std::string> crashesBefore;
    std::string crashReport;
    long gameExit = 0;
    bool gameProblem = false;
    std::string launchError;

    // The update check, and the code the game was built from (an update unzipped over the release: Rebuild).
    UpdateCheck updates;
    std::string updateUrl = kReleasesApi;

    // Installing an update (the Update button): the release's zip and .sha256 downloaded into the update folder (a
    // thread), then source/scripts/apply_update.py (the kit's Python) checks and installs them. On Linux the launcher
    // shows its steps and starts its new self. On Windows the launcher closes and the script goes on in a window of its
    // own: a hidden process replacing a running program is what Defender took for malware.
#ifdef _WIN32
    static constexpr bool kUpdateInWindow = true;
#else
    static constexpr bool kUpdateInWindow = false;
#endif
    enum class UpdateStep
    {
        Idle,
        Downloading,
        Installing,
        Restarting,
        Failed
    };
    UpdateStep updateStep = UpdateStep::Idle;
    std::string updateVersion, updateError, updatePhase; // updatePhase: apply_update's step (verify, extract...)
    std::string downloadPrefix = kReleaseDownloadPrefix;
    std::vector<std::string> restartArgs; // this launcher's arguments, given to the new one
    std::atomic<uint64_t> updateDone{0}, updateTotal{0};
    std::atomic<bool> updateCancel{false}, downloadFinished{false};
    std::mutex downloadMutex;
    bool downloadOk = false;
    std::string downloadError;
    std::thread downloader;
    plat::Process installer;

    ~App()
    {
        updateCancel = true; // a download stops at its next block
        if (downloader.joinable())
            downloader.join();
    }
    std::string sourceCommit, sourceVersion, builtCommit;
    bool runCounted = false; // this build run's time is already in cfg.pendingSeconds
    // "What's new": CHANGELOG.md's section for the installed version (the release's top folder, else source\).
    std::string whatsNew, whatsNewVersion;
    bool openWhatsNew = false;

    bool wantQuit = false, quit = false;
    ModsEditor mods; // the "Loot and classes" page
    double time = 0;
    std::string pendingShot; // the selftest's screenshot of this frame

    // -- paths and state

    void init(const std::string &releaseDir)
    {
        const fs::path r = plat::path(releaseDir);
        p.release = plat::str(r);
        p.source = plat::str(r / L"source");
        p.kit = plat::str(r / L"kit");
#ifdef _WIN32
        p.python = plat::str(r / L"kit" / L"python" / L"python.exe");
#else
        p.python = plat::findProgram("python3");
#endif
        p.script = plat::str(r / L"source" / L"scripts" / L"con_build.py");
        p.buildOut = plat::str(r / L"build");
        p.buildLogs = plat::str(r / L"build" / L"logs");
        p.game = plat::str(r / L"game");
        p.gameExe = plat::str(r / L"game" / kGameExeName);
        p.iso = plat::str(r / L"game" / L"disc.iso");
        p.releaseIni = plat::str(r / L"source" / L"release.ini");
        p.builtFrom = plat::str(r / L"game" / L"built_from.ini");
        p.user = plat::userDirectory();
        const fs::path u = plat::path(p.user);
        p.launcherIni = plat::str(u / L"launcher.ini");
        p.videoIni = plat::str(u / L"video.ini");
        p.logs = plat::str(u / L"logs");
        p.crashes = plat::str(u / L"crashes");

        cfg.load(p.launcherIni);
        video.load(p.videoIni);
        if (cfg.disc.empty() && exists(p.iso))
            cfg.disc = p.iso; // launcher.ini is gone, the game's own copy of the disc is not

        if (!exists(p.script))
            missingPart = plat::str(fs::path(L"source") / L"scripts" / L"con_build.py");
#ifdef _WIN32
        else if (!exists(p.python) || !exists(plat::str(r / L"kit" / L"kit_manifest.json")))
#else
        else if (!exists(plat::str(r / L"kit" / L"kit_manifest.json")))
#endif
            missingPart = plat::str(fs::path(L"kit") / L"");
        else if (p.python.empty())
        {
            missingPart = "python3";
            missingPython = true;
        }
        phase = !missingPart.empty() ? Phase::Incomplete : cfg.disc.empty() ? Phase::Welcome : Phase::Ready;
        readStamps();
        cleanUpdateLeftovers();
    }

    // -- updates

    std::string updateDir() const { return plat::str(plat::path(p.release) / L"update"); }

    // An update's leftovers: the files apply_update.py set aside because they were in use (this launcher's old exe,
    // the kit's Python), listed in update/old_files.txt; deleted now, or at a later start if still in use.
    void cleanUpdateLeftovers()
    {
        const fs::path list = plat::path(updateDir()) / L"old_files.txt";
        std::error_code ec;
        if (!fs::exists(list, ec))
            return;
        std::ifstream in(list);
        std::string line, kept;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            // Only what it set aside in this release folder.
            if (line.rfind(p.release, 0) != 0 || line.find(".con-old") == std::string::npos)
                continue;
            const fs::path file = plat::path(line);
            if (!fs::remove(file, ec) && fs::exists(file, ec))
                kept += line + "\n";
        }
        in.close();
        if (kept.empty())
        {
            fs::remove(list, ec);
            fs::remove(plat::path(updateDir()), ec); // only when empty (a stopped download's files stay)
        }
        else if (std::ofstream out{list, std::ios::trunc})
            out << kept;
    }

    bool updating() const
    {
        return updateStep == UpdateStep::Downloading || updateStep == UpdateStep::Installing || updateStep == UpdateStep::Restarting;
    }

    void startUpdate(const std::string &tag, const std::string &version)
    {
        if (managed || updating() || building || gameRunning || checking || tag.empty() || version.empty())
            return;
        std::error_code ec;
        fs::create_directories(plat::path(updateDir()), ec);
        updateVersion = version;
        updateError.clear();
        updatePhase.clear();
        updateCancel = false;
        downloadFinished = false;
        updateDone = 0;
        updateTotal = 0;
        updateStep = UpdateStep::Downloading;
        if (downloader.joinable())
            downloader.join();
        const std::string name = releaseZipName(version);
        const std::string url = downloadPrefix + tag + "/" + name;
        const std::string zip = plat::str(plat::path(updateDir()) / plat::path(name));
        downloader = std::thread([this, url, zip]
                                 {
            const std::string agent = std::string("CoN-Launcher/") + kVersion;
            std::atomic<uint64_t> shaDone{0}, shaTotal{0};
            std::string error;
            const bool ok = plat::httpDownload(url + ".sha256", agent, zip + ".sha256", shaDone, shaTotal, updateCancel, error, 4096) &&
                            plat::httpDownload(url, agent, zip, updateDone, updateTotal, updateCancel, error);
            {
                std::lock_guard<std::mutex> lock(downloadMutex);
                downloadOk = ok;
                downloadError = error;
            }
            downloadFinished = true; });
    }

    void cancelUpdate()
    {
        if (updateStep == UpdateStep::Downloading)
            updateCancel = true;
    }

    void pollUpdate()
    {
        if (updateStep == UpdateStep::Downloading && downloadFinished)
        {
            downloader.join();
            bool ok;
            std::string error;
            {
                std::lock_guard<std::mutex> lock(downloadMutex);
                ok = downloadOk;
                error = downloadError;
            }
            if (!ok)
            {
                updateStep = updateCancel ? UpdateStep::Idle : UpdateStep::Failed;
                updateError = std::string("The download failed: ") + error + ".";
                return;
            }
            const std::string zip = plat::str(plat::path(updateDir()) / plat::path(releaseZipName(updateVersion)));
            std::vector<std::string> args = {"-I", "-X", "utf8", plat::str(plat::path(p.source) / L"scripts" / L"apply_update.py"),
                                             "--zip", zip, "--sha256", zip + ".sha256", "--version", updateVersion,
                                             "--install", p.release};
            if (kUpdateInWindow)
            {
                args.insert(args.end(), {"--restart", plat::exePath()});
                args.insert(args.end(), restartArgs.begin(), restartArgs.end());
            }
            updateDone = 0;
            updateTotal = 0;
            std::string startError;
            if (!installer.start(p.python, args, p.release, !kUpdateInWindow, startError))
            {
                updateStep = UpdateStep::Failed;
                updateError = std::string("The update could not start: ") + startError;
                return;
            }
            updateStep = kUpdateInWindow ? UpdateStep::Restarting : UpdateStep::Installing;
            quit = kUpdateInWindow;
            return;
        }
        if (updateStep != UpdateStep::Installing)
            return;
        auto feed = [&](const std::string &line)
        {
            unsigned long long a = 0, b = 0;
            if (line.rfind("step ", 0) == 0)
            {
                updatePhase = line.substr(5);
                updateDone = 0;
                updateTotal = 0;
            }
            else if (line.rfind("progress ", 0) == 0 && std::sscanf(line.c_str() + 9, "%llu %llu", &a, &b) == 2)
            {
                updateDone = a;
                updateTotal = b;
            }
            else if (line.rfind("error ", 0) == 0)
                updateError = line.substr(6);
            else if (line.rfind("done ", 0) == 0)
                updatePhase = "done";
        };
        for (const std::string &line : installer.takeLines())
            feed(line);
        if (installer.running())
            return;
        installer.drain(2000);
        for (const std::string &line : installer.takeLines())
            feed(line);
        if (installer.exitCode() != 0 || updatePhase != "done")
        {
            updateStep = UpdateStep::Failed;
            if (updateError.empty())
                updateError = std::string("The update stopped (exit code ") +
                              std::to_string(installer.exitCode()) + ").";
            return;
        }
        // Installed: the new launcher (now at this exe's path) takes over, and offers Rebuild.
        plat::Process next;
        std::string startError;
        if (next.start(plat::exePath(), restartArgs, p.release, false, startError))
        {
            updateStep = UpdateStep::Restarting;
            quit = true;
            return;
        }
        updateStep = UpdateStep::Failed;
        updateError = std::string("Version ") + updateVersion +
                      " is installed: start the launcher again. " + startError;
    }

    // The source's commit (source\release.ini, else the launcher's own) and the one the game was built from.
    void readStamps()
    {
        sourceCommit = iniValue(p.releaseIni, "commit");
        sourceVersion = iniValue(p.releaseIni, "version");
        if (sourceCommit.empty())
            sourceCommit = kCommit;
        builtCommit = iniValue(p.builtFrom, "commit");
        whatsNewVersion = sourceVersion.empty() ? std::string(kVersion) : sourceVersion;
        const fs::path r = plat::path(p.release);
        whatsNew = changelogSection(plat::str(r / L"CHANGELOG.md"), whatsNewVersion);
        if (whatsNew.empty())
            whatsNew = changelogSection(plat::str(r / L"source" / L"CHANGELOG.md"), whatsNewVersion);
    }

    // The code changed since the game was built (a new release unzipped over this one): offer Rebuild. A game built
    // before the stamp existed counts as changed when the source has one.
    bool codeChanged() const { return built() && !sourceCommit.empty() && builtCommit != sourceCommit; }

    // A released launcher builds only the source of its own release. Its exe put into an older release folder (or an
    // update that stopped after moving the launcher) leaves another version in the source folder; building that would
    // make the old game again. --self-check checks the same stamps.
    bool sourceMismatch() const { return std::strcmp(kVersion, "dev") != 0 && sourceVersion != kVersion; }

    std::string elf() const { return plat::str(plat::path(p.game) / L"SLUS_205.65"); }
    bool built() const { return exists(p.gameExe) && exists(elf()) && exists(p.iso); }
    // The game keeps a copy of the disc: con_build uses that one when the player's image was moved or deleted.
    bool haveDisc() const { return exists(cfg.disc) || exists(p.iso); }
    void saveConfig() { cfg.save(p.launcherIni); }

    std::vector<std::string> pythonArgs() const { return {"-I", "-X", "utf8", p.script}; }

    // -- the disc

    void pickDisc()
    {
        const std::string file = plat::pickDiscImage(win::nativeHandle(), "Select your Champions of Norrath disc image",
                                                     "Disc images", "All files");
        if (!file.empty())
            checkDisc(file);
    }

    void checkDisc(const std::string &file)
    {
        if (checking)
            return;
        std::vector<std::string> args = pythonArgs();
        args.insert(args.end(), {"--check", "--disc", file});
        std::string error;
        discError.clear();
        discErrorDetail.clear();
        if (!checker.start(p.python, args, p.source, true, error))
        {
            discError = "The disc could not be checked.";
            discErrorDetail = error;
            return;
        }
        checking = true;
        checkingPath = file;
    }

    void pollCheck()
    {
        if (!checking || checker.running())
            return;
        checker.drain(1000);
        std::string ok, err;
        for (const std::string &line : checker.takeLines())
        {
            if (line.rfind("OK", 0) == 0)
                ok = line;
            else if (line.rfind("ERROR verify ", 0) == 0)
                err = line.substr(13);
            else if (err.empty() && !line.empty() && line.rfind("INFO", 0) != 0)
                err = line;
        }
        checking = false;
        if (!ok.empty() && checker.exitCode() == 0)
        {
            cfg.disc = checkingPath; // a new disc: con_build's verify key changes, the rest follows
            saveConfig();
            phase = Phase::Ready;
            notice.clear();
            return;
        }
        // In plain words, with con_build's own message under it.
        discErrorDetail = err;
        if (err.find("boots") != std::string::npos)
            discError = "This disc image is another game, or another release. Only the USA disc (SLUS-20565) is "
                          "supported.";
        else if (err.find("SHA-1") != std::string::npos)
            discError = "This copy differs from the original disc: modified or damaged. Make a fresh copy of your disc.";
        else if (err.find("does not exist") != std::string::npos)
            discError = "This file is no longer there.";
        else if (err.find("incomplete") != std::string::npos || err.find("truncated") != std::string::npos)
            discError = "This copy of the disc is not complete: a part of the game is missing. Make a new copy of the whole disc "
                        "(both layers, about 8.3 GB).";
        else
            discError = "This file is not a PS2 disc image.";
    }

    // -- the build

    void startBuild()
    {
        if (building || cfg.disc.empty() || sourceMismatch())
            return;
        std::vector<std::string> args = pythonArgs();
        args.insert(args.end(), {"--disc", cfg.disc, "--out", p.buildOut, "--game", p.game});
        model.reset(plat::now());
        std::string error;
        cancelled = false;
        runCounted = false;
        if (!cfg.buildPending)
            cfg.pendingSeconds = 0; // a new build, not a resumed one
        notice.clear();
        if (!builder.start(p.python, args, p.source, true, error))
        {
            model.errorStep = "verify";
            model.errorMessage = "The build could not start: " + error;
            phase = Phase::Failed;
            return;
        }
        building = true;
        cfg.buildPending = true;
        saveConfig();
        phase = Phase::Building;
    }

    void cancelBuild()
    {
        if (!building)
            return;
        cancelled = true;
        builder.kill();
        countRun(plat::now()); // quitting during a build: pollBuild will not see the end
    }

    // This run's time into the unfinished build's total, once.
    void countRun(double now)
    {
        if (runCounted)
            return;
        runCounted = true;
        cfg.pendingSeconds += now - model.startedAt;
        saveConfig();
    }

    void pollBuild()
    {
        if (!building)
            return;
        const double t = plat::now();
        for (const std::string &line : builder.takeLines())
            model.feed(line, t);
        if (builder.running())
            return;
        builder.drain(2000);
        for (const std::string &line : builder.takeLines())
            model.feed(line, t);
        building = false;
        const long code = builder.exitCode();
        countRun(t);
        if (model.finished && code == 0)
        {
            // Every run of this build, a stop and a resume included.
            cfg.built = true;
            cfg.buildPending = false;
            cfg.lastBuildSeconds = cfg.pendingSeconds;
            cfg.pendingSeconds = 0;
            saveConfig();
            readStamps();
            phase = Phase::Ready;
            notice = std::string("The game is ready. Prepared in ") + fmtDuration(cfg.lastBuildSeconds) + ".";
            noticeColor = ui::color::good;
            if (playAfterBuild && !codeChanged())
                play();
            playAfterBuild = false;
        }
        else if (cancelled)
        {
            playAfterBuild = false;
            phase = Phase::Ready;
            notice = "Stopped. Preparing continues from there next time.";
            noticeColor = ui::color::wip;
        }
        else
        {
            if (model.errorMessage.empty())
            {
                model.errorStep = model.current() >= 0 ? model.steps[model.current()].id : "";
                model.errorMessage = std::string("The build stopped unexpectedly (exit code ") +
                                     std::to_string(code) + ").";
            }
            playAfterBuild = false;
            phase = Phase::Failed;
        }
    }

    std::string stepLog() const
    {
        const std::string step = model.errorStep.empty() ? "verify" : model.errorStep;
        return plat::str(plat::path(p.buildLogs) / plat::path(step + ".log"));
    }

    std::string details() const
    {
        std::string out = std::string("CoN Launcher ") + kVersion + (*kCommit ? std::string(" (") + kCommit + ")" : "") + "\n";
        out += "Source: " + sourceVersion + " " + sourceCommit + ", game built from: " + builtCommit + "\n";
        out += "Step: " + model.errorStep + "\nMessage: " + model.errorMessage + "\n";
        out += "Disc: " + cfg.disc + "\nRelease folder: " + p.release + "\n\n--- con_build output ---\n";
        const size_t from = model.details.size() > 60 ? model.details.size() - 60 : 0;
        for (size_t i = from; i < model.details.size(); ++i)
            out += model.details[i] + "\n";
        std::ifstream log(plat::path(stepLog()));
        if (log)
        {
            std::vector<std::string> lines;
            std::string line;
            while (std::getline(log, line))
                lines.push_back(line);
            out += "\n--- " + fileName(stepLog()) + " (last lines) ---\n";
            for (size_t i = lines.size() > 60 ? lines.size() - 60 : 0; i < lines.size(); ++i)
                out += lines[i] + "\n";
        }
        return out;
    }

    // -- the game

    // The Play button. After an update the game folder still holds the old version's game: it is built again first
    // (only what changed), then started. Playing the old build would keep the bugs the update fixed. When that build
    // stopped or failed, Play starts the game there is.
    void playOrRebuild()
    {
        if (gameRunning || building || !built() || sourceMismatch())
            return;
        if (!codeChanged() || cfg.buildPending)
        {
            play();
            return;
        }
        startBuild();
        playAfterBuild = building;
    }

    void play()
    {
        if (gameRunning || building || !built())
            return;
        crashesBefore.clear();
        for (const auto &f : plat::listFiles(p.crashes, ".txt"))
            crashesBefore.insert(f.first);
        crashReport.clear();
        gameProblem = false;
        launchError.clear();
        notice.clear();
        std::string error;
        if (!startGame(error))
        {
            launchError = error;
            return;
        }
        gameRunning = true;
        win::hide();
        hidden = true;
    }

    // The game on BozoEngine: its ELF and the disc image it reads its data from, beside it.
    bool startGame(std::string &error)
    {
        return game.start(p.gameExe, {"--elf", elf(), "--iso", p.iso}, p.game, false, error);
    }

    void pollGame()
    {
        if (!gameRunning || game.running())
            return;
        gameRunning = false;
        gameExit = game.exitCode();
        uint64_t newest = 0;
        for (const auto &f : plat::listFiles(p.crashes, ".txt"))
            if (!crashesBefore.count(f.first) && f.second >= newest)
            {
                newest = f.second;
                crashReport = f.first;
            }
        gameProblem = crashReport.empty() && gameExit != 0;
        win::show();
        hidden = false;
    }
};

// ---- drawing ----

static void heading(const char *s, unsigned rgb = ui::color::ink)
{
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ui::glowText(pos, s, 30, rgb, 0.5f, true, 0.3f, ui::fonts.display);
    ImGui::Dummy(ui::measure(s, 30, 0.5f, ui::fonts.display));
}

static void gap(float px) { ImGui::Dummy(ImVec2(1, S(px))); }

static void drawTitle(float x, float y)
{
    ui::glowText(ImVec2(x, y), "Champions of Norrath", 52, ui::color::ink, 1.5f, true, 0.7f, ui::fonts.display);
    const float h = ui::measure("Champions of Norrath", 52, 1.5f, ui::fonts.display).y;
    ui::glowText(ImVec2(x + S(2), y + h + S(2)), "PC port, your own disc required",
                 19, ui::color::inkDim, 1.2f, false, 0);
}

static void noteBox(const char *title, const std::string &detail, unsigned rgb, float width)
{
    // Measured first, then drawn: it sits inside a card, whose draw list is already split in channels.
    const float padX = S(18), padY = S(12), wrap = width - 2 * padX;
    const ImVec2 titleSz = ui::fonts.text->CalcTextSizeA(S(19), FLT_MAX, wrap, title);
    const ImVec2 detailSz = detail.empty() ? ImVec2(0, 0) : ui::fonts.mono->CalcTextSizeA(S(15), FLT_MAX, wrap, detail.c_str());
    const float h = padY * 2 + titleSz.y + (detail.empty() ? 0 : S(6) + detailSz.y);
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + h);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, b, ui::rgba(rgb, 0.08f), S(8));
    dl->AddRect(a, b, ui::rgba(rgb, 0.45f), S(8), 0, S(1));
    dl->AddRectFilled(a, ImVec2(a.x + S(4), b.y), ui::rgba(rgb, 0.9f), S(8), ImDrawFlags_RoundCornersLeft);
    dl->AddText(ui::fonts.text, S(19), ImVec2(a.x + padX, a.y + padY), ui::rgba(rgb), title, nullptr, wrap);
    if (!detail.empty())
        dl->AddText(ui::fonts.mono, S(15), ImVec2(a.x + padX, a.y + padY + titleSz.y + S(6)), ui::rgba(ui::color::inkDim),
                    detail.c_str(), nullptr, wrap);
    ImGui::Dummy(ImVec2(width, h));
}

static void drawWelcome(App &app, float inner)
{
    heading("Welcome");
    gap(4);
    ui::textWrapped("This launcher turns your own copy of Champions of Norrath into a PC game. Nothing from the "
                      "game comes with it: the game is built here, on your PC, from your disc.",
                    19, ui::color::ink, 0.92f);
    gap(2);
    ui::textWrapped("You need a disc image of the USA release (SLUS-20565): a .iso of the whole dual-layer DVD, "
                      "both layers. Discs of the other regions are not supported.",
                    19, ui::color::inkDim);
    gap(10);
    if (app.checking)
    {
        const ImVec2 c = ImGui::GetCursorScreenPos();
        ui::spinner(ImVec2(c.x + S(14), c.y + S(14)), 11, app.time);
        ImGui::SetCursorScreenPos(ImVec2(c.x + S(40), c.y + S(2)));
        ui::text("Checking the disc\xE2\x80\xA6", 20, ui::color::ink);
        ui::text(fileName(app.checkingPath).c_str(), 16, ui::color::inkFaint);
    }
    else
    {
        if (ui::button("Select your disc image\xE2\x80\xA6", ImVec2(0, S(56)),
                       ui::Kind::Primary, true, 21))
            app.pickDisc();
        ImGui::SetItemDefaultFocus();
    }
    if (!app.discError.empty())
    {
        gap(6);
        noteBox(app.discError.c_str(), app.discErrorDetail, ui::color::danger, inner);
    }
}

static void drawBuilding(App &app, float inner)
{
    const BuildModel &m = app.model;
    heading("Preparing the game");
    ui::textWrapped("This happens once. You can keep using your PC meanwhile.",
                    18, ui::color::inkDim);
    gap(8);
    const float fraction = static_cast<float>(m.fraction());
    const float barW = inner - S(90);
    ui::progressBar(fraction, ImVec2(barW, S(18)), app.time);
    ImGui::SameLine(0, S(16));
    char pct[16];
    std::snprintf(pct, sizeof(pct), "%d %%", static_cast<int>(fraction * 100));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - S(6));
    ui::text(pct, 22, ui::color::ink);
    const double now = plat::now();
    std::string times = std::string("Elapsed ") + fmtDuration(now - m.startedAt);
    const double left = m.secondsLeft(now);
    if (left >= 0)
    {
        // Ninja's count runs ahead of the time (the small files compile first): a margin.
        const int minutes = static_cast<int>(std::ceil(left * 1.3 / 60.0));
        char buf[96];
        if (minutes <= 1)
            std::snprintf(buf, sizeof(buf), "%s", "about a minute left");
        else
            std::snprintf(buf, sizeof(buf), "about %d min left", minutes);
        times += std::string("  \xC2\xB7  ") + buf;
    }
    ui::text(times.c_str(), 17, ui::color::inkDim);
    gap(8);

    // The steps, in two columns.
    const float colW = (inner - S(20)) / 2;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float rowH = S(34);
    const int perCol = 4;
    for (size_t i = 0; i < m.steps.size(); ++i)
    {
        const BuildStep &s = m.steps[i];
        const float x = origin.x + (i < perCol ? 0 : colW + S(20));
        const float y = origin.y + rowH * (i % perCol);
        const int state = static_cast<int>(s.state);
        ui::statusDot(ImVec2(x + S(10), y + rowH / 2), state, app.time);
        const bool running = s.state == BuildStep::State::Running;
        const unsigned c = running ? ui::color::ink : s.state == BuildStep::State::Pending ? ui::color::inkFaint
                                                       : s.state == BuildStep::State::Failed ? ui::color::danger
                                                                                             : ui::color::inkDim;
        ImDrawList *dl = ImGui::GetWindowDrawList();
        dl->AddText(ui::fonts.text, S(18), ImVec2(x + S(30), y + (rowH - S(18)) / 2 - S(2)), ui::rgba(c), stepTitle(s.id));
        char right[32] = "";
        if (running && s.percent > 0)
            std::snprintf(right, sizeof(right), "%d %%", s.percent);
        else if (s.state == BuildStep::State::Done && s.seconds >= 1)
            std::snprintf(right, sizeof(right), "%s", fmtDuration(s.seconds).c_str());
        else if (s.state == BuildStep::State::Skipped)
            std::snprintf(right, sizeof(right), "%s", "done before");
        if (*right)
        {
            const float tw = ui::fonts.text->CalcTextSizeA(S(15), FLT_MAX, 0, right).x;
            dl->AddText(ui::fonts.text, S(15), ImVec2(x + colW - tw, y + (rowH - S(15)) / 2 - S(1)),
                        ui::rgba(running ? ui::color::gold : ui::color::inkFaint), right);
        }
    }
    ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + rowH * perCol + S(10)));
    if (ui::button(app.cancelled ? "Stopping\xE2\x80\xA6" : "Stop", ImVec2(S(150), S(48)),
                   ui::Kind::Danger, !app.cancelled))
        app.cancelBuild();
    ImGui::SameLine(0, S(16));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + S(12));
    ui::text("Stopping is safe: it continues from there next time.",
             16, ui::color::inkFaint);
}

static void drawFailed(App &app, float inner)
{
    heading("Preparing stopped", ui::color::danger);
    gap(2);
    std::string at = std::string("At: ") + stepTitle(app.model.errorStep);
    ui::text(at.c_str(), 18, ui::color::inkDim);
    gap(4);
    const std::string &msg = app.model.errorMessage;
    const bool space = msg.find("free space") != std::string::npos || msg.find("No space") != std::string::npos;
    const bool gone = app.model.errorStep == "verify" && msg.find("does not exist") != std::string::npos;
    noteBox(space  ? "The drive is full. Free some space and try again."
            : gone ? "The disc image is no longer where it was. Select it again."
                   : "Try again. If it stops at the same place, copy the details and send them to us.",
            msg, ui::color::danger, inner);
    gap(10);
    if (ui::button("Try again", ImVec2(0, S(52)), ui::Kind::Primary))
        app.startBuild();
    ImGui::SetItemDefaultFocus();
    ImGui::SameLine(0, S(12));
    if (ui::button("Open log", ImVec2(0, S(52))))
        plat::open(exists(app.stepLog()) ? app.stepLog() : app.p.buildLogs);
    ImGui::SameLine(0, S(12));
    static double copiedAt = -10;
    if (ui::button(app.time - copiedAt < 2 ? "Copied" : "Copy details", ImVec2(0, S(52))))
    {
        ImGui::SetClipboardText(app.details().c_str());
        copiedAt = app.time;
    }
    ImGui::SameLine(0, S(12));
    if (ui::button("Change disc image", ImVec2(0, S(52))))
        app.pickDisc();
    if (app.built())
    {
        gap(10);
        if (ui::button("Play the game as it was", ImVec2(0, S(52)), ui::Kind::Normal, !app.gameRunning))
            app.play();
    }
}

static void drawSourceMismatch(App &app, float inner);

static void drawReady(App &app, float inner)
{
    const bool built = app.built();
    if (app.sourceMismatch())
        drawSourceMismatch(app, inner);
    else if (built)
    {
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const bool stale = app.codeChanged();
        if (ui::button("Play##play", ImVec2(S(300), S(84)), ui::Kind::Primary, !app.gameRunning, 34))
            app.playOrRebuild();
        ImGui::SetItemDefaultFocus();
        ImGui::SetCursorScreenPos(ImVec2(start.x + S(330), start.y + S(4)));
        ImGui::BeginGroup();
        if (app.cfg.buildPending)
            ui::text("Plays the game as it was", 22, ui::color::wip);
        else if (stale)
            ui::text("Play rebuilds the game first", 22, ui::color::wip);
        else
            ui::text("Ready to play", 22, ui::color::good);
        ui::text(fileName(app.cfg.disc).c_str(), 16, ui::color::inkFaint);
        ImGui::EndGroup();
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + S(84)));
        gap(6);
        if (ui::button("Loot and classes", ImVec2(S(300), S(48))))
            app.mods.open(app.p.user);
    }
    else
    {
        const bool lost = app.cfg.built && !app.cfg.buildPending; // it was playable: a file is gone since
        heading(app.cfg.buildPending ? "Preparing was stopped"
                : lost               ? "A game file is missing"
                                     : "Your disc is ready");
        std::string line = std::string("USA disc (SLUS-20565)") +
                           "  \xC2\xB7  " + fileName(app.cfg.disc);
        ui::text(line.c_str(), 17, ui::color::good);
        gap(4);
        ui::textWrapped(app.cfg.buildPending
                            ? "It continues where it left off."
                        : lost
                            ? "It was moved, deleted or taken by a virus scanner. Prepare the game puts it back; your saves are kept."
                            : "The game is built once, from your disc. It takes a few minutes and about 3 GB of free "
                                "space, 11 GB when the disc image is on another drive (the game keeps a copy of it).",
                        19, ui::color::ink, 0.92f);
        const double freeGb = plat::freeBytes(app.p.release) / 1073741824.0;
        if (freeGb > 0 && freeGb < 5)
        {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "Only %.1f GB free on this drive.", freeGb);
            ui::text(buf, 17, ui::color::wip);
        }
        gap(10);
        if (!app.haveDisc())
        {
            noteBox("The disc image is no longer where it was. Select it again.",
                    app.cfg.disc, ui::color::wip, inner);
            gap(8);
            if (ui::button("Select your disc image\xE2\x80\xA6", ImVec2(0, S(56)), ui::Kind::Primary))
                app.pickDisc();
        }
        else
        {
            if (ui::button(app.cfg.buildPending ? "Continue preparing" : "Prepare the game",
                           ImVec2(S(300), S(64)), ui::Kind::Primary, true, 24))
                app.startBuild();
            ImGui::SetItemDefaultFocus();
        }
        if (app.checking)
            ui::text("Checking the disc\xE2\x80\xA6", 17, ui::color::inkDim);
        if (!app.discError.empty())
        {
            gap(6);
            noteBox(app.discError.c_str(), app.discErrorDetail, ui::color::danger, inner);
        }
    }
    if (!app.notice.empty())
    {
        gap(10);
        ui::text(app.notice.c_str(), 18, app.noticeColor);
    }
    const bool rebuildShown = built && (app.cfg.buildPending || app.codeChanged()) && !app.building && !app.sourceMismatch();
    if (rebuildShown)
    {
        // A new release unzipped over this one: the game is still the old code until it is built again.
        gap(12);
        std::string what = app.sourceVersion.empty() ? std::string("New code is installed.")
                                                     : std::string("Version ") + app.sourceVersion +
                                                           " is installed.";
        if (app.cfg.buildPending)
            what = "Preparing the game was stopped.";
        noteBox(what.c_str(),
                app.cfg.buildPending
                    ? "It continues where it left off. Until then Play starts the game as it was. Your saves and settings are kept."
                    : "The game is built again before it starts (Play or Rebuild now): only what changed. Your saves and settings are kept.",
                ui::color::wip, inner);
        gap(6);
        if (ui::button(app.cfg.buildPending ? "Continue preparing" : "Rebuild now", ImVec2(0, S(48)), ui::Kind::Primary, !app.gameRunning))
            app.startBuild();
        if (!app.whatsNew.empty())
        {
            ImGui::SameLine(0, S(12));
            if (ui::button("What's new", ImVec2(0, S(48))))
                app.openWhatsNew = true;
        }
    }
    std::string newVersion, page;
    // One note at a time (both do not fit the card at the window's smallest size): Rebuild first; the footer and
    // Maintenance still say a newer release is out.
    std::string newTag;
    if (app.updating())
    {
        // Downloading, then apply_update.py's steps, each with its bar.
        gap(12);
        const std::string what = std::string("Updating to version ") + app.updateVersion + "\xE2\x80\xA6";
        const uint64_t done = app.updateDone, total = app.updateTotal;
        char detail[160];
        if (app.updateStep == App::UpdateStep::Downloading)
            std::snprintf(detail, sizeof(detail), "Downloading: %.0f of %.0f MB.", done / 1e6, total / 1e6);
        else
            std::snprintf(detail, sizeof(detail), "%s",
                          app.updatePhase == "verify"    ? "Checking the download."
                          : app.updatePhase == "extract" ? "Extracting."
                          : app.updatePhase == "install" ? "Installing."
                                                         : "Finishing.");
        noteBox(what.c_str(), detail, ui::color::wip, inner);
        gap(6);
        ui::progressBar(total ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f, ImVec2(inner, S(18)), app.time);
        if (app.updateStep == App::UpdateStep::Downloading)
        {
            gap(6);
            if (ui::button("Stop", ImVec2(0, S(48))))
                app.cancelUpdate();
        }
    }
    else if (!rebuildShown && app.updates.get(&newVersion, &page, nullptr, nullptr, &newTag) == UpdateCheck::State::Available &&
             newVersion != app.sourceVersion)
    {
        gap(12);
        const bool failed = app.updateStep == App::UpdateStep::Failed;
        std::string what = std::string(newVersion.find('-') != std::string::npos ? "Test version " : "Version ") + newVersion +
                           " is available.";
        noteBox(what.c_str(),
                failed ? app.updateError
                       : std::string(App::kUpdateInWindow ? "Update downloads it, then the launcher closes, a window shows the update and "
                                                            "the launcher opens again. Rebuild then prepares the game again "
                                                          : "Update downloads and installs it here, then the launcher restarts and Rebuild "
                                                            "prepares the game again ") +
                             "(only what changed). Your saves and settings stay.",
                failed ? ui::color::danger : ui::color::gold, inner);
        gap(6);
        if (ui::button(failed ? "Try again" : "Update", ImVec2(0, S(48)), ui::Kind::Primary,
                       !app.building && !app.gameRunning))
            app.startUpdate(newTag, newVersion);
        ImGui::SameLine(0, S(12));
        if (ui::button("Open the release page", ImVec2(0, S(48))))
            plat::open(page);
    }
    if (!app.managed && app.cfg.updateCheck && !app.updating())
    {
        gap(14);
        bool tests = app.cfg.testReleases;
        if (ImGui::Checkbox("Get test releases (early builds, may have bugs)", &tests))
        {
            app.cfg.testReleases = tests;
            app.saveConfig();
            // shortcut: a check already running keeps the old choice until the next start
            app.updates.start(app.updateUrl, false, tests);
        }
    }
    if (!app.crashReport.empty() || app.gameProblem || !app.launchError.empty())
    {
        gap(10);
        std::string detail = !app.crashReport.empty() ? app.crashReport : !app.launchError.empty() ? app.launchError
                                                                                                      : "exit code " + std::to_string(app.gameExit);
        noteBox(!app.launchError.empty() ? "The game could not start."
                                         : "The game closed unexpectedly.",
                detail, ui::color::danger, inner);
        gap(8);
        if (!app.crashReport.empty())
        {
            if (ui::button("Open crash report", ImVec2(0, S(48)), ui::Kind::Danger))
                plat::open(app.crashReport);
            ImGui::SameLine(0, S(12));
        }
        if (ui::button("Open log", ImVec2(0, S(48))))
            plat::open(app.p.logs);
    }
}

static void drawIncomplete(App &app)
{
    heading("Some files are missing", ui::color::danger);
    gap(4);
    std::string text = app.missingPython
                           ? std::string("Python 3 is not installed. Install your distribution's python3 package, then start "
                                           "the launcher again.")
                           : std::string("The launcher did not find ") + app.missingPart +
                                 " next to it. Unzip the whole download again, keeping its folders together.";
    ui::textWrapped(text.c_str(), 19, ui::color::ink);
    ui::text(app.p.release.c_str(), 15, ui::color::inkFaint);
}

// A new launcher put over an older release folder (or an update that stopped part way): the launcher and the source
// have different versions, so building would make the old game again. Do not play until the whole release is unpacked.
static void drawSourceMismatch(App &app, float inner)
{
    heading("The launcher and the game files do not match", ui::color::danger);
    gap(4);
    std::string text = std::string("The launcher is ") + kVersion + ", but the source it builds from is ";
    text += app.sourceVersion.empty() ? std::string("not from this release") : app.sourceVersion;
    text += ". The game is built from that source, so playing now would run the old game without the fixes.";
    ui::textWrapped(text.c_str(), 19, ui::color::ink, 0.92f);
    gap(4);
    ui::textWrapped("Replacing only the launcher does not update the game code. Download the whole release, unzip it over "
                    "this folder (replace source and kit too), then open the launcher and press Play or Rebuild.",
                    19, ui::color::inkDim, 0.92f);
    gap(8);
    if (ui::button("Open the release page", ImVec2(0, S(48)), ui::Kind::Primary))
        plat::open(std::string(kReleasePagePrefix) + "v" + kVersion);
    gap(4);
    ui::text(app.p.release.c_str(), 15, ui::color::inkFaint);
}

static void drawFrame(App &app)
{
    const float W = static_cast<float>(win::width()), H = static_cast<float>(win::height());
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::Begin("##root", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);
    const float gutter = S(44);
    const bool editing = app.mods.shown && app.phase == Phase::Ready; // its forms need the title's room
    const float top = editing ? S(32) : S(208);
    if (!editing)
        drawTitle(gutter, S(100));

    const float cardW = std::min(W - 2 * gutter, S(1040));
    const float pad = 30;
    const float inner = cardW - 2 * S(pad);
    ImGui::SetCursorScreenPos(ImVec2(gutter, top));
    ui::beginCard(cardW, pad);
    switch (app.phase)
    {
    case Phase::Incomplete:
        drawIncomplete(app);
        break;
    case Phase::Welcome:
        if (app.sourceMismatch())
            drawSourceMismatch(app, inner);
        else
            drawWelcome(app, inner);
        break;
    default:
        if (app.phase == Phase::Building)
            drawBuilding(app, inner);
        else if (app.phase == Phase::Failed)
            drawFailed(app, inner);
        else if (editing)
            app.mods.draw(inner, H - top - 2 * S(pad) - S(56));
        else
            drawReady(app, inner);
        break;
    }
    ui::endCard();
    app.quit |= app.mods.quit;

    // The footer: the version.
    ImGui::SetCursorScreenPos(ImVec2(gutter, H - S(44)));
    std::string ver = std::string("ChampionsOfNorrath_Recomp ") + kVersion;
    if (*kCommit)
        ver += std::string("  \xC2\xB7  ") + std::string(kCommit).substr(0, 10);
    if (app.updates.get() == UpdateCheck::State::Available)
        ver += "  \xC2\xB7  update available";
    ui::text(ver.c_str(), 15, ui::color::inkFaint);
    if (!app.whatsNew.empty())
    {
        ImGui::SameLine(0, S(16));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - S(2));
        if (ui::button("What's new \xE2\x80\xBA##whatsnew-footer", ImVec2(0, 0),
                       ui::Kind::Quiet, true, 16))
            app.openWhatsNew = true;
    }
    // Closing while the build runs: ask.
    if (app.wantQuit)
    {
        ImGui::OpenPopup("##quit");
        app.wantQuit = false;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(28), S(24)));
    ImGui::SetNextWindowPos(ImVec2(W / 2, H / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("##quit", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize))
    {
        heading("Stop preparing and quit?");
        ui::text("It continues from there next time.", 18, ui::color::inkDim);
        gap(8);
        if (ui::button("Keep going", ImVec2(S(200), S(48)), ui::Kind::Primary))
            ImGui::CloseCurrentPopup();
        ImGui::SetItemDefaultFocus();
        ImGui::SameLine(0, S(12));
        if (ui::button("Stop and quit", ImVec2(S(220), S(48)), ui::Kind::Danger))
        {
            app.cancelBuild();
            app.quit = true;
        }
        ImGui::EndPopup();
    }

    // "What's new": the changelog's section for the installed version (shipped CHANGELOG.md), as plain text.
    if (app.openWhatsNew)
    {
        ImGui::OpenPopup("##whatsnew");
        app.openWhatsNew = false;
    }
    ImGui::SetNextWindowPos(ImVec2(W / 2, H / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    const float popupW = std::min(W - 2 * S(40), S(820));
    ImGui::SetNextWindowSize(ImVec2(popupW, 0));
    if (ImGui::BeginPopupModal("##whatsnew", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize))
    {
        const std::string title = std::string("What's new in ") + app.whatsNewVersion;
        heading(title.c_str());
        const float boxW = popupW - 2 * S(28);
        ImGui::BeginChild("##whatsnew-text", ImVec2(boxW, std::min(H - S(260), S(420))), ImGuiChildFlags_None);
        ImGui::PushTextWrapPos(boxW - S(16));
        // Lines, a bullet's indented continuation lines joined to it (the text wraps to the box instead).
        std::vector<std::string> lines;
        for (size_t at = 0; at <= app.whatsNew.size();)
        {
            size_t end = app.whatsNew.find('\n', at);
            if (end == std::string::npos)
                end = app.whatsNew.size();
            std::string line = app.whatsNew.substr(at, end - at);
            at = end + 1;
            const size_t text = line.find_first_not_of(' ');
            if (text != std::string::npos && text >= 2 && !lines.empty() && !lines.back().empty())
                lines.back() += " " + line.substr(text);
            else
                lines.push_back(text == std::string::npos ? std::string() : line);
        }
        for (std::string &line : lines)
        {
            if (line.empty())
            {
                gap(4);
                continue;
            }
            if (line.rfind("### ", 0) == 0)
            {
                gap(4);
                ui::text(plainMarkdown(line.substr(4)).c_str(), 19, ui::color::goldHi);
                continue;
            }
            if (line.rfind("- ", 0) == 0)
                line = "\xE2\x80\xA2 " + line.substr(2);
            ui::textWrapped(plainMarkdown(line).c_str(), 17, ui::color::ink);
        }
        ImGui::PopTextWrapPos();
        ImGui::EndChild();
        gap(8);
        if (ui::button("Close", ImVec2(S(160), S(44)), ui::Kind::Primary) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::End();
}

// ---- the selftest ----

struct Selftest
{
    std::string iso, shots, wrong;
    bool errorDemo = false, cancel = false, screensOnly = false, rebuildTest = false, mismatchTest = false;
    bool failed = false;
    double playSeconds = 40, crashSeconds = 0;
    std::FILE *log = nullptr;

    struct Step
    {
        std::string name;
        std::function<bool(App &, double)> run; // (app, seconds in this step) -> done
    };
    std::vector<Step> steps;
    size_t index = 0;
    double stepStart = 0;
    double buildStart = 0;

    void say(const char *fmt, const std::string &a = "", const std::string &b = "")
    {
        if (!log)
            return;
        std::fprintf(log, "[%8.1f] ", plat::now() - t0);
        std::fprintf(log, fmt, a.c_str(), b.c_str());
        std::fputc('\n', log);
        std::fflush(log);
    }
    double t0 = 0;

    // A step that takes a screenshot once the screen has settled.
    Step shot(const std::string &name, double settle = 0.8)
    {
        return {"shot " + name, [this, name, settle, asked = false](App &app, double t) mutable
                {
                    if (t < settle)
                        return false;
                    if (!asked)
                    {
                        app.pendingShot = plat::str(plat::path(shots) / plat::path(name + ".png"));
                        asked = true;
                        return false;
                    }
                    if (!app.pendingShot.empty())
                        return false;
                    say("screenshot %s", name);
                    return true;
                }};
    }

    // --screens: the Play page as it is now (a layout check at a --ui-scale, the update notice), then quit.
    void buildScreens()
    {
        steps.push_back({"wait for the update check", [](App &app, double t)
                         { return t > 6.0 || (app.updates.get() != UpdateCheck::State::Running && t > 0.5); }});
        steps.push_back(shot("s1-play", 0.5));
        steps.push_back({"loot and classes", [](App &app, double)
                         {
                             app.mods.open(app.p.user);
                             return true;
                         }});
        for (const auto &[name, tab] : {std::pair{"s2-items", ModsEditor::Tab::Items}, std::pair{"s3-abilities", ModsEditor::Tab::Abilities},
                                        std::pair{"s4-classes", ModsEditor::Tab::Classes}, std::pair{"s5-legendary", ModsEditor::Tab::Legendary}})
        {
            steps.push_back({name, [tab = tab](App &app, double)
                             {
                                 app.mods.tab = tab;
                                 return true;
                             }});
            steps.push_back(shot(name, 0.5));
        }
        steps.push_back({"back", [](App &app, double)
                         {
                             app.mods.shown = false;
                             return true;
                         }});
        steps.push_back({"what's new", [](App &app, double)
                         {
                             app.openWhatsNew = !app.whatsNew.empty();
                             return true;
                         }});
        steps.push_back(shot("s6-whats-new"));
        steps.push_back({"quit", [this](App &app, double)
                         {
                             std::string v, page, error;
                             const auto st = app.updates.get(&v, &page, &error);
                             say("update check: state %s, %s", std::to_string(static_cast<int>(st)), v + " " + page + " " + error);
                             say("source %s, built from %s", app.sourceCommit, app.builtCommit);
                             say("screens done");
                             app.quit = true;
                             return true;
                         }});
    }

    // --rebuild-test: the game folder was built from an older release (an update unzipped over it). Play must build
    // the game again first, then start it: never the old build.
    void buildRebuildTest()
    {
        steps.push_back(shot("r1-stale", 1.0));
        steps.push_back({"play after an update", [this](App &app, double t)
                         {
                             if (t == 0.0)
                             {
                                 say("source %s, built from %s", app.sourceCommit, app.builtCommit);
                                 if (!app.codeChanged())
                                 {
                                     say("FAIL the game is not seen as built from older code");
                                     failed = true;
                                     app.quit = true;
                                     return true;
                                 }
                                 app.playOrRebuild();
                                 if (!app.building || app.gameRunning)
                                 {
                                     say("FAIL Play did not rebuild first (building %s, game running %s)",
                                         app.building ? "yes" : "no", app.gameRunning ? "yes" : "no");
                                     failed = true;
                                     app.quit = true;
                                     return true;
                                 }
                                 say("Play started the rebuild");
                                 return false;
                             }
                             if (app.building)
                                 return false;
                             if (!app.gameRunning)
                             {
                                 say("FAIL the game did not start after the rebuild (phase %s, notice: %s)",
                                     std::to_string(static_cast<int>(app.phase)), app.notice);
                                 failed = true;
                                 app.quit = true;
                                 return true;
                             }
                             say("rebuilt, then the game started; built from %s", app.builtCommit);
                             return true;
                         }});
        steps.push_back({"game exits", [this](App &app, double t)
                         {
                             if (app.gameRunning && t < 30)
                                 return false;
                             if (app.gameRunning)
                                 app.game.kill();
                             return !app.gameRunning;
                         }});
        steps.push_back(shot("r2-after", 1.0));
        steps.push_back({"quit", [this](App &app, double)
                         {
                             if (app.codeChanged())
                             {
                                 say("FAIL still seen as built from older code");
                                 failed = true;
                             }
                             say("rebuild test done");
                             app.quit = true;
                             return true;
                         }});
    }

    // --mismatch-test: a released launcher in an older release folder. It must refuse to build or play the old source.
    void buildMismatchTest()
    {
        steps.push_back({"mixed versions", [this](App &app, double)
                         {
                             if (!app.sourceMismatch())
                             {
                                 say("FAIL launcher %s with source %s is not seen as two versions", kVersion, app.sourceVersion);
                                 failed = true;
                             }
                             else
                             {
                                 app.playOrRebuild();
                                 if (app.building || app.gameRunning)
                                 {
                                     say("FAIL Play started the old game (building %s, running %s)",
                                         app.building ? "yes" : "no", app.gameRunning ? "yes" : "no");
                                     failed = true;
                                 }
                                 app.startBuild();
                                 if (app.building)
                                 {
                                     say("FAIL Prepare started with the mixed source");
                                     failed = true;
                                 }
                             }
                             say("mismatch test done");
                             app.quit = true;
                             return true;
                         }});
    }

    void build()
    {
        if (mismatchTest)
        {
            buildMismatchTest();
            return;
        }
        if (screensOnly)
        {
            buildScreens();
            return;
        }
        if (rebuildTest)
        {
            buildRebuildTest();
            return;
        }
        steps.push_back(shot("01-welcome", 1.5));
        if (!wrong.empty())
        {
            steps.push_back({"check the wrong disc", [this](App &app, double t)
                             {
                                 if (t == 0.0)
                                     app.checkDisc(wrong);
                                 return t > 0.2 && !app.checking;
                             }});
            steps.push_back(shot("03-wrong-disc"));
        }
        if (errorDemo)
        {
            // A hard link to the ISO, checked, then removed before the build: con_build's verify fails.
            const std::string link = plat::str(plat::path(shots) / L"vanishing-disc.iso");
            steps.push_back({"check a disc that then vanishes", [this, link](App &app, double t)
                             {
                                 if (t == 0.0)
                                 {
                                     std::error_code ec;
                                     fs::remove(plat::path(link), ec);
                                     fs::create_hard_link(plat::path(iso), plat::path(link), ec);
                                     app.checkDisc(link);
                                 }
                                 if (t < 0.2 || app.checking)
                                     return false;
                                 std::error_code ec;
                                 fs::remove(plat::path(link), ec); // the link only; the ISO stays
                                 say("disc check: %s", app.discError.empty() ? "ok" : app.discError);
                                 app.startBuild();
                                 return true;
                             }});
            steps.push_back({"wait for the error", [](App &app, double) { return !app.building; }});
            steps.push_back(shot("04-build-error"));
        }
        steps.push_back({"check the disc", [this](App &app, double t)
                         {
                             if (t == 0.0)
                                 app.checkDisc(iso);
                             if (t < 0.2 || app.checking)
                                 return false;
                             say("disc check: %s", app.discError.empty() ? "ok" : app.discError);
                             return true;
                         }});
        steps.push_back(shot("05-ready"));
        steps.push_back({"build", [this, seen = std::set<std::string>(), cancelled = false, half = false,
                                   stoppedShot = 0](App &app, double t) mutable
                         {
                             if (t == 0.0)
                             {
                                 buildStart = plat::now();
                                 app.startBuild();
                                 say("build started");
                                 return false;
                             }
                             if (!app.pendingShot.empty())
                                 return false;
                             if (stoppedShot == 1) // the stopped screen was shot: resume
                             {
                                 stoppedShot = 2;
                                 say("build resumed");
                                 app.startBuild();
                                 return false;
                             }
                             if (app.building)
                             {
                                 const int cur = app.model.current();
                                 if (cur >= 0)
                                 {
                                     const BuildStep &s = app.model.steps[cur];
                                     if (!seen.count(s.id) && plat::now() - s.startedAt > 1.0)
                                     {
                                         seen.insert(s.id);
                                         say("step %s", s.id);
                                         app.pendingShot = plat::str(plat::path(shots) / plat::path("06-build-" + std::to_string(cur + 1) + "-" + s.id + ".png"));
                                     }
                                     if (s.id == "compile" && cancel && !cancelled && s.percent >= 40)
                                     {
                                         cancelled = true;
                                         say("stop at compile %s %%", std::to_string(s.percent));
                                         app.cancelBuild();
                                     }
                                     if (s.id == "compile" && !half && s.percent >= 50)
                                     {
                                         half = true;
                                         app.pendingShot = plat::str(plat::path(shots) / L"07-build-compile-half.png");
                                     }
                                 }
                                 return false;
                             }
                             if (app.phase == Phase::Ready && cancelled && stoppedShot == 0)
                             {
                                 app.pendingShot = plat::str(plat::path(shots) / L"08-stopped.png");
                                 stoppedShot = 1;
                                 return false;
                             }
                             for (const BuildStep &s : app.model.steps)
                                 say("  %s", s.id + " " + (s.state == BuildStep::State::Skipped ? std::string("skipped") : std::to_string(s.seconds) + " s"));
                             say("build ended after %s s: %s", std::to_string(plat::now() - buildStart),
                                 app.phase == Phase::Ready ? "ready" : "failed: " + app.model.errorMessage);
                             say("notice: %s (launcher.ini last_build_seconds %s)", app.notice, std::to_string(app.cfg.lastBuildSeconds));
                             if (!errorDemo && (app.phase != Phase::Ready || !app.built()))
                             {
                                 say("FAIL build did not produce a playable game");
                                 failed = true;
                                 app.quit = true;
                             }
                             return true;
                         }});
        steps.push_back(shot("09-built", 1.0));
        steps.push_back({"video change", [](App &app, double)
                         {
                             app.video.mode = "windowed";
                             app.video.width = 1280;
                             app.video.height = 960;
                             VideoConfig v = app.video;
                             v.save(app.p.videoIni);
                             app.video.exists = true;
                             return true;
                         }});
        steps.push_back({"play", [this](App &app, double t)
                         {
                             if (t == 0.0)
                             {
                                 captureInto("play");
                                 app.play();
                                 say("game started (pid %s)", std::to_string(app.game.pid()));
                                 if (!errorDemo && !app.gameRunning)
                                 {
                                     say("FAIL game did not start");
                                     failed = true;
                                     app.quit = true;
                                 }
                                 return false;
                             }
                             if (app.gameRunning && t >= playSeconds && t < playSeconds + 0.1)
                                 say("asking the game to close");
                             if (app.gameRunning && t >= playSeconds)
                                 app.game.requestClose();
                             if (app.gameRunning && t >= playSeconds + 30)
                             {
                                 say("the game did not close: ending it");
                                 app.game.kill();
                             }
                             if (app.gameRunning)
                                 return false;
                             say("game exited, code %s, crash report: %s", std::to_string(app.gameExit), app.crashReport.empty() ? "none" : app.crashReport);
                             if (!errorDemo && app.gameExit != 0)
                                 failed = true;
                             return true;
                         }});
        steps.push_back(shot("15-after-play", 1.5));
        if (crashSeconds > 0)
        {
            steps.push_back({"crash", [this](App &app, double t)
                             {
                                 if (t == 0.0)
                                 {
                                     captureInto("crash");
                                     plat::setEnv("PS2X_TEST_CRASH", std::to_string(static_cast<int>(crashSeconds)));
                                     plat::setEnv("PS2X_NO_DIALOGS", "1");
                                     app.play();
                                     plat::setEnv("PS2X_TEST_CRASH", "");
                                     plat::setEnv("PS2X_NO_DIALOGS", "");
                                     say("game started to crash (pid %s)", std::to_string(app.game.pid()));
                                     if (!errorDemo && !app.gameRunning)
                                     {
                                         failed = true;
                                         app.quit = true;
                                         say("FAIL crash-test game did not start");
                                     }
                                     return false;
                                 }
                                 if (app.gameRunning && t > crashSeconds + 90)
                                     app.game.kill();
                                 if (app.gameRunning)
                                     return false;
                                 say("game exited, code %s, crash report: %s", std::to_string(app.gameExit), app.crashReport.empty() ? "none" : app.crashReport);
                                 if (!errorDemo && (app.gameExit == 0 || app.crashReport.empty()))
                                     failed = true;
                                 return true;
                             }});
            steps.push_back(shot("16-crash", 1.5));
        }
        steps.push_back({"quit", [this](App &app, double)
                         {
                             say("selftest done");
                             app.quit = true;
                             return true;
                         }});
    }

    // The game's window captures (PS2X_CAPTURE_WINDOW_DIR, when set) of each run in a folder of their own.
    std::string captureRoot;
    void captureInto(const char *name)
    {
        if (captureRoot.empty())
            captureRoot = plat::getEnv("PS2X_CAPTURE_WINDOW_DIR");
        if (captureRoot.empty())
            return;
        const fs::path dir = plat::path(captureRoot) / plat::path(name);
        std::error_code ec;
        fs::create_directories(dir, ec);
        plat::setEnv("PS2X_CAPTURE_WINDOW_DIR", plat::str(dir));
    }

    void tick(App &app)
    {
        if (index >= steps.size())
            return;
        const double now = plat::now();
        if (stepStart == 0)
            stepStart = now;
        const double t = now - stepStart;
        if (steps[index].run(app, t == 0 ? 0.0 : std::max(t, 1e-6)))
        {
            ++index;
            stepStart = 0;
        }
    }
};

// ---- the self-check ----

// --version / --self-check <file> [--report <path>]: no window (the release workflow runs it with no display and no
// disc). Writes the version and commit, then with --self-check: the release folder is complete (source, the kit's
// Python and manifest), CHANGELOG.md has the version's section (a release build), and the disc check of <file> (any
// file that is not a disc, e.g. zeros) runs through the kit's Python and con_build.py and is refused as not a disc.
// Exit 0 when all of that holds. The report goes to --report, else to stdout (inherited handles; the exe is a GUI one).
static int selfCheck(const std::string &release, const std::string &file, const std::string &reportPath)
{
    std::string report;
    auto say = [&](const std::string &line) { report += line + "\n"; };
    say(std::string("version ") + kVersion);
    say(std::string("commit ") + (*kCommit ? kCommit : "(none)"));
    bool ok = true;
    if (!file.empty())
    {
        App app;
        app.init(release);
        say("release " + app.p.release);
        say("source version " + (app.sourceVersion.empty() ? std::string("(no release.ini)") : app.sourceVersion));
        if (!app.missingPart.empty())
        {
            say("FAIL missing " + app.missingPart);
            ok = false;
        }
        const bool released = std::strcmp(kVersion, "dev") != 0;
        say("whats_new " + std::to_string(app.whatsNew.size()) + " bytes for " + app.whatsNewVersion);
        if (released && app.whatsNew.empty())
        {
            say("FAIL CHANGELOG.md has no section for " + app.whatsNewVersion);
            ok = false;
        }
        if (released && app.sourceVersion != kVersion)
        {
            say("FAIL " + plat::str(fs::path(L"source") / L"release.ini") + " says " + app.sourceVersion + ", the launcher " + kVersion);
            ok = false;
        }
        if (app.missingPart.empty())
        {
            app.checkDisc(file);
            const double t0 = plat::now();
            while (app.checking && plat::now() - t0 < 120)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                app.pollCheck();
            }
            if (app.checking)
            {
                app.checker.kill();
                say("FAIL the disc check did not finish in 120 s");
                ok = false;
            }
            else
            {
                say("disc check: " + (app.discError.empty() ? std::string("accepted") : app.discError) + " / " +
                    app.discErrorDetail);
                // Refused as not a disc: the launcher ran the kit's Python and con_build and read its answer.
                if (app.discErrorDetail.find("not an ISO9660 disc image") == std::string::npos)
                {
                    say("FAIL expected con_build's \"not an ISO9660 disc image\"");
                    ok = false;
                }
            }
        }
        say(ok ? "self-check OK" : "self-check FAILED");
    }
    if (!reportPath.empty())
    {
        std::ofstream out(plat::path(reportPath), std::ios::binary);
        out << report;
    }
    else
    {
        std::fputs(report.c_str(), stdout);
        std::fflush(stdout);
    }
    return ok ? 0 : 1;
}

// ---- main ----

int main(int argc, char **argv)
{
    std::string release, selftestIso, shots, wrong;
    bool errorDemo = false, cancel = false, screensOnly = false, rebuildTest = false, mismatchTest = false;
    double playSeconds = 40, crashSeconds = 0;
    float uiScale = 0;
    std::string updateUrl, selfCheckFile, reportPath, downloadPrefix;
    bool versionOnly = false, updateNow = false;
    (void)argc;
    (void)argv;
    const std::vector<std::string> args = plat::arguments(); // UTF-8, from the wide command line
    for (size_t i = 0; i < args.size(); ++i)
    {
        const std::string &a = args[i];
        auto next = [&] { return i + 1 < args.size() ? args[++i] : std::string(); };
        if (a == "--release")
            release = next();
        else if (a == "--selftest")
            selftestIso = next();
        else if (a == "--shots")
            shots = next();
        else if (a == "--wrong")
            wrong = next();
        else if (a == "--error-demo")
            errorDemo = true;
        else if (a == "--cancel")
            cancel = true;
        else if (a == "--play-seconds")
            playSeconds = std::atof(next().c_str());
        else if (a == "--crash-seconds")
            crashSeconds = std::atof(next().c_str());
        else if (a == "--screens")
            screensOnly = true;
        else if (a == "--rebuild-test") // a built game whose built_from.ini is an older release's: Play rebuilds, then plays
            rebuildTest = true;
        else if (a == "--mismatch-test") // a released launcher in a folder whose source release.ini is another version
            mismatchTest = true;
        else if (a == "--ui-scale") // a test: the layout at another DPI scale (1.5 = Windows' 150 %)
            uiScale = static_cast<float>(std::atof(next().c_str()));
        else if (a == "--update-url") // a test: another address answering as the releases API
            updateUrl = next();
        else if (a == "--download-prefix") // a test: another address serving <tag>/ChampionsOfNorrath_Recomp-<version>.zip
            downloadPrefix = next();
        else if (a == "--update-now") // a test: presses Update once the check finds a newer release
            updateNow = true;
        else if (a == "--self-check") // no window: the release folder and the disc check on a file (see selfCheck)
            selfCheckFile = next();
        else if (a == "--report")
            reportPath = next();
        else if (a == "--version")
            versionOnly = true;
    }
    if (release.empty())
        release = plat::exeDirectory();
    static std::string installedVersion, installedCommit;
    if (std::strcmp(kVersion, "installed") == 0)
    {
        const std::string ini = plat::str(plat::path(release) / L"source" / L"release.ini");
        installedVersion = iniValue(ini, "version");
        installedCommit = iniValue(ini, "commit");
        if (!installedVersion.empty())
            kVersion = installedVersion.c_str();
        kCommit = installedCommit.c_str();
    }
    if (versionOnly || !selfCheckFile.empty())
        return selfCheck(release, selfCheckFile, reportPath);

    App app;
    app.init(release);
    app.managed = plat::getEnv("RECOMPLAUNCHER") == "1";
    // RecompLauncher's Play: a game that is ready starts at once, without this window.
    const bool testing = !selftestIso.empty() || !shots.empty() || screensOnly || rebuildTest || mismatchTest || errorDemo || updateNow;
    if (app.managed && !testing && app.built() && !app.codeChanged() && !app.cfg.buildPending && !app.sourceMismatch())
    {
        std::string error;
        if (!app.startGame(error))
        {
            plat::messageBox("CoN Launcher", error);
            return 4;
        }
        while (app.game.running())
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return static_cast<int>(app.game.exitCode());
    }

    std::string error;
    if (!win::open("CoN Launcher", 1120, 760, uiScale, error))
    {
        plat::messageBox("CoN Launcher", error);
        return 1;
    }
    win::setMinimumSize(static_cast<int>(980 * ui::scale), static_cast<int>(700 * ui::scale));
    ImGui::StyleColorsDark();
    ui::setup();

    // The update check at start (setting "update_check"): not for a development launcher, unless pointed somewhere.
    if (!updateUrl.empty())
        app.updateUrl = updateUrl;
    if (!downloadPrefix.empty())
        app.downloadPrefix = downloadPrefix;
    app.restartArgs = args;
    if (!app.managed && app.cfg.updateCheck && (std::strcmp(kVersion, "dev") != 0 || !updateUrl.empty()))
        app.updates.start(app.updateUrl, false, app.cfg.testReleases);

    Selftest test;
    if (!selftestIso.empty())
    {
        test.iso = selftestIso;
        test.shots = shots.empty() ? plat::str(plat::path(release) / L"selftest") : shots;
        std::error_code ec;
        fs::create_directories(plat::path(test.shots), ec);
        test.wrong = wrong;
        test.errorDemo = errorDemo;
        test.cancel = cancel;
        test.playSeconds = playSeconds;
        test.crashSeconds = crashSeconds;
        test.screensOnly = screensOnly;
        test.rebuildTest = rebuildTest;
        test.mismatchTest = mismatchTest;
#ifdef _WIN32
        test.log = _wfopen((plat::path(test.shots) / L"selftest.log").c_str(), L"w");
#else
        test.log = std::fopen((plat::path(test.shots) / "selftest.log").c_str(), "w");
#endif
        test.t0 = plat::now();
        test.say("release %s, user folder %s", app.p.release, app.p.user);
        test.build();
    }

    const double t0 = plat::now();
    while (!app.quit)
    {
        if (win::pollEvents()) // the window's close button (or Alt+F4)
        {
            if (app.building)
                app.wantQuit = true;
            else if (app.mods.changed())
                app.mods.leave(true);
            else if (app.updateStep != App::UpdateStep::Installing) // installing: not stopped half way
                break;
        }
        app.time = plat::now() - t0;
        app.pollCheck();
        app.pollBuild();
        app.pollUpdate();
        if (updateNow && app.updateStep == App::UpdateStep::Idle)
        {
            std::string version, tag;
            if (app.updates.get(&version, nullptr, nullptr, nullptr, &tag) == UpdateCheck::State::Available)
            {
                updateNow = false;
                app.startUpdate(tag, version);
            }
        }
        app.pollGame();
        if (!selftestIso.empty())
            test.tick(app);
        if (app.hidden)
        {
            win::idle(0.1);
            continue;
        }
        win::beginFrame();
        ui::drawBackground(app.time, app.cfg.motion);
        drawFrame(app);
        win::endFrame(app.pendingShot); // the selftest's screenshot of this frame, when asked
        app.pendingShot.clear();
    }
    app.cancelBuild();
    win::close();
    if (test.log)
        std::fclose(test.log);
    const bool incomplete = !selftestIso.empty() && test.index < test.steps.size();
    return test.failed || incomplete ? 1 : 0;
}
