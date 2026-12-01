/*
 * frank-xcom — OpenXcom for RP2350
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The firmware's main(): frank-sdk's boot, the picture on core 1, the card,
 * the sound, then OpenXcom's own main() (openxcom/src/main.cpp, which is not
 * built) with its folders on the card and the options this port needs:
 *   /xcom/            the data: common/, standard/ (from OpenXcom),
 *                     UFO/ and TFTD/ (the original games' files)
 *   /xcom/user/       options.cfg, the saves, openxcom.log
 * The game (UFO or TFTD) is OpenXcom's master mod: its Mods menu, or
 * -master on the command line (/xcom/args.txt, one line, optional).
 */

#include <cxxabi.h>
#include <cstdio>
#include <cstdlib>
#include <typeinfo>
#include <cstring>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

#include "port.h"
#include "xcfg.h"
#include "xui.h"

#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/storage.h"
#include "frank/video.h"
#include "hardware/sync.h"
#include "pico/rand.h"
#include "pico/stdlib.h"

#include "../../openxcom/src/Engine/Game.h"
#include "../../openxcom/src/Engine/Logger.h"
#include "../../openxcom/src/Engine/Options.h"
#include "../../openxcom/src/Menu/StartState.h"
#include "../../openxcom/src/Menu/LoadGameState.h"
#include "../../openxcom/src/Mod/Mod.h"
#include "../../openxcom/src/Engine/Palette.h"
#include "../../openxcom/src/Engine/RNG.h"
#include "../../openxcom/src/Engine/Options.h"
#include "../../openxcom/src/Savegame/SavedGame.h"
#include "../../openxcom/src/Savegame/SavedBattleGame.h"
#include "../../openxcom/src/Savegame/GameTime.h"
#include "../../openxcom/src/Savegame/Base.h"
#include "../../openxcom/src/Savegame/BattleUnit.h"
#include "../../openxcom/src/Battlescape/BattlescapeState.h"
#include "../../openxcom/src/Battlescape/Map.h"
#include "../../openxcom/src/Battlescape/Camera.h"
#include "../../openxcom/src/Geoscape/GeoscapeState.h"
#include "../../openxcom/src/Geoscape/Globe.h"
#include "../../openxcom/src/Savegame/Ufo.h"
#include "../../openxcom/src/version.h"

#ifndef XCOM_AUDIO
#define XCOM_AUDIO FRANK_AUDIO_HDMI
#endif

using namespace OpenXcom;

#if PICO_ON_DEVICE
const char *port_root(void) { return "/xcom/"; }
#else
extern "C" const char *host_sd_root;
const char *port_root(void) {
    static std::string root;
    if (root.empty()) root = std::string(host_sd_root) + "/xcom/";
    return root.c_str();
}
#endif

static Game *the_game;

/* ---- console requests, carried out where the game loop is safe ---- */

static std::string pending_master, pending_save, pending_load;

static void cmd_master(const char *a) {
    if (strcmp(a, "xcom1") && strcmp(a, "xcom2")) {
        printf("master: xcom1 (UFO) or xcom2 (TFTD); now %s\n", Options::getActiveMaster().c_str());
        return;
    }
    pending_master = a;
    printf("master: switching to %s\n", a);
}
static void cmd_save(const char *a) {
    pending_save = *a ? a : "frank";
    printf("save: %s.sav\n", pending_save.c_str());
}
static void cmd_load(const char *a) {
    pending_load = *a ? a : "frank";
    printf("load: %s.sav\n", pending_load.c_str());
}

/* "where": the game, its screens, and the battle if there is one */
static void cmd_where(const char *a) {
    (void)a;
    printf("WHERE master %s", Options::getActiveMaster().c_str());
    SavedGame *save = the_game ? the_game->getSavedGame() : nullptr;
    if (save) {
        GameTime *t = save->getTime();
        printf(" date %04d-%02d-%02d %02d:%02d funds %lld bases %u", t->getYear(), t->getMonth(), t->getDay(),
               t->getHour(), t->getMinute(), (long long)save->getFunds(), (unsigned)save->getBases()->size());
        int crashed = 0;
        for (Ufo *u : *save->getUfos()) crashed += u->getStatus() == Ufo::CRASHED || u->getStatus() == Ufo::LANDED;
        printf(" ufos %u down %d", (unsigned)save->getUfos()->size(), crashed);
        SavedBattleGame *b = save->getSavedBattle();
        if (b) {
            int xcom = 0, aliens = 0;
            for (BattleUnit *u : *b->getUnits()) {
                if (u->isOut()) continue;
                if (u->getFaction() == FACTION_PLAYER) xcom++;
                else if (u->getFaction() == FACTION_HOSTILE) aliens++;
            }
            printf(" battle turn %d side %d xcom %d aliens %d", b->getTurn(), (int)b->getSide(), xcom, aliens);
            if (BattleUnit *u = b->getSelectedUnit())
                printf(" unit %d at %d,%d,%d tu %d", u->getId(), u->getPosition().x, u->getPosition().y,
                       u->getPosition().z, u->getTimeUnits());
        }
    }
    printf("\n");
}

