// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 the saferoom stats panel and the finale's stats crawl (see end_screens.h).
#include "end_screens.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

#include <algorithm>

#include "../platform/log.h"
#include "../render/texture_cache.h"

namespace ends {

namespace {

// [SDK vgui] proportional units: 640x480 scaled by the screen height / 480.
struct Layout {
    float s, w, h;
    float x(float u) const { return u * s; }
    float c(float u) const { return w * 0.5f + u * s; }  // "c-211"
    float r(float u) const { return w - u * s; }         // "r45"
    float rb(float u) const { return h - u * s; }        // ypos "r90"
};

uint32_t with_alpha(uint32_t rgba, float a) {
    const float k = a < 0 ? 0 : a > 1 ? 1 : a;
    return (rgba & 0xFFFFFF00u) | static_cast<uint32_t>((rgba & 0xFFu) * k + 0.5f);
}

void text_right(const render::HudFont& f, float right, float y, uint32_t c, const char* s) {
    render::hud_text(f, roundf(right - f.width(s)), roundf(y), c, s, false);
}
void text_centre(const render::HudFont& f, float cx, float y, uint32_t c, const char* s) {
    render::hud_text(f, roundf(cx - f.width(s) * 0.5f), roundf(y), c, s, false);
}

unsigned load_tex(const char* dir, const char* name, uint32_t* w = nullptr, uint32_t* h = nullptr) {
    const unsigned t = render::acquire_vtex(dir, name, render::TexFilter::Bilinear, nullptr, nullptr, w, h, nullptr, true);
    if (!t) LOGI("end screens: %s not converted (run hudconv)", name);
    return t;
}

}  // namespace

// [SDK] CScalableImagePanel: the texture's corners (src_corner texels) drawn draw_corner units
// square, its edges and middle stretched between them.
void scalable(unsigned tex, uint32_t tw, uint32_t th, float x, float y, float w, float h, float src_corner, float draw_corner, uint32_t rgba) {
    if (!tex || !tw || !th) return;
    const float cu = src_corner / static_cast<float>(tw), cv = src_corner / static_cast<float>(th);
    const float xs[4] = {x, x + draw_corner, x + w - draw_corner, x + w};
    const float ys[4] = {y, y + draw_corner, y + h - draw_corner, y + h};
    const float us[4] = {0, cu, 1.f - cu, 1.f};
    const float vs[4] = {0, cv, 1.f - cv, 1.f};
    for (int j = 0; j < 3; ++j)
        for (int i = 0; i < 3; ++i)
            render::hud_image(tex, xs[i], ys[j], xs[i + 1] - xs[i], ys[j + 1] - ys[j], us[i], vs[j], us[i + 1], vs[j + 1], rgba);
}

bool Art::load(const char* dir) {
    if (loaded) return true;
    struct F {
        render::HudFont* f;
        const char* name;
    } fonts[] = {{&crawl, "uidefault"},      {&underline, "defaultmedium"}, {&titles, "defaultlarge"},
                 {&instructor, "instructortitle"}, {&transition, "frametitle"}, {&def, "uidefault"},
                 {&large, "defaultlarge"},   {&medium, "client_defaultmedium"}, {&mainbold, "mainbold"}};
    for (const F& f : fonts)
        if (!f.f->ok() && !render::hud_load_font(dir, f.name, f.f)) LOGI("end screens: font %s not converted (run hudconv)", f.name);
    if (!medium.ok()) render::hud_load_font(dir, "uidefault", &medium);  // until hudconv is rerun
    panel = load_tex(dir, "vgui/hud/scalablepanel_bgblack50_outlinegrey", &panel_w, &panel_h);
    static const char* const kSplat[6] = {"vgui/hud/splatter1", "vgui/hud/splatter2", "vgui/hud/splatter3",
                                          "vgui/hud/splatter_corner_upper_right", "vgui/hud/splatter_vertical_right",
                                          "vgui/hud/splatter_horizontal_bottom"};
    for (int i = 0; i < 6; ++i) splatter[i] = load_tex(dir, kSplat[i]);
    for (int f = 0; f < 64; ++f) {
        char sn[48];
        snprintf(sn, sizeof sn, "vgui/l4d_spinner_%d", f);
        const unsigned t = render::acquire_vtex(dir, sn, render::TexFilter::Bilinear);
        if (!t) break;
        spinner.push_back(t);
    }
    icons.load(dir);
    loaded = true;
    return true;
}

void Art::release() {
    if (panel) render::release_vtex(panel);
    for (unsigned& t : splatter)
        if (t) render::release_vtex(t);
    for (unsigned t : spinner) render::release_vtex(t);
    spinner.clear();
    panel = 0;
    for (unsigned& t : splatter) t = 0;
}

// ---- the frozen frame -------------------------------------------------------------------

bool FreezeFrame::capture(int w, int h) {
    // [Data] _rt_FullFrameFB and _rt_SmallFB0 (a quarter of each side: the Source engine's
    // small framebuffer). [vitaGL source] glBlitFramebuffer reads the back buffer (read
    // framebuffer 0) on the GPU with LINEAR filtering; the half step keeps the quarter smooth.
    const int ws[3] = {w, w / 2, w / 4}, hs[3] = {h, h / 2, h / 4};
    for (int i = 0; i < 3; ++i) {
        if (!tex_[i]) {
            glGenTextures(1, &tex_[i]);
            glBindTexture(GL_TEXTURE_2D, tex_[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ws[i], hs[i], 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &fbo_[i]);
            glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
            w_[i] = ws[i];
            h_[i] = hs[i];
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_[0]);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w_[0], h_[0], GL_COLOR_BUFFER_BIT, GL_NEAREST);
    for (int i = 1; i < 3; ++i) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_[i - 1]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo_[i]);
        glBlitFramebuffer(0, 0, w_[i - 1], h_[i - 1], 0, 0, w_[i], h_[i], GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    // v0.62.8 [SDK] the blur: BlurFilterX then BlurFilterY over the quarter-size frame (their 13
    // taps and weights, stdshaders/BlurFilterX.cpp and BlurFilter_ps2x.fxc), each tap added.
    if (!blur_tex_) {
        glGenTextures(1, &blur_tex_);
        glBindTexture(GL_TEXTURE_2D, blur_tex_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ws[2], hs[2], 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &blur_fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, blur_fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blur_tex_, 0);
    }
    static const float kOff[7] = {0.f, 1.3366f, 3.4295f, 5.4264f, 7.4359f, 9.4436f, 11.4401f};
    // .2013 .2185 .0821 .0461 .0262 .0162 .0102 in 255ths, the centre rounded so they add to 1.
    static const uint32_t kWeight[7] = {49, 56, 21, 12, 7, 4, 3};
    const float sw = static_cast<float>(ws[2]), sh = static_cast<float>(hs[2]);
    for (int pass = 0; pass < 2; ++pass) {
        glBindFramebuffer(GL_FRAMEBUFFER, pass == 0 ? blur_fbo_ : fbo_[2]);
        glViewport(0, 0, ws[2], hs[2]);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        render::hud_begin(ws[2], hs[2]);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int t = -6; t <= 6; ++t) {
            const float o = t < 0 ? -kOff[-t] : kOff[t];
            const float du = pass == 0 ? o / sw : 0.f, dv = pass == 1 ? o / sh : 0.f;
            const uint32_t k = kWeight[t < 0 ? -t : t];
            render::hud_image(pass == 0 ? tex_[2] : blur_tex_, 0, 0, sw, sh, du, 1.f + dv, 1.f + du, dv, k << 24 | k << 16 | k << 8 | 0xFFu);
        }
        render::hud_end();
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, w, h);
    LOGI("end screens: froze the frame (%dx%d, small %dx%d)", w_[0], h_[0], w_[2], h_[2]);
    return true;
}

void FreezeFrame::draw(float blur, int w, int h) const {
    if (!tex_[2]) return;
    // A framebuffer's texture has its first row at the bottom (GL): drawn with v flipped.
    const float W = static_cast<float>(w), H = static_cast<float>(h);
    render::hud_image(tex_[0], 0, 0, W, H, 0, 1, 1, 0, 0xFFFFFFFFu);
    const float b = blur < 0 ? 0 : blur > 1 ? 1 : blur;
    if (b > 0) render::hud_image(tex_[2], 0, 0, W, H, 0, 1, 1, 0, with_alpha(0xFFFFFFFFu, b));
}

void FreezeFrame::release_full() {
    for (int i = 0; i < 2; ++i) {
        if (fbo_[i]) glDeleteFramebuffers(1, &fbo_[i]);
        if (tex_[i]) glDeleteTextures(1, &tex_[i]);
        fbo_[i] = tex_[i] = 0;
    }
}

void FreezeFrame::release() {
    if (blur_fbo_) glDeleteFramebuffers(1, &blur_fbo_);
    if (blur_tex_) glDeleteTextures(1, &blur_tex_);
    blur_fbo_ = blur_tex_ = 0;
    for (int i = 0; i < 3; ++i) {
        if (fbo_[i]) glDeleteFramebuffers(1, &fbo_[i]);
        if (tex_[i]) glDeleteTextures(1, &tex_[i]);
        fbo_[i] = tex_[i] = 0;
    }
}

// ---- the saferoom panel -----------------------------------------------------------------

std::vector<TransitionView::Highlight> chapter_highlights(const std::vector<ChapterRow>& team, const std::function<std::string(const char*)>& loc) {
    static const struct {
        const char *token, *icon;
    } kTable[kChapterStats] = {{"#L4D_Highlight_MostDamageToTank", "Stat_Most_Tank_Dmg"},
                               {"#L4D_Highlight_MostMeleeKills", "Stat_Most_Melee_Kills"},
                               {"#L4D_Highlight_MostDamageToWitch", "Stat_Most_Witch_Dmg"},
                               {"#L4D_Highlight_MostInfectedKilled", "Stat_Most_Infected_Kills"},
                               {"#L4D_Highlight_MostSpecialsKilled", "Stat_Most_Special_Kills"},
                               {"#L4D_Highlight_MostHeadshots", "Stat_Most_Headshots"}};
    std::vector<std::pair<int64_t, int>> order;
    for (int s = 0; s < kChapterStats; ++s) {
        if (s == kInfectedKilled) continue;
        int64_t sum = 0;
        bool any = false;
        for (const ChapterRow& r : team) {
            sum += r.v[s];
            any = any || r.v[s] > 0;
        }
        if (any) order.push_back({sum, s});
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    order.insert(order.begin(), {0, kInfectedKilled});
    std::vector<TransitionView::Highlight> out;
    for (const auto& o : order) {
        TransitionView::Highlight h;
        h.title = loc(kTable[o.second].token);
        h.sub = loc((std::string(kTable[o.second].token) + "_Desc").c_str());
        h.icon = kTable[o.second].icon;
        std::vector<const ChapterRow*> by;
        for (const ChapterRow& r : team) by.push_back(&r);
        std::stable_sort(by.begin(), by.end(), [&](const ChapterRow* x, const ChapterRow* y) { return x->v[o.second] > y->v[o.second]; });
        for (const ChapterRow* r : by) h.rows.push_back({r->name, std::to_string(r->v[o.second])});
        out.push_back(h);
    }
    return out;
}

void draw_transition(Art& a, const TransitionView& v, int sw, int sh) {
    const Layout L{static_cast<float>(sh) / 480.f, static_cast<float>(sw), static_cast<float>(sh)};
    const uint32_t kWhite = 0xFFFFFFFFu, kMediumGray = 0x919191FFu, kBorder = 0x646464FFu, kFg = 0xC0C0C0FFu;
    // HeaderBackground / HeaderBorder, FooterBackground / FooterBorder ($X360 rows).
    render::hud_rect(0, 0, L.w, L.x(80), 0x000000FFu);
    render::hud_rect(0, L.x(80), L.w, L.x(1) < 1 ? 1 : L.x(1), kBorder);
    render::hud_rect(0, L.rb(90), L.w, L.h - L.rb(90), 0x000000FFu);
    render::hud_rect(0, L.rb(90), L.w, L.x(1) < 1 ? 1 : L.x(1), kBorder);
    // ClockIcon (clock_1), WorkingAnim, LoadingText, CheckpointCleared, NextMap.
    render::HudIcon clock;
    if (a.icons.find("clock_1", &clock)) render::hud_icon(clock, L.x(10), L.x(15), L.x(24), L.x(24), kWhite);
    if (!a.spinner.empty()) {
        const size_t f = static_cast<size_t>(v.time * 10.0) % a.spinner.size();  // [SDK] 10 Hz
        render::hud_image(a.spinner[f], L.r(45), L.x(10), L.x(40), L.x(40), 0, 0, 1, 1, kWhite);
    }
    if (a.large.ok()) text_right(a.large, L.r(250) + L.x(200), L.x(20) + (L.x(20) - a.large.h.cell) * 0.5f, kFg, v.loading.c_str());
    if (a.transition.ok()) render::hud_text(a.transition, roundf(L.x(45)), roundf(L.x(15)), kWhite, v.title.c_str(), false);
    if (a.def.ok()) render::hud_text(a.def, roundf(L.x(45)), roundf(L.x(40) + L.x(12) - a.def.h.cell), kMediumGray, v.next_map.c_str(), false);

    // SurvivorHighlightStatsPanel at c-211, 122.
    const float ox = L.c(-211), oy = L.x(122);
    auto X = [&](float u) { return ox + L.x(u); };
    auto Y = [&](float u) { return oy + L.x(u); };
    // Splatters (zpos under the panel): [Data] positions and sizes.
    static const float kSp[6][4] = {{35, 10, 100, 60}, {30, 80, 80, 80}, {71, 95, 80, 80}, {308, -8, 80, 80}, {369, 76, 40, 80}, {193, 153, 110, 30}};
    for (int i = 0; i < 6; ++i)
        if (a.splatter[i]) render::hud_image(a.splatter[i], X(kSp[i][0]), Y(kSp[i][1]), L.x(kSp[i][2]), L.x(kSp[i][3]), 0, 0, 1, 1, kWhite);
    // BackgroundFill 0 0 0 235, BackgroundImage (drawcolor 255 64 64 255, src_corner 16, draw_corner 3).
    render::hud_rect(X(55), Y(29), L.x(315), L.x(125), 0x000000EBu);
    scalable(a.panel, a.panel_w, a.panel_h, X(55), Y(29), L.x(315), L.x(125), 16.f, L.x(3), 0xFF4040FFu);
    // SurvivorStatsCategoryImage, Title (MainBold), SubTitle (DefaultMedium), DividerHorizontal.
    render::HudIcon cat;
    static const TransitionView::Highlight kNone;
    const size_t shown = v.highlights.empty() || v.time < 0 ? 0 : static_cast<size_t>(v.time / 10.0) % v.highlights.size();
    const TransitionView::Highlight& hl = v.highlights.empty() ? kNone : v.highlights[shown];
    if (!hl.icon.empty() && a.icons.find(hl.icon.c_str(), &cat)) render::hud_icon(cat, X(56), Y(67), L.x(86), L.x(86), kWhite);
    if (a.mainbold.ok()) render::hud_text(a.mainbold, roundf(X(62)), roundf(Y(32)), kFg, hl.title.c_str(), false);
    if (a.medium.ok()) render::hud_text(a.medium, roundf(X(62)), roundf(Y(51)), kFg, hl.sub.c_str(), false);
    render::hud_rect(X(55), Y(66), L.x(315), L.x(1) < 1 ? 1 : L.x(1), 0x636363FFu);
    // The rows: Survivor1..4 at y 71 + 20 n; rows 2-4 on their background (64 64 64 140); row 1
    // in 238 230 142.
    for (size_t i = 0; i < hl.rows.size() && i < 4; ++i) {
        const float ry = 71.f + 20.f * static_cast<float>(i);
        if (i > 0) render::hud_rect(X(142), Y(ry), L.x(227), L.x(18), 0x4040408Cu);
        const uint32_t col = i == 0 ? 0xEEE68EFFu : kFg;
        if (!a.medium.ok()) continue;
        const float ty = Y(ry) + (L.x(18) - a.medium.h.cell) * 0.5f;
        render::hud_text(a.medium, roundf(X(149)), roundf(ty), col, hl.rows[i].name.c_str(), false);
        text_right(a.medium, X(311) + L.x(50), ty, col, hl.rows[i].score.c_str());
    }
}

// ---- the stats crawl --------------------------------------------------------------------

const render::HudFont& Crawl::font(const Art& a, cstats::Line::Font f) const {
    switch (f) {
        case cstats::Line::Titles: return a.titles;
        case cstats::Line::Underline: return a.underline;
        case cstats::Line::Title: return a.instructor;
        default: return a.crawl;
    }
}

float Crawl::line_height(const Art& a, cstats::Line::Font f) const { return font(a, f).h.cell + p_.separation * scale_; }

void Crawl::start(std::vector<cstats::Line> lines, const cstats::Params& p, unsigned title_image, uint32_t image_w, uint32_t image_h,
                  const Art& a, int screen_h) {
    lines_ = std::move(lines);
    p_ = p;
    image_ = title_image;
    image_w_ = image_w;
    image_h_ = image_h;
    scale_ = static_cast<float>(screen_h) / 480.f;
    // [Bin] each line below the last (font tall + separation); a statblock's rows a line each,
    // its title beside the first.
    y_.clear();
    float y = 0;
    for (const cstats::Line& l : lines_) {
        y_.push_back(y);
        if (l.title) continue;
        const size_t n = l.rows.empty() ? 1 : l.rows.size();
        y += line_height(a, l.font) * static_cast<float>(n);
    }
    content_ = y;
    // [Bin] the crawl stops when its last line's middle reaches the screen's middle.
    stop_at_ = 0;
    for (size_t i = lines_.size(); i-- > 0;) {
        if (lines_[i].title) continue;
        const size_t n = lines_[i].rows.empty() ? 1 : lines_[i].rows.size();
        stop_at_ = static_cast<float>(screen_h) * 0.5f + y_[i] + line_height(a, lines_[i].font) * static_cast<float>(n) * 0.5f;
        break;
    }
    t_ = scroll_ = hold_ = 0;
    alpha_ = 255.f;
    stopped_ = false;
    active_ = true;
}

bool Crawl::update(float dt, bool skip) {
    if (!active_) return false;
    t_ += dt;
    if (skip && t_ >= p_.skippable) {  // [Bin] the vote to skip (one player: it passes)
        active_ = false;
        return false;
    }
    const float st = t_ - p_.scroll_delay;
    if (st > 0 && !stopped_) {
        // [Bin] the whole height over scrolltime, eased in over the first 2 s.
        const float ramp = st * 0.5f > 1.f ? 1.f : st * 0.5f;
        scroll_ += (content_ / (p_.scroll_time > 0 ? p_.scroll_time : 1.f)) * ramp * dt;
    }
    if (!stopped_ && scroll_ >= stop_at_) {
        scroll_ = stop_at_;
        stopped_ = true;
    }
    if (stopped_) {
        hold_ += dt;
        if (hold_ > 5.f) alpha_ -= p_.scroll_time * 2.f * dt;  // [Bin] after 5 s, the fade
        if (alpha_ <= 0) {
            active_ = false;
            return false;
        }
    }
    return true;
}

void Crawl::draw(Art& a, int sw, int sh, const std::string& skip_text) const {
    if (!active_) return;
    const float W = static_cast<float>(sw), H = static_cast<float>(sh);
    const float k = alpha_ / 255.f;
    // [Bin] the background: to black over backgroundfadeintime.
    const float bg = p_.background_fade_in > 0 ? t_ / p_.background_fade_in : 1.f;
    render::hud_rect(0, 0, W, H, with_alpha(0x000000FFu, bg > 1 ? 1 : bg));
    // The title image: from titlefadestarttime, in, held, out; centred, at most 0.8 of the
    // screen's width.
    if (image_ && image_w_ && image_h_) {
        const float t0 = p_.title_fade_start, t1 = t0 + p_.title_fade_in, t2 = t1 + p_.title_visible, t3 = t2 + p_.title_fade_out;
        float ia = 0;
        if (t_ >= t0 && t_ < t1) ia = (t_ - t0) / (p_.title_fade_in > 0 ? p_.title_fade_in : 1.f);
        else if (t_ >= t1 && t_ < t2) ia = 1.f;
        else if (t_ >= t2 && t_ < t3) ia = 1.f - (t_ - t2) / (p_.title_fade_out > 0 ? p_.title_fade_out : 1.f);
        ia *= p_.max_title_alpha / 255.f;
        if (ia > 0) {
            float iw = static_cast<float>(image_w_) * scale_, ih = static_cast<float>(image_h_) * scale_;
            if (iw > W * 0.8f) {
                ih *= W * 0.8f / iw;
                iw = W * 0.8f;
            }
            render::hud_image(image_, (W - iw) * 0.5f, (H - ih) * 0.5f, iw, ih, 0, 0, 1, 1, with_alpha(0xFFFFFFFFu, ia * k));
        }
    }
    const float cx = W * 0.5f, gap = 8.f * scale_;
    // The title block ("The Survivors have escaped!", or in memory of whom): in the middle of the screen,
    // the names from one and a half lines below the first; and up it goes with the rest. [Bin] client.dll
    // 0x102c2bc0, 0x102c1b40. (Until v1.0.1 it was gone as soon as the crawl moved.)
    {
        int n = 0;
        for (const cstats::Line& l : lines_) n += l.title ? 1 : 0;
        const float lh = a.instructor.h.cell;
        float y = (H - static_cast<float>(n) * lh) * 0.5f - scroll_, step = lh * 1.5f;
        for (const cstats::Line& l : lines_) {
            if (!l.title) continue;
            if (y >= -lh && y <= H) text_centre(a.instructor, cx, y, with_alpha(p_.text_rgba, k), l.a.c_str());
            y += step;
            step = lh;
        }
    }
    // The crawl: from the bottom of the screen, up by the scroll.
    for (size_t i = 0; i < lines_.size(); ++i) {
        const cstats::Line& l = lines_[i];
        if (l.title) continue;
        const render::HudFont& f = font(a, l.font);
        if (!f.ok()) continue;
        const float lh = line_height(a, l.font);
        const float y = H + y_[i] - scroll_;
        const size_t rows = l.rows.empty() ? 1 : l.rows.size();
        if (y > H || y + lh * static_cast<float>(rows) < 0) continue;
        const uint32_t col = with_alpha(p_.text_rgba, k);
        if (l.rows.empty()) {
            if (l.b.empty()) text_centre(f, cx, y, col, l.a.c_str());
            else {
                text_right(f, cx - gap, y, col, l.a.c_str());
                render::hud_text(f, roundf(cx + gap), roundf(y), col, l.b.c_str(), false);
            }
            continue;
        }
        // [Bin] a statblock: its title left of the centre; each row's value right-aligned at
        // centre + 8 + the widest value, its name 8 beyond.
        float maxw = 0;
        for (const cstats::Line::Row& r : l.rows) maxw = fmaxf(maxw, f.width(r.value.c_str()));
        text_right(f, cx - gap, y, col, l.a.c_str());
        for (size_t r = 0; r < l.rows.size(); ++r) {
            const float ry = y + lh * static_cast<float>(r);
            const uint32_t rc = with_alpha(l.rows[r].local ? p_.local_rgba : p_.text_rgba, k);
            text_right(f, cx + gap + maxw, ry, rc, l.rows[r].value.c_str());
            render::hud_text(f, roundf(cx + gap * 2.f + maxw), roundf(ry), rc, l.rows[r].name.c_str(), false);
        }
    }
    // The vote to skip ([Data] hudlayout.res StatsCrawl $X360: skip_legend_inset 70, 55;
    // SkipLabelFont DefaultLarge). [Ours] the button: the Vita's CROSS on the instructor's key
    // cap, as the hints draw it (the game's button font is not converted).
    if (t_ >= p_.skippable && a.large.ok() && !skip_text.empty()) {
        const float lx = W - 70.f * scale_, ly = H - 55.f * scale_;
        const float tw = a.large.width(skip_text.c_str());
        const float ks = a.large.h.cell * 1.2f;
        render::hud_text(a.large, roundf(lx - tw), roundf(ly - a.large.h.cell * 0.5f), with_alpha(0xFFFFFFFFu, k), skip_text.c_str(), true);
        render::HudIcon key;
        if (a.icons.find("icon_key_generic", &key)) {
            const float kx = lx - tw - ks - 6.f, ky = ly - ks * 0.5f;
            render::hud_icon(key, kx, ky, ks, ks, with_alpha(0xFFFFFFFFu, k));
            text_centre(a.large, kx + ks * 0.5f, ky + (ks - a.large.h.cell) * 0.5f, with_alpha(0x000000FFu, k), "X");
        }
    }
}

}  // namespace ends
