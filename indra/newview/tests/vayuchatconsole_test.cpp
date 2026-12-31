/**
 * @file vayuchatconsole_test.cpp
 * @brief Unit tests for VayuChatConsoleModel layout, timing, UTF-8 prefix, and visibility logic
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2026, Vayu Viewer Project.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 * $/LicenseInfo$
 */

#include "linden_common.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "../vayuchatconsolemodel.h"

TEST_CASE("vayuchatconsole: computeConsoleRect full width and toolbar insets", "[vayuchatconsole]")
{
    VayuChatConsoleModel::RectInputs in;
    in.mWindowWidth       = 1920;
    in.mWindowHeight      = 1080;
    in.mBottomPad         = 64;
    in.mLeftToolbarWidth  = 48;
    in.mRightToolbarWidth = 36;
    in.mChatFullWidth     = true;
    in.mNearbyToastWidth  = 500;

    const LLRect rect = VayuChatConsoleModel::computeConsoleRect(in);
    CHECK(rect.mLeft == 72);    // 24 + 48
    CHECK(rect.mRight == 1874); // 1920 - 10 - 36
    CHECK(rect.mBottom == 64);
    CHECK(rect.mTop == 1056); // 1080 - 24
}

TEST_CASE("vayuchatconsole: computeConsoleRect narrow width modes", "[vayuchatconsole]")
{
    VayuChatConsoleModel::RectInputs in;
    in.mWindowWidth       = 1200;
    in.mWindowHeight      = 800;
    in.mBottomPad         = 50;
    in.mLeftToolbarWidth  = 40;
    in.mRightToolbarWidth = 20;
    in.mChatFullWidth     = false;

    SECTION("NearbyToastWidth == 0 uses two-thirds of window width")
    {
        in.mNearbyToastWidth = 0;
        const LLRect rect    = VayuChatConsoleModel::computeConsoleRect(in);
        CHECK(rect.mLeft == 64);
        CHECK(rect.mRight == 864); // 64 + 800
    }

    SECTION("explicit NearbyToastWidth honors value with 400px floor")
    {
        in.mNearbyToastWidth = 520;
        CHECK(VayuChatConsoleModel::computeConsoleRect(in).mRight == 584); // 64 + 520

        in.mNearbyToastWidth = 250;
        CHECK(VayuChatConsoleModel::computeConsoleRect(in).mRight == 464); // 64 + 400
    }

    SECTION("tiny window clamps to minimum dimensions")
    {
        in.mWindowWidth       = 100;
        in.mWindowHeight      = 60;
        in.mBottomPad         = 50;
        in.mLeftToolbarWidth  = 40;
        in.mRightToolbarWidth = 40;
        const LLRect rect     = VayuChatConsoleModel::computeConsoleRect(in);
        CHECK(rect.getWidth() == 50);
        CHECK(rect.getHeight() == 40);
    }
}

TEST_CASE("vayuchatconsole: formatGroupPrefix handles full, disabled, and UTF-8 truncation", "[vayuchatconsole]")
{
    CHECK(VayuChatConsoleModel::formatGroupPrefix("Builders", 0).empty());
    CHECK(VayuChatConsoleModel::formatGroupPrefix("", -1).empty());
    CHECK(VayuChatConsoleModel::formatGroupPrefix("Builders", -1) == "[Builders] ");

    // "Café ☕ Builders" has codepoints: C, a, f, é(2B), ' ', ☕(3B), ' ', B...
    const std::string utf8_group = "Caf\xC3\xA9 \xE2\x98\x95 Builders";
    CHECK(VayuChatConsoleModel::formatGroupPrefix(utf8_group, 4) == "[Caf\xC3\xA9] ");
    CHECK(VayuChatConsoleModel::formatGroupPrefix(utf8_group, 6) == "[Caf\xC3\xA9 \xE2\x98\x95] ");
    CHECK(VayuChatConsoleModel::formatGroupPrefix(utf8_group, 63) == "[" + utf8_group + "] ");
}

