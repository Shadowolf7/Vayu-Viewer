/**
 * @file vayumouselookstabilizer.cpp
 * @brief Racing-sim style rotational mouselook stabilization for seated views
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

#include "vayumouselookstabilizer.h"

#include "llmath.h"

#include <cmath>

namespace
{
F32 wrapAnglePi(F32 angle)
{
    while (angle > F_PI)
    {
        angle -= F_TWO_PI;
    }
    while (angle <= -F_PI)
    {
        angle += F_TWO_PI;
    }
    return angle;
}

F32 computeRawPitchRad(const LLVector3& avatar_fwd)
{ return asinf(llclamp(avatar_fwd.mV[VZ], -1.f, 1.f)); }

bool computeRawRollRad(const LLQuaternion& avatar_rot, F32& out_roll_rad)
{
    const LLVector3 avatar_left = LLVector3::y_axis * avatar_rot;
    const LLVector3 avatar_up   = LLVector3::z_axis * avatar_rot;
    const F32       roll_mag_sq = avatar_left.mV[VZ] * avatar_left.mV[VZ] + avatar_up.mV[VZ] * avatar_up.mV[VZ];
    if (roll_mag_sq > 1e-6f)
    {
        out_roll_rad = atan2f(avatar_left.mV[VZ], avatar_up.mV[VZ]);
        return true;
    }
    return false;
}
} // namespace

void VayuMouselookStabilizer::reset()
{
    mSeeded = false;
    mTrackedParentId.setNull();
    mPrevParentRot    = LLQuaternion::DEFAULT;
    mSmoothedPitchRad = 0.f;
    mSmoothedRollRad  = 0.f;
    mLookToApexYawRad = 0.f;
}

void VayuMouselookStabilizer::seed(const LLUUID& parent_id, const LLQuaternion& parent_rot, const LLQuaternion& avatar_rot)
{
    mSeeded           = true;
    mTrackedParentId  = parent_id;
    mPrevParentRot    = parent_rot;
    mLookToApexYawRad = 0.f;

    const LLVector3 avatar_fwd = LLVector3::x_axis * avatar_rot;
    mSmoothedPitchRad          = computeRawPitchRad(avatar_fwd);

    F32 raw_roll     = 0.f;
    mSmoothedRollRad = computeRawRollRad(avatar_rot, raw_roll) ? raw_roll : 0.f;
}

VayuMouselookStabilizer::Output VayuMouselookStabilizer::step(const LLUUID&       parent_id,
                                                              const LLQuaternion& parent_rot,
                                                              const LLQuaternion& avatar_rot,
                                                              const LLVector3&    camera_at_world,
                                                              F32                 dt,
                                                              const Config&       config)
{
    Output out;

    const LLVector3 avatar_fwd = LLVector3::x_axis * avatar_rot;
    LLVector3       avatar_horiz(avatar_fwd.mV[VX], avatar_fwd.mV[VY], 0.f);
    LLVector3       cam_horiz(camera_at_world.mV[VX], camera_at_world.mV[VY], 0.f);
    F32             cos_align = 0.f;
    if (avatar_horiz.normalize() > 1e-3f && cam_horiz.normalize() > 1e-3f)
    {
        cos_align = llclamp(avatar_horiz * cam_horiz, -1.f, 1.f);
    }

    const F32 roll_lock = llclamp(config.mRollLockPercent * 0.01f, 0.f, 1.f);

    if (!mSeeded || parent_id != mTrackedParentId || dt <= 0.f || dt > 0.5f)
    {
        seed(parent_id, parent_rot, avatar_rot);
        out.mCameraRollRad = mSmoothedRollRad * (1.f - roll_lock) * cos_align;
        return out;
    }

    // Yaw delta via World-Z swing-twist.
    // LLMath quaternion multiplication composes left-to-right: v * (~q_prev * q_curr) == v_curr.
    LLQuaternion dq = ~mPrevParentRot * parent_rot;
    mPrevParentRot  = parent_rot;
    if (dq.mQ[VW] < 0.f)
    {
        dq.mQ[VX] = -dq.mQ[VX];
        dq.mQ[VY] = -dq.mQ[VY];
        dq.mQ[VZ] = -dq.mQ[VZ];
        dq.mQ[VW] = -dq.mQ[VW];
    }
    const F32 zw_sq     = dq.mQ[VZ] * dq.mQ[VZ] + dq.mQ[VW] * dq.mQ[VW];
    const F32 yaw_delta = (zw_sq > 1e-8f) ? (2.f * atan2f(dq.mQ[VZ], dq.mQ[VW])) : 0.f;
    out.mYawDeltaRad    = yaw_delta;

    // Pitch stabilization: low-pass follow of sustained slopes while rejecting fast bumps.
    const F32 raw_pitch  = computeRawPitchRad(avatar_fwd);
    const F32 pitch_stab = llclamp(config.mPitchStabilizePercent * 0.01f, 0.f, 1.f);
    if (pitch_stab >= 0.999f)
    {
        mSmoothedPitchRad  = raw_pitch;
        out.mPitchDeltaRad = 0.f;
    }
    else
    {
        const F32 prev_pitch = mSmoothedPitchRad;
        if (pitch_stab <= 0.001f)
        {
            mSmoothedPitchRad = raw_pitch;
        }
        else
        {
            const F32 tau_pitch = 0.05f + 0.95f * pitch_stab * pitch_stab;
            const F32 alpha     = 1.f - expf(-dt / tau_pitch);
            mSmoothedPitchRad += (raw_pitch - mSmoothedPitchRad) * alpha;
        }
        // Negate because LLAgent::pitch() treats positive angles as pitching downward.
        out.mPitchDeltaRad = -((mSmoothedPitchRad - prev_pitch) * cos_align);
    }

    // Roll stabilization: wrap shortest arc across +-pi and scale by (1 - roll_lock).
    F32 raw_roll = mSmoothedRollRad;
    computeRawRollRad(avatar_rot, raw_roll);
    if (roll_lock <= 0.001f)
    {
        mSmoothedRollRad = raw_roll;
    }
    else
    {
        constexpr F32 TAU_ROLL = 0.20f;
        const F32     alpha    = 1.f - expf(-dt / TAU_ROLL);
        const F32     err      = wrapAnglePi(raw_roll - mSmoothedRollRad);
        mSmoothedRollRad       = wrapAnglePi(mSmoothedRollRad + err * alpha);
    }
    out.mCameraRollRad = mSmoothedRollRad * (1.f - roll_lock) * cos_align;

    // Look-to-Apex: smooth visual yaw offset driven by vehicle yaw rate.
    F32 target_apex = 0.f;
    if (config.mLookToApexEnabled && config.mLookToApexMaxDeg > 0.f)
    {
        constexpr F32 REF_YAW_RATE = 45.f * DEG_TO_RAD;
        const F32     max_rad      = llclamp(config.mLookToApexMaxDeg, 0.f, 25.f) * DEG_TO_RAD;
        target_apex                = max_rad * tanhf((yaw_delta / dt) / REF_YAW_RATE);
    }
    constexpr F32 TAU_APEX   = 0.18f;
    const F32     alpha_apex = 1.f - expf(-dt / TAU_APEX);
    mLookToApexYawRad += (target_apex - mLookToApexYawRad) * alpha_apex;
    out.mLookToApexYawRad = mLookToApexYawRad;

    return out;
}

// static
LLVector3 VayuMouselookStabilizer::computeCameraUp(const LLVector3& camera_at_world, F32 camera_roll_rad)
{
    if (fabsf(camera_roll_rad) <= 1e-5f)
    {
        return LLVector3::z_axis;
    }

    LLVector3 at_norm = camera_at_world;
    if (at_norm.normalize() <= 1e-5f)
    {
        return LLVector3::z_axis;
    }

    return LLVector3::z_axis * LLQuaternion(camera_roll_rad, at_norm);
}
