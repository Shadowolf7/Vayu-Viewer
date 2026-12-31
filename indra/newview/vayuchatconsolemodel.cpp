/**
 * @file vayuchatconsolemodel.cpp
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

#include "linden_common.h"

#include "vayuchatconsolemodel.h"

#include "llmath.h"

#include <algorithm>

namespace
{
constexpr S32    CONSOLE_PADDING_TOP      = 24;
constexpr S32    CONSOLE_PADDING_LEFT     = 24;
constexpr S32    CONSOLE_PADDING_RIGHT    = 10;
constexpr S32    CONSOLE_MIN_NARROW_WIDTH = 400;
constexpr S32    CONSOLE_MIN_WIDTH        = 50;
constexpr S32    CONSOLE_MIN_HEIGHT       = 40;
constexpr size_t CONSOLE_MIN_BUFFER       = 80;

size_t utf8PrefixByteLength(std::string_view text, S32 max_codepoints)
{
    size_t byte_pos   = 0;
    S32    codepoints = 0;

    while (byte_pos < text.size() && codepoints < max_codepoints)
    {
        const unsigned char lead = static_cast<unsigned char>(text[byte_pos]);
        size_t              step = 1;
        if ((lead & 0xE0) == 0xC0)
        {
            step = 2;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            step = 3;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            step = 4;
        }

        if (byte_pos + step > text.size())
        {
            break;
        }

        byte_pos += step;
        ++codepoints;
    }

    return byte_pos;
}
} // namespace

// static
LLRect VayuChatConsoleModel::computeConsoleRect(const RectInputs& in)
{
    LLRect rect;
    rect.mTop    = in.mWindowHeight - CONSOLE_PADDING_TOP;
    rect.mBottom = in.mBottomPad;
    rect.mLeft   = CONSOLE_PADDING_LEFT + in.mLeftToolbarWidth;

    const S32 max_right = in.mWindowWidth - CONSOLE_PADDING_RIGHT - in.mRightToolbarWidth;

    if (in.mChatFullWidth)
    {
        rect.mRight = max_right;
    }
    else
    {
        const S32 narrow_width = (in.mNearbyToastWidth > 0) ? llmax(in.mNearbyToastWidth, CONSOLE_MIN_NARROW_WIDTH)
                                                            : llmax(2 * in.mWindowWidth / 3, CONSOLE_MIN_NARROW_WIDTH);
        rect.mRight            = llmin(rect.mLeft + narrow_width, max_right);
    }

    rect.mRight = llmax(rect.mRight, rect.mLeft + CONSOLE_MIN_WIDTH);
    rect.mTop   = llmax(rect.mTop, rect.mBottom + CONSOLE_MIN_HEIGHT);
    return rect;
}

// static
std::string VayuChatConsoleModel::formatGroupPrefix(std::string_view group_name, S32 max_chars)
{
    if (max_chars == 0 || group_name.empty())
    {
        return {};
    }

    std::string out;
    if (max_chars < 0)
    {
        out.reserve(group_name.size() + 3);
        out.push_back('[');
        out.append(group_name);
        out.append("] ");
        return out;
    }

    const size_t prefix_bytes = utf8PrefixByteLength(group_name, max_chars);
    out.reserve(prefix_bytes + 3);
    out.push_back('[');
    out.append(group_name.substr(0, prefix_bytes));
    out.append("] ");
    return out;
}

// static
F32 VayuChatConsoleModel::computeAlpha(F64 elapsed_sec, F64 persist_time, F64 fade_duration)
{
    if (persist_time <= 0.0)
    {
        return 1.0f;
    }

    const F64 clamped_fade = llmax(0.0, fade_duration);
    const F64 fade_start   = llmax(0.0, persist_time - clamped_fade);

    if (elapsed_sec >= persist_time)
    {
        return 0.0f;
    }

    if (elapsed_sec <= fade_start)
    {
        return 1.0f;
    }

    const F64 denom = persist_time - fade_start;
    if (denom <= 0.0)
    {
        return 0.0f;
    }

    return llclamp(static_cast<F32>((persist_time - elapsed_sec) / denom), 0.0f, 1.0f);
}

U64 VayuChatConsoleModel::pushEntry(const LLUUID& session_id, S32 line_count)
{
    EntryState entry;
    entry.mId         = mNextId++;
    entry.mSessionId  = session_id;
    entry.mElapsedSec = 0.0;
    entry.mLineCount  = llmax(1, line_count);
    mEntries.push_back(entry);

    const size_t buffer_cap = std::max<size_t>(static_cast<size_t>(llmax(0, mConfig.mMaxLines)) * 4, CONSOLE_MIN_BUFFER);
    while (mEntries.size() > buffer_cap)
    {
        mEntries.pop_front();
    }

    return entry.mId;
}

void VayuChatConsoleModel::updateLineCount(U64 id, S32 line_count)
{
    for (auto it = mEntries.rbegin(); it != mEntries.rend(); ++it)
    {
        if (it->mId == id)
        {
            it->mLineCount = llmax(1, line_count);
            return;
        }
    }
}

void VayuChatConsoleModel::advance(F64 dt_sec, bool hovered)
{
    if (hovered && mConfig.mPauseFadeOnHover)
    {
        return;
    }

    if (dt_sec > 0.0)
    {
        for (EntryState& entry : mEntries)
        {
            entry.mElapsedSec += dt_sec;
        }
    }

    pruneExpired();
}

std::vector<U64> VayuChatConsoleModel::pruneExpired()
{
    std::vector<U64> removed;
    if (mConfig.mPersistTime <= 0.0)
    {
        return removed;
    }

    std::deque<EntryState> kept;
    for (const EntryState& entry : mEntries)
    {
        if (computeAlpha(entry.mElapsedSec, mConfig.mPersistTime, mConfig.mFadeDuration) <= 0.0f)
        {
            removed.push_back(entry.mId);
        }
        else
        {
            kept.push_back(entry);
        }
    }

    mEntries.swap(kept);
    return removed;
}

std::vector<VayuChatConsoleModel::VisibleEntry> VayuChatConsoleModel::selectVisible(
    const std::function<bool(const LLUUID&)>& is_session_suppressed) const
{
    std::vector<VisibleEntry> visible;
    if (mConfig.mMaxLines <= 0)
    {
        return visible;
    }

    S32 total_lines = 0;
    for (auto it = mEntries.rbegin(); it != mEntries.rend(); ++it)
    {
        if (is_session_suppressed(it->mSessionId))
        {
            continue;
        }

        const F32 alpha = computeAlpha(it->mElapsedSec, mConfig.mPersistTime, mConfig.mFadeDuration);
        if (alpha <= 0.0f)
        {
            continue;
        }

        if (!visible.empty() && total_lines + it->mLineCount > mConfig.mMaxLines)
        {
            break;
        }

        visible.push_back({ it->mId, it->mSessionId, alpha, it->mLineCount });
        total_lines += it->mLineCount;
    }

    return visible;
}

void VayuChatConsoleModel::clear()
{ mEntries.clear(); }