/* "walkto X Y Z": the battlescape's camera on that tile, then a click on it
 * (the selected soldier walks there) */
static int walk_x, walk_y, walk_z = -1;
static int walk_by;
static void cmd_walkby(const char *a) {
    walk_by = 1;
    if (sscanf(a, "%d %d", &walk_x, &walk_y) != 2) {
        walk_by = 0;
        printf("walkby: DX DY (to ground level)\n");
        return;
    }
    walk_z = 0;
}
static void cmd_walkto(const char *a) {
    walk_by = 0;
    if (sscanf(a, "%d %d %d", &walk_x, &walk_y, &walk_z) != 3) {
        walk_z = -1;
        printf("walkto: X Y Z\n");
    }
}

/* "clickufo [N]": a click on the Nth UFO (0: the first) where the globe shows it */
static int click_ufo = -1;
static void cmd_clickufo(const char *a) {
    click_ufo = *a ? atoi(a) : 1000; /* 1000: the first crashed or landed one */
}

void frank_game_poll(Game *game) {
    /* the load is over once OpenXcom's first screen is past its loader */
    if (xui_screen() && !strcmp(xui_screen(), "XuiLoading") && !game->getStates().empty() &&
        !dynamic_cast<StartState *>(game->getStates().back()))
        xui::loading_end();
    xui::settings_poll();   /* F12 */
    if (click_ufo >= 0) {
        int n = click_ufo;
        click_ufo = -1;
        GeoscapeState *gs = nullptr;
        for (State *st : game->getStates())
            if (auto g = dynamic_cast<GeoscapeState *>(st)) gs = g;
        std::vector<Ufo *> *ufos = game->getSavedGame() ? game->getSavedGame()->getUfos() : nullptr;
        if (ufos && n == 1000) {
            n = 0;
            for (size_t i = 0; i < ufos->size(); i++)
                if ((*ufos)[i]->getStatus() == Ufo::CRASHED || (*ufos)[i]->getStatus() == Ufo::LANDED) {
                    n = (int)i;
                    break;
                }
        }
        if (!gs || !ufos || n >= (int)ufos->size()) {
            printf("clickufo: no UFO %d\n", n);
        } else {
            Ufo *u = (*ufos)[n];
            Sint16 x, y;
            /* centred first: a UFO near the edge may be under a screen's title */
            gs->getGlobe()->center(u->getLongitude(), u->getLatitude());
            gs->getGlobe()->polarToCart(u->getLongitude(), u->getLatitude(), &x, &y);
            char click[32];
            snprintf(click, sizeof(click), "click %d %d", (int)x, (int)y);
            printf("clickufo %d (%s): %s\n", n, u->getStatus() == Ufo::CRASHED ? "crashed" : u->getStatus() == Ufo::LANDED ? "landed" : "flying", click);
            port_harness_command(click);
        }
    }
    if (walk_z >= 0) {
        BattlescapeState *bs = nullptr;
        for (State *st : game->getStates())
            if (auto b = dynamic_cast<BattlescapeState *>(st)) bs = b;
        if (bs && walk_by) {
            BattleUnit *u = game->getSavedGame()->getSavedBattle()->getSelectedUnit();
            if (u) {
                walk_x += u->getPosition().x;
                walk_y += u->getPosition().y;
            }
            walk_by = 0;
        }
        if (bs) {
            Camera *cam = bs->getMap()->getCamera();
            Position tile(walk_x, walk_y, walk_z), screen;
            cam->centerOnPosition(tile, true);
            cam->convertMapToScreen(tile, &screen);
            screen += cam->getMapOffset();
            char click[32];
            snprintf(click, sizeof(click), "click %d %d", screen.x + 16, screen.y + 28);
            printf("walkto %d,%d,%d: %s\n", walk_x, walk_y, walk_z, click);
            port_harness_command(click);
        } else {
            printf("walkto: not in a battle\n");
        }
        walk_z = -1;
    }
    if (!pending_master.empty()) {
        std::string m = pending_master;
        pending_master.clear();
        for (auto &i : Options::mods) {
            if (i.first == "xcom1" || i.first == "xcom2") i.second = i.first == m;
        }
        Options::reload = true;
        Options::save();
        game->setState(new StartState);
        printf("master: %s, loading\n", m.c_str());
    }
    if (!pending_save.empty() && game->getSavedGame()) {
        /* directly: SaveGameState's manual save closes the save and pause
         * screens under it, which the console has not opened */
        const std::string name = pending_save + ".sav";
        pending_save.clear();
        uint32_t t0 = time_us_32();
        try {
            game->getSavedGame()->save(name);
            printf("SAVED %s in %lu ms\n", name.c_str(), (unsigned long)((time_us_32() - t0) / 1000));
        } catch (const std::exception &e) {
            printf("SAVE FAILED %s: %s\n", name.c_str(), e.what());
        }
    }
    if (!pending_load.empty()) {
        const bool battle = game->getSavedGame() && game->getSavedGame()->getSavedBattle();
        game->pushState(new LoadGameState(battle ? OPT_BATTLESCAPE : OPT_GEOSCAPE, pending_load + ".sav",
                                          game->getMod()->getPalette(battle ? "PAL_BATTLESCAPE" : "PAL_GEOSCAPE")->getColors()));
        pending_load.clear();
    }
}

