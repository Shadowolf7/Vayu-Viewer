/**
 * @file vayumouselookstabilizer_test.cpp
 * @brief Unit tests for VayuMouselookStabilizer rotational head stabilization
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

#include <catch2/catch_test_macros.hpp>

#include "llmath.h"

#include "../vayumouselookstabilizer.h"

#include <cmath>

namespace
{
LLQuaternion makePitchUp(F32 rad)
{
    // In LLMath, positive rotation about +Y pitches +X downward toward -Z.
    return LLQuaternion(-rad, LLVector3::y_axis);
}

LLQuaternion makeBankRight(F32 rad)
{
    // Positive rotation about +X tilts +Y upward and +Z rightward toward -Y.
    return LLQuaternion(rad, LLVector3::x_axis);
}

LLQuaternion makeYawLeft(F32 rad)
{ return LLQuaternion(rad, LLVector3::z_axis); }

bool allFinite(const VayuMouselookStabilizer::Output& out)
{
    return std::isfinite(out.mYawDeltaRad) && std::isfinite(out.mPitchDeltaRad) && std::isfinite(out.mLookToApexYawRad) &&
           std::isfinite(out.mCameraRollRad);
}
} // namespace

TEST_CASE("vayumouselookstabilizer: pure 90 degree left yaw turn tracks 1:1", "[vayumouselookstabilizer]")
{
    VayuMouselookStabilizer         stab;
    VayuMouselookStabilizer::Config cfg;
    const LLUUID                    parent_id("11111111-1111-1111-1111-111111111111");
    constexpr S32                   frames = 60;
    constexpr F32                   dt     = 1.f / 60.f;

    stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

    F32 total_yaw = 0.f;
    for (S32 i = 1; i <= frames; ++i)
    {
        const F32          yaw    = F_PI_BY_TWO * (static_cast<F32>(i) / static_cast<F32>(frames));
        const LLQuaternion rot    = makeYawLeft(yaw);
        const LLVector3    cam_at = LLVector3::x_axis * rot;
        const auto         out    = stab.step(parent_id, rot, rot, cam_at, dt, cfg);

        total_yaw += out.mYawDeltaRad;
        REQUIRE(std::fabs(out.mPitchDeltaRad) < 1e-5f);
        REQUIRE(std::fabs(out.mCameraRollRad) < 1e-5f);
    }

    REQUIRE(std::fabs(total_yaw - F_PI_BY_TWO) < 1e-3f);
}

TEST_CASE("vayumouselookstabilizer: rotated root prim still tracks World-Z yaw 1:1", "[vayumouselookstabilizer]")
{
    VayuMouselookStabilizer         stab;
    VayuMouselookStabilizer::Config cfg;
    const LLUUID                    parent_id("22222222-2222-2222-2222-222222222222");
    constexpr S32                   frames = 60;
    constexpr F32                   dt     = 1.f / 60.f;

    const LLQuaternion root_prim_offset(F_PI_BY_TWO, LLVector3::x_axis);
    stab.seed(parent_id, root_prim_offset, LLQuaternion::DEFAULT);

    F32 total_yaw = 0.f;
    for (S32 i = 1; i <= frames; ++i)
    {
        const F32          yaw       = F_PI_BY_TWO * (static_cast<F32>(i) / static_cast<F32>(frames));
        const LLQuaternion world_yaw = makeYawLeft(yaw);
        // LLMath composes left-to-right: offset first, then World-Z yaw.
        const LLQuaternion parent_rot = root_prim_offset * world_yaw;
        const LLVector3    cam_at     = LLVector3::x_axis * world_yaw;
        const auto         out        = stab.step(parent_id, parent_rot, world_yaw, cam_at, dt, cfg);

        total_yaw += out.mYawDeltaRad;
    }

    REQUIRE(std::fabs(total_yaw - F_PI_BY_TWO) < 1e-3f);
}

TEST_CASE("vayumouselookstabilizer: uphill pitch climb causes zero roll forward or sideways", "[vayumouselookstabilizer]")
{
    VayuMouselookStabilizer         stab;
    VayuMouselookStabilizer::Config cfg;
    const LLUUID                    parent_id("33333333-3333-3333-3333-333333333333");
    const LLQuaternion              climb = makePitchUp(30.f * DEG_TO_RAD);

    stab.seed(parent_id, climb, climb);

    const auto out_fwd  = stab.step(parent_id, climb, climb, LLVector3::x_axis, 1.f / 60.f, cfg);
    const auto out_side = stab.step(parent_id, climb, climb, LLVector3::y_axis, 1.f / 60.f, cfg);

    REQUIRE(std::fabs(out_fwd.mCameraRollRad) < 1e-5f);
    REQUIRE(std::fabs(out_side.mCameraRollRad) < 1e-5f);
}

TEST_CASE("vayumouselookstabilizer: pitch oscillation damping across stabilization settings", "[vayumouselookstabilizer]")
{
    const LLUUID  parent_id("44444444-4444-4444-4444-444444444444");
    constexpr F32 dt           = 1.f / 60.f;
    constexpr F32 amp          = 10.f * DEG_TO_RAD;
    constexpr F32 freq_hz      = 4.f;
    constexpr S32 total_frames = 120; // 2.0 s
    constexpr S32 steady_start = 60;

    auto run_oscillation = [&](F32 pitch_stab_percent, F32& out_max_step_abs) -> F32
    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mPitchStabilizePercent = pitch_stab_percent;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        F32 cam_pitch    = 0.f;
        F32 max_abs      = 0.f;
        out_max_step_abs = 0.f;
        for (S32 i = 1; i <= total_frames; ++i)
        {
            const F32          t   = static_cast<F32>(i) * dt;
            const LLQuaternion rot = makePitchUp(amp * std::sin(F_TWO_PI * freq_hz * t));
            const auto         out = stab.step(parent_id, rot, rot, LLVector3::x_axis, dt, cfg);
            cam_pitch += -out.mPitchDeltaRad;
            out_max_step_abs = std::max(out_max_step_abs, std::fabs(out.mPitchDeltaRad));
            if (i >= steady_start)
            {
                max_abs = std::max(max_abs, std::fabs(cam_pitch));
            }
        }
        return max_abs;
    };

    F32       max_step_75 = 0.f;
    const F32 max_amp_75  = run_oscillation(75.f, max_step_75);
    REQUIRE(max_amp_75 < amp * 0.30f);

    F32       max_step_100 = 0.f;
    const F32 max_amp_100  = run_oscillation(100.f, max_step_100);
    REQUIRE(max_step_100 < 1e-6f);
    REQUIRE(max_amp_100 < 1e-6f);

    F32       max_step_0 = 0.f;
    const F32 max_amp_0  = run_oscillation(0.f, max_step_0);
    REQUIRE(std::fabs(max_amp_0 - amp) < 5e-3f);
}

TEST_CASE("vayumouselookstabilizer: sustained climb follows upward forward and ignores pitch sideways", "[vayumouselookstabilizer]")
{
    const LLUUID       parent_id("55555555-5555-5555-5555-555555555555");
    constexpr F32      dt        = 1.f / 60.f;
    constexpr S32      frames    = 240; // 4.0 s (~6.8 time constants at 75%)
    const F32          climb_rad = 20.f * DEG_TO_RAD;
    const LLQuaternion climb     = makePitchUp(climb_rad);

    VayuMouselookStabilizer::Config cfg;
    cfg.mPitchStabilizePercent = 75.f;

    VayuMouselookStabilizer stab_fwd;
    stab_fwd.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);
    F32 sum_pitch_fwd = 0.f;
    for (S32 i = 0; i < frames; ++i)
    {
        const auto out = stab_fwd.step(parent_id, climb, climb, LLVector3::x_axis, dt, cfg);
        sum_pitch_fwd += out.mPitchDeltaRad;
    }
    REQUIRE(std::fabs(sum_pitch_fwd - (-climb_rad)) < 1.f * DEG_TO_RAD);

    VayuMouselookStabilizer stab_side;
    stab_side.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);
    for (S32 i = 0; i < frames; ++i)
    {
        const auto out = stab_side.step(parent_id, climb, climb, LLVector3::y_axis, dt, cfg);
        REQUIRE(std::fabs(out.mPitchDeltaRad) < 1e-6f);
    }
}

TEST_CASE("vayumouselookstabilizer: sustained right bank honors roll lock and computeCameraUp sign", "[vayumouselookstabilizer]")
{
    const LLUUID       parent_id("66666666-6666-6666-6666-666666666666");
    constexpr F32      dt       = 1.f / 60.f;
    constexpr S32      frames   = 120; // 2.0 s (10 time constants)
    const F32          bank_rad = 40.f * DEG_TO_RAD;
    const LLQuaternion bank     = makeBankRight(bank_rad);

    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mRollLockPercent = 100.f;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        VayuMouselookStabilizer::Output out;
        for (S32 i = 0; i < frames; ++i)
        {
            out = stab.step(parent_id, bank, bank, LLVector3::x_axis, dt, cfg);
        }
        REQUIRE(std::fabs(out.mCameraRollRad) < 1e-6f);
        const LLVector3 up = VayuMouselookStabilizer::computeCameraUp(LLVector3::x_axis, out.mCameraRollRad);
        REQUIRE(std::fabs(up.mV[VX]) < 1e-6f);
        REQUIRE(std::fabs(up.mV[VY]) < 1e-6f);
        REQUIRE(std::fabs(up.mV[VZ] - 1.f) < 1e-6f);
    }

    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mRollLockPercent = 85.f;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        VayuMouselookStabilizer::Output out;
        for (S32 i = 0; i < frames; ++i)
        {
            out = stab.step(parent_id, bank, bank, LLVector3::x_axis, dt, cfg);
        }
        const F32 expected_roll = 0.15f * bank_rad; // +6 deg
        REQUIRE(std::fabs(out.mCameraRollRad - expected_roll) < 1e-3f);

        const LLVector3 up = VayuMouselookStabilizer::computeCameraUp(LLVector3::x_axis, out.mCameraRollRad);
        REQUIRE(std::fabs(up.mV[VX]) < 1e-5f);
        REQUIRE(std::fabs(up.mV[VY] - (-std::sin(expected_roll))) < 1e-3f);
        REQUIRE(std::fabs(up.mV[VZ] - std::cos(expected_roll)) < 1e-3f);
    }
}

TEST_CASE("vayumouselookstabilizer: vertical climb and inverted flight stay finite without NaN", "[vayumouselookstabilizer]")
{
    VayuMouselookStabilizer         stab;
    VayuMouselookStabilizer::Config cfg;
    const LLUUID                    parent_id("77777777-7777-7777-7777-777777777777");
    constexpr F32                   dt = 1.f / 60.f;

    stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

    // Sweep smoothly through 90 deg vertical climb and 180 deg inverted pitch.
    for (S32 i = 1; i <= 120; ++i)
    {
        const F32          pitch = F_PI * (static_cast<F32>(i) / 120.f);
        const LLQuaternion rot   = makePitchUp(pitch);
        const auto         out   = stab.step(parent_id, rot, rot, LLVector3::x_axis, dt, cfg);
        REQUIRE(allFinite(out));
    }
}

TEST_CASE("vayumouselookstabilizer: Look-to-Apex follows turn rate, centers, and saturates below max", "[vayumouselookstabilizer]")
{
    const LLUUID  parent_id("88888888-8888-8888-8888-888888888888");
    constexpr F32 dt      = 1.f / 60.f;
    constexpr F32 max_deg = 10.f;
    constexpr F32 max_rad = max_deg * DEG_TO_RAD;

    // Disabled yields zero offset.
    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mLookToApexEnabled = false;
        cfg.mLookToApexMaxDeg  = max_deg;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        F32 yaw = 0.f;
        for (S32 i = 0; i < 60; ++i)
        {
            yaw += (45.f * DEG_TO_RAD) * dt;
            const LLQuaternion rot = makeYawLeft(yaw);
            const auto         out = stab.step(parent_id, rot, rot, LLVector3::x_axis * rot, dt, cfg);
            REQUIRE(std::fabs(out.mLookToApexYawRad) < 1e-6f);
        }
    }

    // Enabled at 45 deg/s settles to max * tanh(1), then decays toward 0 when straight.
    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mLookToApexEnabled = true;
        cfg.mLookToApexMaxDeg  = max_deg;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        F32                             yaw = 0.f;
        VayuMouselookStabilizer::Output out;
        for (S32 i = 0; i < 180; ++i)
        {
            yaw += (45.f * DEG_TO_RAD) * dt;
            const LLQuaternion rot = makeYawLeft(yaw);
            out                    = stab.step(parent_id, rot, rot, LLVector3::x_axis * rot, dt, cfg);
        }
        const F32 expected_rad = max_rad * std::tanh(1.f);
        REQUIRE(std::fabs(out.mLookToApexYawRad - expected_rad) < 5e-3f);

        const LLQuaternion straight = makeYawLeft(yaw);
        for (S32 i = 0; i < 180; ++i)
        {
            out = stab.step(parent_id, straight, straight, LLVector3::x_axis * straight, dt, cfg);
        }
        REQUIRE(std::fabs(out.mLookToApexYawRad) < 1e-3f);
    }

    // Fast spin never exceeds max angle.
    {
        VayuMouselookStabilizer         stab;
        VayuMouselookStabilizer::Config cfg;
        cfg.mLookToApexEnabled = true;
        cfg.mLookToApexMaxDeg  = max_deg;
        stab.seed(parent_id, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);

        F32 yaw = 0.f;
        for (S32 i = 0; i < 120; ++i)
        {
            yaw += (360.f * DEG_TO_RAD) * dt;
            const LLQuaternion rot = makeYawLeft(yaw);
            const auto         out = stab.step(parent_id, rot, rot, LLVector3::x_axis * rot, dt, cfg);
            REQUIRE(std::fabs(out.mLookToApexYawRad) <= max_rad + 1e-5f);
        }
    }
}

TEST_CASE("vayumouselookstabilizer: static seat emits zero deltas and parent swap or hitch re-seeds", "[vayumouselookstabilizer]")
{
    VayuMouselookStabilizer         stab;
    VayuMouselookStabilizer::Config cfg;
    const LLUUID                    parent_a("aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa");
    const LLUUID                    parent_b("bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb");

    stab.seed(parent_a, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT);
    const auto out_static = stab.step(parent_a, LLQuaternion::DEFAULT, LLQuaternion::DEFAULT, LLVector3::x_axis, 1.f / 60.f, cfg);
    REQUIRE(std::fabs(out_static.mYawDeltaRad) < 1e-6f);
    REQUIRE(std::fabs(out_static.mPitchDeltaRad) < 1e-6f);
    REQUIRE(std::fabs(out_static.mCameraRollRad) < 1e-6f);
    REQUIRE(std::fabs(out_static.mLookToApexYawRad) < 1e-6f);

    const LLQuaternion rotated  = makeYawLeft(60.f * DEG_TO_RAD) * makePitchUp(15.f * DEG_TO_RAD);
    const auto         out_swap = stab.step(parent_b, rotated, rotated, LLVector3::x_axis, 1.f / 60.f, cfg);
    REQUIRE(out_swap.mYawDeltaRad == 0.f);
    REQUIRE(out_swap.mPitchDeltaRad == 0.f);

    const LLQuaternion jumped    = makeYawLeft(120.f * DEG_TO_RAD) * makePitchUp(-10.f * DEG_TO_RAD);
    const auto         out_hitch = stab.step(parent_b, jumped, jumped, LLVector3::x_axis, 1.0f, cfg);
    REQUIRE(out_hitch.mYawDeltaRad == 0.f);
    REQUIRE(out_hitch.mPitchDeltaRad == 0.f);
}
