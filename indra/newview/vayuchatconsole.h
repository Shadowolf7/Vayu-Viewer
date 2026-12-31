/**
 * @file vayuchatconsole.h
 * @brief Modernized Firestorm-style on-screen chat console overlay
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

#ifndef VAYU_CHATCONSOLE_H
#define VAYU_CHATCONSOLE_H

#include "llchat.h"
#include "llimview.h"
#include "lltextbox.h"
#include "lluictrl.h"
#include "lluiimage.h"
#include "vayuchatconsolemodel.h"

#include <functional>
#include <string>
#include <vector>

class LLAvatarIconCtrl;

class VayuChatConsoleTextBox final : public LLTextBox
{
public:
    AL_VIEW_TYPE(VayuChatConsoleTextBox, LLTextBox);

    struct Params : public LLInitParam::Block<Params, LLTextBox::Params>
    {
        Params()
        {
            changeDefault(mouse_opaque, false);
            changeDefault(bg_visible, false);
            changeDefault(border_visible, false);
            changeDefault(read_only, true);
            changeDefault(wrap, true);
            changeDefault(parse_highlights, true);
            changeDefault(use_color, true);
            changeDefault(use_emoji, true);
            changeDefault(trusted_content, false);
            changeDefault(v_pad, 1);
            changeDefault(h_pad, 2);
            changeDefault(text_valign, LLFontGL::TOP);
            changeDefault(font_shadow, LLFontGL::DROP_SHADOW);
        }
    };

protected:
    explicit VayuChatConsoleTextBox(const Params& p);
    friend class LLUICtrlFactory;

public:
    void setInteractionMode(VayuChatConsoleModel::InteractionMode mode) { mInteractionMode = mode; }
    void setNonLinkClickCallback(std::function<void()> cb) { mNonLinkClickCallback = std::move(cb); }
    void forceReflow() { reflow(); }

    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;

private:
    VayuChatConsoleModel::InteractionMode mInteractionMode = VayuChatConsoleModel::InteractionMode::SmartClickThrough;
    std::function<void()>                 mNonLinkClickCallback;
    bool                                  mPendingNonLinkClick = false;
};

class VayuChatConsole final : public LLUICtrl
{
public:
    AL_VIEW_TYPE(VayuChatConsole, LLUICtrl);

    struct Params : public LLInitParam::Block<Params, LLUICtrl::Params>
    {
        Params() { changeDefault(mouse_opaque, false); }
    };

protected:
    explicit VayuChatConsole(const Params& p);
    friend class LLUICtrlFactory;

public:
    ~VayuChatConsole() override;

    static bool isEnabled();
    static bool shouldRouteIM(const LLIMModel::LLIMSession* session);

    void addChat(const LLChat& chat_msg, const LLSD& args);
    void addInstantMessage(const LLUUID&      session_id,
                           const LLUUID&      from_id,
                           const std::string& from_name,
                           const std::string& message,
                           const std::string& time_str,
                           bool               is_group,
                           const std::string& group_name);
    void clear() override;
    void applySettings();

    void reshape(S32 width, S32 height, bool called_from_parent = true) override;
    void draw() override;

    bool handleHover(S32 x, S32 y, MASK mask) override;
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleRightMouseUp(S32 x, S32 y, MASK mask) override;
    bool handleMiddleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleDoubleClick(S32 x, S32 y, MASK mask) override;
    bool handleToolTip(S32 x, S32 y, MASK mask) override;

private:
    struct MessageData
    {
        LLUUID          mSessionId;
        LLUUID          mFromId;
        std::string     mFromName;
        std::string     mSenderSlurl;
        std::string     mText;
        std::string     mTimestamp;
        std::string     mGroupPrefix;
        LLColor4        mTextColor     = LLColor4::white;
        F32             mTextAlpha     = 1.0f;
        LLColor4        mNameColor     = LLColor4::white;
        bool            mHasNameColor  = false;
        EChatSourceType mSourceType    = CHAT_SOURCE_UNKNOWN;
        EChatType       mChatType      = CHAT_TYPE_NORMAL;
        EChatStyle      mChatStyle     = CHAT_STYLE_NORMAL;
        bool            mIsInstantMsg  = false;
        bool            mIsGroup       = false;
        bool            mShowIconTip   = true;
        bool            mRlvNameMasked = false;
    };

    struct Row
    {
        U64                     mEntryId = 0;
        MessageData             mData;
        LLAvatarIconCtrl*       mAvatarIcon = nullptr;
        VayuChatConsoleTextBox* mTextBox    = nullptr;
        LLRect                  mRowRect;
        S32                     mContentWidth = 0;
        F32                     mLastAlpha    = 1.0f;
    };

    struct SettingsSnapshot
    {
        bool                                  mUseConsole          = true;
        bool                                  mShowConsole         = true;
        bool                                  mSuppressOpenSession = true;
        bool                                  mClassicDrawMode     = true;
        S32                                   mFontFamily          = 0;
        F32                                   mFontSizePt          = 12.0f;
        bool                                  mShowAvatars         = true;
        bool                                  mShowTimestamps      = false;
        bool                                  mSpeakerNameColors   = true;
        bool                                  mChatAlerts          = true;
        bool                                  mParseLinks          = true;
        VayuChatConsoleModel::InteractionMode mInteractionMode     = VayuChatConsoleModel::InteractionMode::SmartClickThrough;
        F32                                   mBackgroundOpacity   = 0.7f;
        bool                                  mShowSeconds         = false;
    };

    void      loadSettings();
    LLFontGL* resolveConsoleFont() const;
    bool      isSessionSuppressed(const LLUUID& session_id) const;
    void      pruneExpiredRows();
    Row&      acquireRow();
    void      formatRow(Row& row, const LLFontGL* fontp, S32 avail_text_width);
    void      reformatAllActiveRows();
    bool      isCursorOverVisibleRow(const std::vector<VayuChatConsoleModel::VisibleEntry>& visible) const;
    Row*      findRowByEntryId(U64 id);
    Row*      findAgentAvatarRowAt(S32 x, S32 y);
    S32       computeTextAreaWidth() const;

    VayuChatConsoleModel mModel;
    SettingsSnapshot     mSettings;
    std::vector<Row>     mRows;
    std::vector<LLRect>  mVisibleRowRects;
    std::vector<U64>     mVisibleEntryIds;
    LLUIImagePtr         mBackgroundImage;
    F64                  mLastUpdateTimeSec = 0.0;
    bool                 mLayoutDirty       = true;
    LLUUID               mPressedAvatarId;
};

extern VayuChatConsole* gChatConsole;

#endif // VAYU_CHATCONSOLE_H