/* "state": OpenXcom's state stack, the top last ("STATE GeoscapeState ...") */
static void cmd_state(const char *a) {
    (void)a;
    printf("STATE");
    if (xui_screen()) {   /* ours: the welcome, the game selection, the settings */
        printf(" %s\n", xui_screen());
        return;
    }
    if (the_game) {
        for (State *st : the_game->getStates()) {
            int status = 0;
            char *name = abi::__cxa_demangle(typeid(*st).name(), nullptr, nullptr, &status);
            const char *n = status == 0 && name ? name : typeid(*st).name();
            if (!strncmp(n, "OpenXcom::", 10)) n += 10;
            printf(" %s", n);
            free(name);
        }
    } else {
        printf(" (loading)");
    }
    printf("\n");
}

/* Core 1: the picture (its line IRQ), and the sound between the lines */
static void core1_main(void) {
    frank_video_start();
    for (;;) {
        port_core1_poll();
        port_audio_pump();
        __wfi();
    }
}

/* what this hardware needs, whatever options.cfg says */
static void force_options(void) {
    Options::displayWidth = Options::baseXResolution = 320;
    Options::displayHeight = Options::baseYResolution = 200;
    Options::baseXGeoscape = Options::baseXBattlescape = 320;
    Options::baseYGeoscape = Options::baseYBattlescape = 200;
    Options::geoscapeScale = 0;
    Options::fullscreen = true;
    Options::borderless = false;
    Options::allowResize = false;
    Options::keepAspectRatio = false;
    Options::nonSquarePixelRatio = false;
    Options::useOpenGL = false;
    Options::useScaleFilter = Options::useHQXFilter = Options::useXBRZFilter = false;
    Options::asyncBlit = false;
    Options::audioSampleRate = 22050;   /* the Adlib player's rate; the mixer resamples */
    Options::audioBitDepth = 16;        /* Adlib music needs 16 */
    Options::preferredMusic = MUSIC_ADLIB;
    Options::captureMouse = SDL_GRAB_ON;
    Options::globeSurfaceCache = false; /* 1.2 MB per zoom level: shade per pixel instead */
    Options::playIntro = false;
    Options::lazyLoadResources = false; /* the mods' sprites in place before the sets go to the flash */
    Options::FPS = Options::FPSInactive = 0; /* the flip waits for the blank: no limiter in ms beside it */
}

/* argv: the folders, then /xcom/args.txt's words */
static std::vector<std::string> make_args(void) {
    std::string root = port_root();
    std::vector<std::string> a = {"openxcom", "-data", root, "-user", root + "user/", "-cfg", root + "user/"};
    FILE *f = fopen((root + "args.txt").c_str(), "r");
    if (f) {
        char line[256];
        if (fgets(line, sizeof(line), f)) {
            std::istringstream words(line);
            std::string w;
            while (words >> w) a.push_back(w);
        }
        fclose(f);
    }
    return a;
}

