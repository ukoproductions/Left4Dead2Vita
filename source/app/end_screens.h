// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 the ends of a chapter and of a campaign, as the game draws them.
//
// The saferoom ([Bin] server.dll CChangeLevel / client.dll CTransitionStatsPanel, [Data]
// resource/ui/transitionstatssurvivor.res and transitionstatssurvivorhighlight.res): once
// every survivor is in and the door is shut, the players stop, the screen freezes and blurs
// in (cl_transition_blur_fade_time 2.0, the amount pow(f, 0.7)) behind the stats panel:
// a black header ("We're safe... for now.", "Loading: "<campaign>" - <next chapter>", the
// clock, Loading and the spinner), a black footer, and the chapter's highlight (GENERAL
// DEFENSE: each survivor's infected killed). The next chapter loads 0.5 + 8 s later
// (changelevel_pause_interval).
//
// The finale ([Bin] client.dll CStatsCrawl, [Data] scripts/stats_crawl.txt): the stats crawl
// (game/campaign_stats.h builds its lines) over a fade to black, the campaign's title image,
// then the vote to skip, then the main menu.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "../game/campaign_stats.h"
#include "../render/hud_draw.h"

namespace ends {

// [SDK] CScalableImagePanel: the texture's corners (src_corner texels) drawn draw_corner units square, its edges and
// middle stretched between them.
void scalable(unsigned tex, uint32_t tw, uint32_t th, float x, float y, float w, float h, float src_corner, float draw_corner, uint32_t rgba);

struct Art {
    // Fonts and images ([Data] as hudconv converts them); missing ones are logged and skipped.
    bool load(const char* data_dir);
    void release();
    // clientscheme.res ($X360): OuttroStatsCrawl 14 (uidefault), OuttroStatsCrawlUnderline 16
    // (defaultmedium), OuttroStatsCrawlTitles 18 (defaultlarge), InstructorTitle 18,
    // TransitionTitle 24 (frametitle), Default 14 (uidefault), DefaultLarge 18, DefaultMedium
    // 12 (client_defaultmedium), MainBold 20: the same face and sizes.
    render::HudFont crawl, underline, titles, instructor, transition, def, large, medium, mainbold;
    unsigned panel = 0;             // vgui/hud/scalablepanel_bgblack50_outlinegrey
    uint32_t panel_w = 0, panel_h = 0;
    unsigned splatter[6] = {};      // Splatter1..6
    std::vector<unsigned> spinner;  // common/l4d_spinner's frames
    render::HudIcons icons;         // clock_1, Stat_Most_*, icon_key_generic
    bool loaded = false;
};

// The frozen frame: the back buffer copied when the stats panel opens ([Data] the panel's
// "FreezeFrame_FullScreen", _rt_SmallFB0), and a quarter-size copy for the blur.
class FreezeFrame {
public:
    bool capture(int w, int h);
    // The frame, the small copy drawn over it at `blur` (0..1), full screen.
    void draw(float blur, int w, int h) const;
    void release();
    // v0.62.8: the next map is loading: only the small copy is kept (the blur is full by then).
    void release_full();
    bool ok() const { return tex_[0] != 0; }

private:
    unsigned fbo_[3] = {}, tex_[3] = {};
    int w_[3] = {}, h_[3] = {};
    unsigned blur_fbo_ = 0, blur_tex_ = 0;  // v0.62.8: the blur's other target
};

// v0.62.8 [Bin] client.dll's table of highlights (0x106eda18): the infected killed is put first,
// the rest keep the table's order between equal totals.
enum ChapterStat { kTankDamage, kMeleeKills, kWitchDamage, kInfectedKilled, kSpecialsKilled, kHeadshots, kChapterStats };
struct ChapterRow {
    std::string name;
    int32_t v[kChapterStats] = {};
};

struct TransitionView {
    std::string title, next_map, loading;
    struct Row {
        std::string name, score;
    };
    // v0.62.8 [Bin] the highlights in the order the panel shows them (client.dll 0x102e5390):
    // the infected killed first, then the others by the team's total, the most first; one
    // nobody scored in is left out (stats_show_empty 0). Each shows for
    // stats_highlight_interval (10 s), then they start again.
    struct Highlight {
        std::string title, sub, icon;
        std::vector<Row> rows;  // up to 4, the best first
    };
    std::vector<Highlight> highlights;
    double time = 0;        // seconds, for the spinner and the highlight
};
// The highlights in the panel's order; `loc` looks up a "#token".
std::vector<TransitionView::Highlight> chapter_highlights(const std::vector<ChapterRow>& team, const std::function<std::string(const char*)>& loc);
void draw_transition(Art& a, const TransitionView& v, int w, int h);

// The stats crawl's state ([Bin] CStatsCrawl). Times are real seconds.
class Crawl {
public:
    void start(std::vector<cstats::Line> lines, const cstats::Params& p, unsigned title_image, uint32_t image_w, uint32_t image_h,
               const Art& a, int screen_h);
    // Advances; false once it has faded out (or was skipped).
    bool update(float dt, bool skip_pressed);
    void draw(Art& a, int w, int h, const std::string& skip_text) const;
    bool active() const { return active_; }
    void stop() { active_ = false; }

private:
    float line_height(const Art& a, cstats::Line::Font f) const;
    const render::HudFont& font(const Art& a, cstats::Line::Font f) const;
    std::vector<cstats::Line> lines_;
    std::vector<float> y_;  // each line's top at scroll 0 (rows: the first row's)
    cstats::Params p_;
    unsigned image_ = 0;
    uint32_t image_w_ = 0, image_h_ = 0;
    float t_ = 0, scroll_ = 0, content_ = 0, stop_at_ = 0, hold_ = 0, alpha_ = 255.f;
    float scale_ = 1.f;
    bool active_ = false, stopped_ = false;
};

}  // namespace ends
