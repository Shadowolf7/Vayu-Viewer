/**
 * @file vayuchatconsolemodel.h
 * @brief Pure-logic layout, timing, aging, and formatting model for VayuChatConsole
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

#ifndef VAYU_CHATCONSOLEMODEL_H
#define VAYU_CHATCONSOLEMODEL_H

#include "llrect.h"
#include "lluuid.h"
#include "stdtypes.h"

#include <deque>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

/**
 * Pure state and geometry controller for the on-screen chat console.
 *
 * Free of viewer singletons and UI controls so Catch2 tests can exercise rect
 * computation, UTF-8 group prefix truncation, fade curves, hover pause, line
 * limits, and per-session suppression directly.
 */
class VayuChatConsoleModel
{
public:
    enum class InteractionMode : S32
    {
        FullClickThrough  = 0,
        SmartClickThrough = 1,
        Interactive       = 2
    };

    struct TimingConfig
    {
        F64  mPersistTime      = 20.0;
        F64  mFadeDuration     = 2.0;
        S32  mMaxLines         = 40;
        bool mPauseFadeOnHover = true;
    };

    struct RectInputs
    {
        S32  mWindowWidth       = 0;
        S32  mWindowHeight      = 0;
        S32  mBottomPad         = 0;
        S32  mLeftToolbarWidth  = 0;
        S32  mRightToolbarWidth = 0;
        bool mChatFullWidth     = true;
        S32  mNearbyToastWidth  = 0;
    };

    struct EntryState
    {
        U64    mId = 0;
        LLUUID mSessionId;
        F64    mElapsedSec = 0.0;
        S32    mLineCount  = 1;
    };

    struct VisibleEntry
    {
        U64    mId = 0;
        LLUUID mSessionId;
        F32    mAlpha     = 1.0f;
        S32    mLineCount = 1;
    };

    static LLRect      computeConsoleRect(const RectInputs& in);
    static std::string formatGroupPrefix(std::string_view group_name, S32 max_chars);
    static F32         computeAlpha(F64 elapsed_sec, F64 persist_time, F64 fade_duration);

    void                setConfig(const TimingConfig& config) { mConfig = config; }
    const TimingConfig& getConfig() const { return mConfig; }

    U64  pushEntry(const LLUUID& session_id, S32 line_count);
    void updateLineCount(U64 id, S32 line_count);
    void advance(F64 dt_sec, bool hovered);

    // Returns entries in bottom-to-top display order (newest at index 0).
    std::vector<VisibleEntry> selectVisible(const std::function<bool(const LLUUID&)>& is_session_suppressed) const;

    std::vector<U64> pruneExpired();
    void             clear();
    size_t           getEntryCount() const { return mEntries.size(); }

private:
    TimingConfig           mConfig;
    std::deque<EntryState> mEntries;
    U64                    mNextId = 1;
};

#endif // VAYU_CHATCONSOLEMODEL_H
