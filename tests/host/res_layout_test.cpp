// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "res_layout.h"

#include <string.h>

#include "test.h"

namespace {
const char kPanel[] =
    "\"Resource/UI/Test.res\"\n{\n"
    "  \"Back\" { \"ControlName\" \"ScalableImagePanel\" \"xpos\" \"2\" \"ypos\" \"29\" \"wide\" \"f10\" \"tall\" \"42\" \"zpos\" \"-1\"\n"
    "    \"image\" \"../vgui/hud/ScalablePanel_bgMidGrey_glow\" \"src_corner_height\" \"16\" \"draw_corner_height\" \"8\" }\n"
    "  // a comment { \"\n"
    "  \"Digits\" { \"ControlName\" \"Label\" \"xpos\" \"c-20\" \"ypos\" \"r30\" \"ypos\" \"5\" [$X360] \"ypos\" \"7\" [$WIN32]\n"
    "    \"wide\" \"150\" \"tall\" \"28\" \"labelText\" \"07:89\" \"textAlignment\" \"south-east\" \"fgcolor_override\" \"MediumGray\"\n"
    "    \"if_split_screen_active\" { \"ypos\" \"99\" \"Inner\" { \"xpos\" \"1\" } } }\n"
    "  \"Hidden\" [$WIN32] { \"ControlName\" \"Label\" \"xpos\" \"3\" }\n"
    "  \"Name\" { \"ControlName\" \"Label\" \"xpos\" \"2\" \"ypos\" \"1\" \"wide\" \"50\" \"pin_to_sibling\" \"Digits\" \"pin_corner_to_sibling\" \"0\" "
    "\"pin_to_sibling_corner\" \"1\" }\n"
    "  \"Group\" { \"ControlName\" \"EditablePanel\" \"xpos\" \"10\" \"ypos\" \"20\" \"wide\" \"100\" \"tall\" \"40\" \"zpos\" \"5\" \"visible\" \"0\"\n"
    "    \"Child\" { \"ControlName\" \"ImagePanel\" \"xpos\" \"r10\" \"ypos\" \"c0\" \"zpos\" \"-3\" \"fillcolor\" \"1 2 3 4\" \"image\" \"HUD\\PZ_charge_meter\" } }\n"
    "}\n";
}  // namespace

TEST(res_layout_reads_a_panel) {
    res::Layout l;
    CHECK(res::parse(kPanel, strlen(kPanel), 440, 100, &l));
    CHECK(l.controls.size() == 5);
    CHECK(l.find("Hidden") == -1);
    CHECK(l.find("Inner") == -1);
    const res::Control& b = l.controls[static_cast<size_t>(l.find("back"))];
    CHECK(b.w == 430 && b.h == 42 && b.src_corner == 16 && b.draw_corner == 8);
    CHECK(b.image == "vgui/hud/scalablepanel_bgmidgrey_glow");
    const res::Control& d = l.controls[static_cast<size_t>(l.find("Digits"))];
    CHECK(d.x == 200 && d.y == 5 && d.text == "07:89");
    CHECK(d.align == res::Align::SouthEast && d.has_color && d.color == 0x919191FFu);
    const int c = l.find("Child");
    const res::Control& ch = l.controls[static_cast<size_t>(c)];
    CHECK(ch.color == 0x01020304u && ch.image == "vgui/hud/pz_charge_meter");
    float x, y;
    l.place(c, &x, &y);
    CHECK(x == 10 + 90 && y == 20 + 20);
    l.place(l.find("Name"), &x, &y);
    CHECK(x == 200 + 150 + 2 && y == 5 + 1);
    // the background first, the group's child inside the group, which lies over all else
    CHECK(l.order.front() == l.find("Back"));
    CHECK(l.order.back() == c);
}

TEST(res_layout_conditions) {
    auto on = [](const char* s) { return res::condition(s, strlen(s)); };
    CHECK(on("[$X360"));
    CHECK(!on("[$WIN32"));
    CHECK(on("[!$WIN32"));
    CHECK(!on("[($WIN32 && $WIN32HIDEF) || ($X360 && ($X360WIDE && $X360HIDEF))"));
    CHECK(on("[($WIN32 && !$WIN32HIDEF) || ($X360 && !($X360WIDE && $X360HIDEF))"));
    CHECK(on("["));
}

TEST(res_layout_broken_text_ends) {
    res::Layout l;
    const size_t n = strlen(kPanel);
    for (size_t cut = 0; cut < n; ++cut) res::parse(kPanel, cut, 440, 100, &l);
    std::string deep = "a {";
    for (int i = 0; i < 4000; ++i) deep += " b {";
    res::parse(deep.c_str(), deep.size(), 1, 1, &l);
    CHECK(l.controls.size() <= 256);
    // two that hold on to each other
    const char loop[] = "a { \"p\" { \"xpos\" \"1\" \"pin_to_sibling\" \"q\" } \"q\" { \"xpos\" \"1\" \"pin_to_sibling\" \"p\" } }";
    CHECK(res::parse(loop, strlen(loop), 1, 1, &l));
    float x, y;
    l.place(0, &x, &y);
    CHECK(x < 100);
}

TEST_MAIN()
