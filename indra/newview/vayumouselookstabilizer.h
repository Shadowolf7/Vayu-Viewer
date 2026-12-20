/**
 * @file vayumouselookstabilizer.h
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

#ifndef VAYU_MOUSELOOKSTABILIZER_H
#define VAYU_MOUSELOOKSTABILIZER_H

#include "stdtypes.h"
#include "llmath.h"
#include "llquaternion.h"
#include "lluuid.h"
#include "v3math.h"

/**
 * Pure-math rotational head stabilization for seated mouselook.
 *
 * Keeps the camera's reference frame gravity-aligned in world space while
 * tracking vehicle yaw 1:1 via incremental World-Z swing-twist delta, low-pass
 * filtering pitch bumps while following sustained slopes, locking/damping
 * horizon roll, and optionally adding turn-rate Look-to-Apex yaw offset.
 *
 * Free of viewer singletons and settings so Catch2 tests can exercise it directly.
 */
class VayuMouselookStabilizer
{
public:
    struct Config
    {
        F32  mRollLockPercent       = 85.f;
        F32  mPitchStabilizePercent = 75.f;
        bool mLookToApexEnabled     = false;
        F32  mLookToApexMaxDeg      = 10.f;
    };

    struct Output
    {
        F32 mYawDeltaRad      = 0.f;
        F32 mPitchDeltaRad    = 0.f;
        F32 mLookToApexYawRad = 0.f;
        F32 mCameraRollRad    = 0.f;
    };

    void reset();
    void seed(const LLUUID& parent_id, const LLQuaternion& parent_rot, const LLQuaternion& avatar_rot);

    Output step(const LLUUID&       parent_id,
                const LLQuaternion& parent_rot,
                const LLQuaternion& avatar_rot,
                const LLVector3&    camera_at_world,
                F32                 dt,
                const Config&       config);

    static LLVector3 computeCameraUp(const LLVector3& camera_at_world, F32 camera_roll_rad);

private:
    bool         mSeeded{ false };
    LLUUID       mTrackedParentId;
    LLQuaternion mPrevParentRot{ LLQuaternion::DEFAULT };
    F32          mSmoothedPitchRad{ 0.f };
    F32          mSmoothedRollRad{ 0.f };
    F32          mLookToApexYawRad{ 0.f };
};

#endif // VAYU_MOUSELOOKSTABILIZER_H
