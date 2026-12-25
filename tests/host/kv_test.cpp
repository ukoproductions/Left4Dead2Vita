// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "kv.h"
#include "test.h"

TEST(parses_pairs_and_nested_blocks) {
    kv::Document d = kv::parse(
        "world\n{\n  \"id\" \"1\"\n  solid\n  {\n    \"id\" \"2\"\n  }\n  solid { \"id\" \"3\" }\n}\n");
    CHECK_EQ(d.root.children.size(), size_t(1));
    const kv::Node& w = d.root.children[0];
    CHECK(w.is_block);
    CHECK_EQ(w.key, std::string_view("world"));
    CHECK_EQ(w.get("id"), std::string_view("1"));
    CHECK_EQ(w.children.size(), size_t(3));
    CHECK_EQ(w.children[1].key, std::string_view("solid"));
    CHECK_EQ(w.children[2].get("id"), std::string_view("3"));
    CHECK_EQ(w.children[1].line, uint32_t(4));
    CHECK_EQ(d.node_count, size_t(6));
}

TEST(keeps_duplicate_keys_in_order) {
    kv::Document d = kv::parse("b { \"k\" \"1\" \"k\" \"2\" \"K\" \"3\" }");
    const kv::Node& b = d.root.children[0];
    CHECK_EQ(b.children.size(), size_t(3));
    CHECK_EQ(b.children[1].value, std::string_view("2"));
    CHECK_EQ(b.get("k"), std::string_view("1"));  // first match wins
}

TEST(case_insensitive_lookup) {
    kv::Document d = kv::parse("LightmappedGeneric { \"$baseTexture\" \"a/b\" }");
    CHECK_EQ(d.root.children[0].get("$basetexture"), std::string_view("a/b"));
    CHECK(d.root.find("lightmappedgeneric") != nullptr);
}

TEST(bare_tokens_comments_and_empty_values) {
    kv::Document d = kv::parse("// header comment\nroot // trailing\n{\n key value // c\n \"empty\" \"\"\n}\n");
    const kv::Node& r = d.root.children[0];
    CHECK_EQ(r.get("key"), std::string_view("value"));
    CHECK(r.find("empty") != nullptr);
    CHECK_EQ(r.get("empty", "x"), std::string_view(""));
}

TEST(values_keep_spaces_brackets_and_backslashes) {
    kv::Document d = kv::parse("s { \"uaxis\" \"[1 0 0 0] 0.25\" \"$basetexture\" \"metal\\drtrimc\" \"x\" \"a{b}c\" }");
    const kv::Node& s = d.root.children[0];
    CHECK_EQ(s.get("uaxis"), std::string_view("[1 0 0 0] 0.25"));
    CHECK_EQ(s.get("$basetexture"), std::string_view("metal\\drtrimc"));
    CHECK_EQ(s.get("x"), std::string_view("a{b}c"));
}

TEST(skips_platform_conditionals) {
    kv::Document d = kv::parse("m { \"$a\" \"1\" [$X360] \"$b\" \"2\" sub [!$X360] { \"c\" \"3\" } }");
    const kv::Node& m = d.root.children[0];
    CHECK_EQ(m.children.size(), size_t(3));
    CHECK_EQ(m.get("$b"), std::string_view("2"));
    CHECK(m.find("sub") && m.find("sub")->is_block);
}

TEST(multiline_quoted_value_counts_lines) {
    kv::Document d = kv::parse("a\n{\n \"k\" \"line1\nline2\"\n \"next\" \"v\"\n}");
    const kv::Node& a = d.root.children[0];
    CHECK_EQ(a.children[1].line, uint32_t(5));
}

TEST(utf8_bom_is_ignored) {
    kv::Document d = kv::parse("\xEF\xBB\xBFroot { }");
    CHECK_EQ(d.root.children[0].key, std::string_view("root"));
}

TEST(error_missing_close_brace_reports_open_line) {
    try {
        kv::parse("a\n{\n b\n {\n \"k\" \"v\"\n}\n");
        CHECK(false);
    } catch (const kv::ParseError& e) {
        CHECK_EQ(e.line, uint32_t(2));
    }
}

TEST(error_cases) {
    CHECK_THROWS(kv::parse("a { \"k\" \"unterminated }"));
    CHECK_THROWS(kv::parse("}"));
    CHECK_THROWS(kv::parse("a { { } }"));
    CHECK_THROWS(kv::parse("a { \"k\" }"));
    CHECK_THROWS(kv::parse("\"lonely\""));
    CHECK_THROWS(kv::parse_file("/nonexistent/file.vmf"));
}

TEST(views_survive_document_move) {
    kv::Document d = kv::parse("a { \"k\" \"v\" }");  // short text: would break with SSO std::string
    kv::Document moved = std::move(d);
    CHECK_EQ(moved.root.children[0].get("k"), std::string_view("v"));
}

TEST_MAIN()
