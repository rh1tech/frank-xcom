// frank-xcom — xui's pages drawn on the Mac, from the games' files, to PNG.
// tools/xui_preview/build.sh DATA OUT: DATA holds UFO/, TFTD/, common/
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <string>
#include <vector>
#include "../../src/port/xui.h"
#include "../../openxcom/src/lodepng.h"

using namespace xui;

static void save(const Canvas &c, const Art &art, const std::string &path) {
    std::vector<unsigned char> rgb(W * H * 4 * 4);
    for (int y = 0; y < H * 2; y++)
        for (int x = 0; x < W * 2; x++) {
            const uint8_t p = c.px[(y / 2) * W + x / 2];
            unsigned char *o = &rgb[(y * W * 2 + x) * 4];
            o[0] = art.rgb[p][0]; o[1] = art.rgb[p][1]; o[2] = art.rgb[p][2]; o[3] = 255;
        }
    lodepng::encode(path, rgb, W * 2, H * 2);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: xui_preview DATA OUT\n"); return 1; }
    const std::string data = std::string(argv[1]) + "/", out = std::string(argv[2]) + "/";
    Art ufo, tftd;
    if (!load_art(ufo, data + "UFO/", false)) fprintf(stderr, "no UFO art\n");
    if (!load_art(tftd, data + "TFTD/", true)) fprintf(stderr, "no TFTD art\n");
    Font big, small;
    if (!load_font(big, data + "common/Language/FontBig.png", 16, 16, 0)) fprintf(stderr, "no big font\n");
    if (!load_font(small, data + "common/Language/FontSmall.png", 8, 9, -1)) fprintf(stderr, "no small font\n");
    Info info;
    info.version = "0.01"; info.board = "M2"; info.cpu = 504; info.psram = 168; info.flash = 126; info.video = "HDMI";
    info.has[0] = ufo.ok; info.has[1] = tftd.ok;
    static uint8_t px[W * H];
    Canvas c{px};
    draw_welcome(c, ufo, big, small, info, false);
    c.cursor(150, 120, ufo.cursor);
    save(c, ufo, out + "welcome.png");
    draw_select(c, ufo, big, small, info, 0, false, 3);
    c.cursor(200, 70, ufo.cursor);
    save(c, ufo, out + "select_ufo.png");
    draw_select(c, tftd, big, small, info, 1, false, 0);
    c.cursor(200, 112, tftd.cursor);
    save(c, tftd, out + "select_tftd.png");
    draw_welcome(c, tftd, big, small, info, true);
    save(c, tftd, out + "welcome_tftd.png");
    SettingsView v;
    v.game = "UFO: Enemy Unknown";
    const char *g[SET_GROUPS] = {"AUDIO", "CONTROLS", "DISPLAY", "SYSTEM"};
    const char *ac[SET_ACTIONS] = {"SAVE", "QUIT TO GAMES", "CLOSE"};
    for (int i = 0; i < SET_GROUPS; i++) v.groups[i] = g[i];
    for (int i = 0; i < SET_ACTIONS; i++) v.actions[i] = ac[i];
    const char *labels[] = {"Master volume", "Music volume", "Sound volume", "Interface volume", "Output", "Device"};
    const char *vals[] = {"16", "8", "12", "12", "Stereo", "HDMI"};
    int bars[] = {16, 8, 12, 12, 0, 0};
    v.nrows = 6;
    for (int i = 0; i < 6; i++) { v.label[i] = labels[i]; v.value[i] = vals[i]; v.bar[i] = bars[i]; v.bar_max[i] = bars[i] ? 16 : 0; }
    v.row = 1; v.in_rows = true;
    v.help = "The music.\nLeft/Right, or click the value";
    draw_settings(c, ufo, big, small, v);
    c.cursor(250, 60, ufo.cursor);
    save(c, ufo, out + "settings_ufo.png");
    v.game = "Terror From the Deep";
    draw_settings(c, tftd, big, small, v);
    draw_dialog(c, tftd, big, small, "QUIT", "Quit to the game selection?", "The game in progress is not saved.", "YES", "NO", -1);
    save(c, tftd, out + "settings_tftd_dialog.png");
    return 0;
}