TEST_CASE("vayuchatconsole: computeAlpha curve and edge cases", "[vayuchatconsole]")
{
    CHECK(VayuChatConsoleModel::computeAlpha(0.0, 20.0, 2.0) == Catch::Approx(1.0f));
    CHECK(VayuChatConsoleModel::computeAlpha(18.0, 20.0, 2.0) == Catch::Approx(1.0f));
    CHECK(VayuChatConsoleModel::computeAlpha(19.0, 20.0, 2.0) == Catch::Approx(0.5f));
    CHECK(VayuChatConsoleModel::computeAlpha(20.0, 20.0, 2.0) == Catch::Approx(0.0f));
    CHECK(VayuChatConsoleModel::computeAlpha(25.0, 20.0, 2.0) == Catch::Approx(0.0f));
    CHECK(VayuChatConsoleModel::computeAlpha(999.0, 0.0, 2.0) == Catch::Approx(1.0f));
    CHECK(VayuChatConsoleModel::computeAlpha(10.0, 10.0, 0.0) == Catch::Approx(0.0f));
}

TEST_CASE("vayuchatconsole: advance respects hover pause and expires aged entries", "[vayuchatconsole]")
{
    VayuChatConsoleModel               model;
    VayuChatConsoleModel::TimingConfig cfg;
    cfg.mPersistTime      = 10.0;
    cfg.mFadeDuration     = 2.0;
    cfg.mMaxLines         = 10;
    cfg.mPauseFadeOnHover = true;
    model.setConfig(cfg);

    const U64 id1 = model.pushEntry(LLUUID::null, 1);
    model.advance(5.0, false);
    const U64 id2 = model.pushEntry(LLUUID::null, 1);

    // Hover freezes both entries when pause-on-hover is enabled.
    model.advance(6.0, true);
    auto vis = model.selectVisible([](const LLUUID&) { return false; });
    REQUIRE(vis.size() == 2);
    CHECK(vis[0].mId == id2);
    CHECK(vis[1].mId == id1);
    CHECK(vis[1].mAlpha == Catch::Approx(1.0f));

    // Disabling pause-on-hover lets time advance during hover and expires id1.
    cfg.mPauseFadeOnHover = false;
    model.setConfig(cfg);
    model.advance(5.0, true); // id1=10s (expired), id2=5s (still opaque)
    vis = model.selectVisible([](const LLUUID&) { return false; });
    REQUIRE(vis.size() == 1);
    CHECK(vis[0].mId == id2);
    CHECK(vis[0].mAlpha == Catch::Approx(1.0f));
}

TEST_CASE("vayuchatconsole: selectVisible orders newest-first, enforces max lines, and suppresses sessions", "[vayuchatconsole]")
{
    VayuChatConsoleModel               model;
    VayuChatConsoleModel::TimingConfig cfg;
    cfg.mPersistTime  = 20.0;
    cfg.mFadeDuration = 2.0;
    cfg.mMaxLines     = 4;
    model.setConfig(cfg);

    const LLUUID open_session("11111111-1111-1111-1111-111111111111");
    const LLUUID other_session("22222222-2222-2222-2222-222222222222");

    const U64 id1 = model.pushEntry(LLUUID::null, 2);
    const U64 id2 = model.pushEntry(other_session, 2);
    const U64 id3 = model.pushEntry(open_session, 3);
    const U64 id4 = model.pushEntry(LLUUID::null, 1);

    const auto vis = model.selectVisible([&open_session](const LLUUID& sid) { return sid == open_session; });
    REQUIRE(vis.size() == 2);
    CHECK(vis[0].mId == id4); // 1 line
    CHECK(vis[1].mId == id2); // 2 lines (total 3; id1 would push total to 5 > 4)
    CHECK(id1 != id3);

    SECTION("single newest entry exceeding max lines is still shown")
    {
        model.clear();
        const U64  big     = model.pushEntry(LLUUID::null, 7);
        const auto big_vis = model.selectVisible([](const LLUUID&) { return false; });
        REQUIRE(big_vis.size() == 1);
        CHECK(big_vis[0].mId == big);
    }
}