static void halt(const char *why) {
    printf("FATAL: %s\n", why);
    for (;;) {
        port_service();
        sleep_ms(10);
    }
}

int main(void) {
    frank_init(FW_NAME, FW_VERSION);
    port_console_init();
    frank_console_add("state", cmd_state, "OpenXcom's screens, the top one last");
    frank_console_add("where", cmd_where, "the game: master, date, funds, the battle's turn and units");
    frank_console_add("master", cmd_master, "xcom1|xcom2: switch to UFO or TFTD (reloads)");
    frank_console_add("save", cmd_save, "NAME: save the game (NAME.sav in /xcom/user/<master>/)");
    frank_console_add("load", cmd_load, "NAME: load NAME.sav");
    frank_console_add("walkto", cmd_walkto, "X Y Z: the selected soldier walks to that tile (battlescape)");
    frank_console_add("walkby", cmd_walkby, "DX DY: the selected soldier walks that far, to ground level");
    frank_console_add("clickufo", cmd_clickufo, "[N]: click the Nth UFO on the globe (geoscape)");

    /* the card first: frank-xcom.ini's clocks apply before the picture starts
     * (frank-idtech1's order), and the card is mounted again at the new ones */
    FRESULT fr = frank_sd_mount();
    if (fr == FR_OK && xcfg_boot()) fr = frank_sd_mount();
    if (fr != FR_OK) {
        /* the picture without the card, to say so; a card put in restarts the board */
        printf("sd: mount failed (%d)\n", (int)fr);
        frank_boot_ok();
        port_video_setup();
        frank_launch_core1(core1_main);
        xui::fatal_screen("NO SD CARD", "Put in the card with the /xcom folder", "(the games' files: see the README)", true);
    }
#if PICO_ON_DEVICE
    port_fs_init();
#endif
    port_video_setup();
    frank_launch_core1(core1_main);
    frank_input_init();
    port_audio_start(xcfg.audio == XCFG_AUDIO_I2S ? FRANK_AUDIO_I2S : FRANK_AUDIO_HDMI);
    xcfg_apply();

    /* loading feeds it from every file read (port_service) */
    frank_watchdog_start(8000);

    std::vector<std::string> args = make_args();
    std::vector<char *> argv;
    for (auto &s : args) argv.push_back(&s[0]);
    argv.push_back(nullptr);

    /* OpenXcom seeds its generator with time(0), 0 here (no clock): a
     * xorshift at 0 stays 0, every roll the first choice (every soldier one
     * name, every shot the same). The chip's own randomness instead. */
    uint64_t seed;
    do seed = get_rand_64(); while (!seed);
    RNG::setSeed(seed);
    srand((unsigned)(seed >> 32));

    Logger::reportingLevel() = LOG_INFO;
    try {
        if (!Options::init((int)args.size(), argv.data())) halt("Options::init");
        force_options();
        if (Options::verboseLogging) Logger::reportingLevel() = LOG_VERBOSE;
        frank_boot_ok();

        /* the welcome screen and the game selection: the chosen game is the
         * master OpenXcom loads (Options::refreshMods keeps the flags) */
        int last = -1;   /* the master options.cfg has on */
        for (auto &i : Options::mods)
            if (i.second && (i.first == "xcom1" || i.first == "xcom2")) last = i.first == "xcom2";
        const int chosen = xui::boot_select(last);
        if (chosen < 0)
            xui::fatal_screen("NO GAME FILES", "Neither /xcom/UFO nor /xcom/TFTD", "holds the game's files (see the README)", false);
        if (chosen >= 0) {
            const std::string master = chosen ? "xcom2" : "xcom1";
            bool found = false;
            for (auto &i : Options::mods) {
                if (i.first == "xcom1" || i.first == "xcom2") i.second = i.first == master;
                found |= i.first == master;
            }
            if (!found) Options::mods.insert(Options::mods.begin(), std::make_pair(master, true));
        }

        std::ostringstream title;
        title << "OpenXcom " << OPENXCOM_VERSION_SHORT << OPENXCOM_VERSION_GIT;
        Game *game = the_game = new Game(title.str());
        State::setGamePtr(game);
        xui::settings_attach(game);
        game->setState(new StartState);
        game->run();
        the_game = nullptr;
        delete game;
    } catch (const std::exception &e) {
        xui::fatal_screen("ERROR", e.what(), "The log: /xcom/user/openxcom.log", false);
    }
    printf("the game quit: restarting\n");
    frank_reboot_clean(false);
}
