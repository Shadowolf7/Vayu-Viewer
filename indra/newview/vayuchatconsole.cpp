/**
 * @file vayuchatconsole.cpp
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

#include "llviewerprecompiledheaders.h"

#include "vayuchatconsole.h"

#include "alavatargroups.h"
#include "alchattimestamp.h"
#include "llagentdata.h"
#include "llavataractions.h"
#include "llavatariconctrl.h"
#include "llfloaterimcontainer.h"
#include "llfloaterimnearbychat.h"
#include "llfloaterimsession.h"
#include "llfloaterreg.h"
#include "llfocusmgr.h"
#include "llframetimer.h"
#include "lllogchat.h"
#include "llslurl.h"
#include "lltextparser.h"
#include "lluicolortable.h"
#include "llurlregistry.h"
#include "llviewerchat.h"
#include "llviewercontrol.h"
#include "llviewerwindow.h"

#include <algorithm>

VayuChatConsole* gChatConsole = nullptr;

namespace
{
constexpr S32    CONSOLE_BOTTOM_Y       = 10;
constexpr S32    CONSOLE_ROW_GAP        = 2;
constexpr S32    CONSOLE_PAD_LEFT       = 6;
constexpr S32    CONSOLE_PAD_RIGHT      = 8;
constexpr S32    CONSOLE_PAD_TOP        = 3;
constexpr S32    CONSOLE_PAD_BOTTOM     = 3;
constexpr S32    CONSOLE_AVATAR_SIZE    = 18;
constexpr S32    CONSOLE_AVATAR_GAP     = 6;
constexpr S32    CONSOLE_MIN_TEXT_WIDTH = 80;
constexpr size_t CONSOLE_MIN_POOL       = 80;

bool isIrcMePrefix(std::string_view text)
{ return text.size() >= 4 && (text.compare(0, 4, "/me ") == 0 || text.compare(0, 4, "/me'") == 0); }

std::string resolveUrlLabelsPlainText(const std::string& input)
{
    std::string out;
    size_t      cursor = 0;
    LLUrlMatch  match;

    while (cursor < input.size())
    {
        const std::string tail = input.substr(cursor);
        if (!LLUrlRegistry::instance().findUrl(tail, match, LLUrlRegistryNullCallback, false, false) || match.getUrl().empty())
        {
            out.append(tail);
            break;
        }

        const S32 start = match.getStart();
        const S32 end   = match.getEnd();
        out.append(tail, 0, static_cast<size_t>(start));

        std::string        label = match.getLabel();
        const std::string& query = match.getQuery();
        if (!query.empty())
        {
            label.append(query);
        }
        out.append(label);

        cursor += static_cast<size_t>(end) + 1;
    }

    return out;
}

VayuChatConsoleModel::InteractionMode clampInteractionMode(S32 raw)
{
    switch (raw)
    {
        case 0:
            return VayuChatConsoleModel::InteractionMode::FullClickThrough;
        case 2:
            return VayuChatConsoleModel::InteractionMode::Interactive;
        case 1:
        default:
            return VayuChatConsoleModel::InteractionMode::SmartClickThrough;
    }
}
} // namespace

//-----------------------------------------------------------------------------
// VayuChatConsoleTextBox
//-----------------------------------------------------------------------------

VayuChatConsoleTextBox::VayuChatConsoleTextBox(const Params& p) : LLTextBox(p)
{
}

bool VayuChatConsoleTextBox::handleHover(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    const bool handled = LLTextBox::handleHover(x, y, mask);
    if (handled)
    {
        return true;
    }

    return mInteractionMode == VayuChatConsoleModel::InteractionMode::Interactive;
}

bool VayuChatConsoleTextBox::handleMouseDown(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    mPendingNonLinkClick = false;
    if (LLTextBox::handleMouseDown(x, y, mask))
    {
        return true;
    }

    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::Interactive && mNonLinkClickCallback)
    {
        mPendingNonLinkClick = true;
        gFocusMgr.setMouseCapture(this);
        return true;
    }

    return false;
}

bool VayuChatConsoleTextBox::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    if (mPendingNonLinkClick && hasMouseCapture())
    {
        mPendingNonLinkClick = false;
        gFocusMgr.setMouseCapture(nullptr);
        if (mNonLinkClickCallback)
        {
            mNonLinkClickCallback();
        }
        return true;
    }

    return LLTextBox::handleMouseUp(x, y, mask);
}

bool VayuChatConsoleTextBox::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLTextBox::handleRightMouseDown(x, y, mask);
}

bool VayuChatConsoleTextBox::handleRightMouseUp(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLTextBox::handleRightMouseUp(x, y, mask);
}

bool VayuChatConsoleTextBox::handleMiddleMouseDown(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLTextBox::handleMiddleMouseDown(x, y, mask);
}

bool VayuChatConsoleTextBox::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLTextBox::handleDoubleClick(x, y, mask);
}

bool VayuChatConsoleTextBox::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLTextBox::handleToolTip(x, y, mask);
}

//-----------------------------------------------------------------------------
// VayuChatConsole
//-----------------------------------------------------------------------------

VayuChatConsole::VayuChatConsole(const Params& p) : LLUICtrl(p)
{
    mBackgroundImage   = LLUI::getUIImage("Rounded_Square");
    mLastUpdateTimeSec = LLFrameTimer::getTotalSeconds();
    loadSettings();
}

VayuChatConsole::~VayuChatConsole()
{
    if (gChatConsole == this)
    {
        gChatConsole = nullptr;
    }
}

// static
bool VayuChatConsole::isEnabled()
{
    static LLCachedControl<bool> sUseConsole(gSavedSettings, "VayuUseNearbyChatConsole", true);
    return sUseConsole;
}

// static
bool VayuChatConsole::shouldRouteIM(const LLIMModel::LLIMSession* session)
{
    static LLCachedControl<bool> sUseConsole(gSavedSettings, "VayuUseNearbyChatConsole", true);
    static LLCachedControl<bool> sLogIm(gSavedSettings, "VayuLogImToChatConsole", false);
    static LLCachedControl<bool> sLogGroupIm(gSavedSettings, "VayuLogGroupImToChatConsole", false);

    if (!sUseConsole || !session)
    {
        return false;
    }

    return session->isGroupSessionType() ? static_cast<bool>(sLogGroupIm) : static_cast<bool>(sLogIm);
}

void VayuChatConsole::loadSettings()
{
    mSettings.mUseConsole          = gSavedSettings.getBOOL("VayuUseNearbyChatConsole");
    mSettings.mShowConsole         = gSavedSettings.getBOOL("VayuShowOnscreenConsole");
    mSettings.mSuppressOpenSession = gSavedSettings.getBOOL("VayuChatConsoleSuppressOpenSessions");
    mSettings.mClassicDrawMode     = gSavedSettings.getBOOL("VayuChatConsoleClassicDrawMode");
    mSettings.mFontFamily          = gSavedSettings.getS32("VayuChatConsoleFontFamily");
    mSettings.mFontSizePt          = llclamp(gSavedSettings.getF32("VayuChatConsoleFontSizePt"), 8.0f, 24.0f);
    mSettings.mShowAvatars         = gSavedSettings.getBOOL("VayuChatConsoleShowAvatars");
    mSettings.mShowTimestamps      = gSavedSettings.getBOOL("VayuChatConsoleShowTimestamps");
    mSettings.mSpeakerNameColors   = gSavedSettings.getBOOL("VayuChatConsoleSpeakerNameColors");
    mSettings.mChatAlerts          = gSavedSettings.getBOOL("VayuChatConsoleChatAlerts") && gSavedSettings.getBOOL("ChatAlerts");
    mSettings.mParseLinks          = gSavedSettings.getBOOL("VayuChatConsoleParseLinks");
    mSettings.mInteractionMode     = clampInteractionMode(gSavedSettings.getS32("VayuChatConsoleInteractionMode"));
    mSettings.mBackgroundOpacity   = llclamp(gSavedSettings.getF32("ConsoleBackgroundOpacity"), 0.0f, 1.0f);
    mSettings.mShowSeconds         = gSavedSettings.getBOOL("AlchemyIMShowSeconds");

    VayuChatConsoleModel::TimingConfig timing;
    timing.mPersistTime      = static_cast<F64>(gSavedSettings.getF32("VayuChatConsolePersistTime"));
    timing.mFadeDuration     = static_cast<F64>(gSavedSettings.getF32("VayuChatConsoleFadeDuration"));
    timing.mMaxLines         = gSavedSettings.getS32("ConsoleMaxLines");
    timing.mPauseFadeOnHover = gSavedSettings.getBOOL("VayuChatConsolePauseFadeOnHover");
    mModel.setConfig(timing);
}

void VayuChatConsole::applySettings()
{
    loadSettings();
    reformatAllActiveRows();
    mLayoutDirty = true;
}

LLFontGL* VayuChatConsole::resolveConsoleFont() const
{
    if (mSettings.mFontFamily < 0)
    {
        return LLViewerChat::getChatFont();
    }

    const std::string family = (mSettings.mFontFamily == 1) ? "Monospace" : "SansSerif";
    return LLFontGL::getFontAtPoints(family, mSettings.mFontSizePt, LLFontGL::NORMAL);
}

bool VayuChatConsole::isSessionSuppressed(const LLUUID& session_id) const
{
    if (!mSettings.mSuppressOpenSession)
    {
        return false;
    }

    if (session_id.isNull())
    {
        LLFloaterIMNearbyChat* nearby_chat = LLFloaterReg::findTypedInstance<LLFloaterIMNearbyChat>("nearby_chat");
        return nearby_chat && nearby_chat->isMessagePanelVisible();
    }

    LLFloaterIMSession* sess = LLFloaterIMSession::findInstance(session_id);
    if (sess && sess->isTornOff())
    {
        return sess->isShown() && !sess->isMinimized() && sess->isMessagePaneExpanded();
    }

    LLFloaterIMContainer* im_box = LLFloaterIMContainer::findInstance();
    return im_box && im_box->isShown() && !im_box->isMinimized() && im_box->getSelectedSession() == session_id &&
           !im_box->isMessagesPaneCollapsed();
}

void VayuChatConsole::pruneExpiredRows()
{
    const std::vector<U64> removed = mModel.pruneExpired();
    for (const U64 id : removed)
    {
        Row* row = findRowByEntryId(id);
        if (row)
        {
            row->mEntryId = 0;
            row->mAvatarIcon->setVisible(false);
            row->mTextBox->setVisible(false);
        }
    }
}

VayuChatConsole::Row& VayuChatConsole::acquireRow()
{
    for (Row& row : mRows)
    {
        if (row.mEntryId == 0)
        {
            return row;
        }
    }

    const size_t pool_cap = std::max<size_t>(static_cast<size_t>(llmax(0, mModel.getConfig().mMaxLines)) * 4, CONSOLE_MIN_POOL);
    if (mRows.size() < pool_cap)
    {
        Row row;

        LLAvatarIconCtrl::Params icon_p;
        icon_p.name("console_avatar");
        icon_p.rect(LLRect(0, CONSOLE_AVATAR_SIZE, CONSOLE_AVATAR_SIZE, 0));
        icon_p.mouse_opaque(false);
        icon_p.draw_tooltip(true);
        icon_p.default_icon_name("Generic_Person");
        icon_p.visible(false);
        row.mAvatarIcon = LLUICtrlFactory::create<LLAvatarIconCtrl>(icon_p);
        addChild(row.mAvatarIcon);

        VayuChatConsoleTextBox::Params text_p;
        text_p.name("console_text");
        text_p.rect(LLRect(0, 20, CONSOLE_MIN_TEXT_WIDTH, 0));
        text_p.text_color(LLColor4::white);
        text_p.visible(false);
        row.mTextBox = LLUICtrlFactory::create<VayuChatConsoleTextBox>(text_p);
        addChild(row.mTextBox);

        mRows.push_back(row);
        return mRows.back();
    }

    // Recycle the oldest occupied slot.
    Row* oldest = &mRows.front();
    for (Row& row : mRows)
    {
        if (row.mEntryId < oldest->mEntryId)
        {
            oldest = &row;
        }
    }
    oldest->mEntryId = 0;
    return *oldest;
}

VayuChatConsole::Row* VayuChatConsole::findRowByEntryId(U64 id)
{
    for (Row& row : mRows)
    {
        if (row.mEntryId == id)
        {
            return &row;
        }
    }
    return nullptr;
}

S32 VayuChatConsole::computeTextAreaWidth() const
{
    const S32 icon_space = mSettings.mShowAvatars ? (CONSOLE_AVATAR_SIZE + CONSOLE_AVATAR_GAP) : 0;
    return llmax(CONSOLE_MIN_TEXT_WIDTH, getRect().getWidth() - CONSOLE_PAD_LEFT - CONSOLE_PAD_RIGHT - icon_space);
}

void VayuChatConsole::formatRow(Row& row, const LLFontGL* fontp, S32 avail_text_width)
{
    const MessageData& data = row.mData;
    const bool allow_links = mSettings.mParseLinks && mSettings.mInteractionMode != VayuChatConsoleModel::InteractionMode::FullClickThrough;

    VayuChatConsoleTextBox* text_box = row.mTextBox;
    text_box->setInteractionMode(mSettings.mInteractionMode);
    text_box->setParseURLs(allow_links);
    text_box->setContentTrusted(false);

    const LLUUID session_id = data.mSessionId;
    text_box->setNonLinkClickCallback(
        [session_id]()
        {
            if (session_id.isNull())
            {
                LLFloaterReg::getTypedInstance<LLFloaterIMNearbyChat>("nearby_chat")->showHistory();
                return;
            }

            if (LLFloaterIMContainer* im_box = LLFloaterIMContainer::findInstance())
            {
                im_box->showConversation(session_id);
            }
            else
            {
                LLFloaterIMSession::show(session_id);
            }
        });

    text_box->reshape(avail_text_width, 20, true);
    text_box->setText(std::string());

    const std::string font_name = LLFontGL::nameFromFont(fontp);
    const std::string font_size = LLFontGL::sizeFromFont(fontp);

    LLStyle::Params base_style;
    base_style.color(data.mTextColor);
    base_style.alpha(data.mTextAlpha);
    base_style.font.name(font_name);
    base_style.font.size(font_size);

    if (mSettings.mShowTimestamps && !data.mTimestamp.empty())
    {
        const std::string formatted_ts = ALChatTimestamp::format(data.mTimestamp, mSettings.mShowSeconds);
        if (!formatted_ts.empty())
        {
            LLStyle::Params ts_style = base_style;
            ts_style.color(LLUIColorTable::instance().getColor("ChatTimestampColor", LLColor4(0.75f, 0.75f, 0.75f, 1.0f)));
            text_box->appendText("[" + formatted_ts + "] ", false, ts_style);
        }
    }

    if (data.mIsInstantMsg)
    {
        const std::string prefix = data.mGroupPrefix.empty() ? "IM: " : data.mGroupPrefix;
        text_box->appendText(prefix, false, base_style);
    }

    const bool  irc_me = (data.mChatStyle == CHAT_STYLE_IRC) || isIrcMePrefix(data.mText);
    std::string body   = isIrcMePrefix(data.mText) ? data.mText.substr(3) : data.mText;

    if (!allow_links)
    {
        body = resolveUrlLabelsPlainText(body);
    }

    // Sender name.
    if (!data.mFromName.empty())
    {
        LLStyle::Params name_style = base_style;
        if (mSettings.mSpeakerNameColors && data.mHasNameColor)
        {
            name_style.color(data.mNameColor);
        }
        else if (allow_links && !data.mSenderSlurl.empty() &&
                 (data.mSourceType == CHAT_SOURCE_AGENT || data.mSourceType == CHAT_SOURCE_OBJECT))
        {
            name_style.color(LLUIColorTable::instance().getColor("HTMLLinkColor"));
        }

        if (allow_links && !data.mSenderSlurl.empty() && (data.mSourceType == CHAT_SOURCE_AGENT || data.mSourceType == CHAT_SOURCE_OBJECT))
        {
            name_style.link_href = data.mSenderSlurl;
            name_style.is_link   = true;
        }

        std::string delimiter = ": ";
        if (irc_me)
        {
            delimiter.clear();
        }
        else if (data.mChatType == CHAT_TYPE_SHOUT || data.mChatType == CHAT_TYPE_WHISPER || data.mSourceType == CHAT_SOURCE_SYSTEM)
        {
            delimiter = " ";
        }

        text_box->appendText(data.mFromName, false, name_style);
        if (!delimiter.empty())
        {
            text_box->appendText(delimiter, false, base_style);
        }
    }

    LLStyle::Params body_style = base_style;
    if (irc_me)
    {
        body_style.font.style = (data.mChatType == CHAT_TYPE_SHOUT) ? "BOLD|ITALIC" : "ITALIC";
    }
    else if (data.mChatType == CHAT_TYPE_SHOUT)
    {
        body_style.font.style = "BOLD";
    }
    else if (data.mChatType == CHAT_TYPE_WHISPER)
    {
        body_style.font.style = "ITALIC";
    }

    if (mSettings.mChatAlerts && gAgentID != data.mFromId)
    {
        const S32 saved_mask = text_box->getHighlightsMask();
        S32       cat_mask   = LLHighlightEntry::CAT_NEARBYCHAT;
        if (data.mIsInstantMsg)
        {
            cat_mask = data.mIsGroup ? LLHighlightEntry::CAT_GROUP : LLHighlightEntry::CAT_IM;
        }
        text_box->setHighlightsMask(saved_mask | cat_mask);
        text_box->appendText(body, false, body_style);
        text_box->setHighlightsMask(saved_mask);
    }
    else
    {
        text_box->appendText(body, false, body_style);
    }

    // Configure sender avatar / icon.
    LLAvatarIconCtrl* icon = row.mAvatarIcon;
    icon->setDrawTooltip(data.mShowIconTip && data.mSourceType == CHAT_SOURCE_AGENT &&
                         mSettings.mInteractionMode != VayuChatConsoleModel::InteractionMode::FullClickThrough);
    if (data.mSourceType == CHAT_SOURCE_OBJECT)
    {
        icon->setValue(LLSD("OBJECT_Icon"));
    }
    else if (data.mSourceType == CHAT_SOURCE_SYSTEM)
    {
        icon->setValue(LLSD("SL_Logo"));
    }
    else
    {
        icon->setValue(data.mFromId);
    }

    // Measure wrapped text dimensions tightly for per-message rounded bars.
    text_box->forceReflow();
    const S32 text_w = llclamp(text_box->getTextPixelWidth() + 2 * text_box->getHPad() + 4, 24, avail_text_width);
    const S32 text_h = llmax(fontp->getLineHeight(), text_box->getTextPixelHeight() + 2 * text_box->getVPad());
    text_box->reshape(avail_text_width, text_h, true);

    const S32 icon_space = mSettings.mShowAvatars ? (CONSOLE_AVATAR_SIZE + CONSOLE_AVATAR_GAP) : 0;
    row.mContentWidth    = CONSOLE_PAD_LEFT + icon_space + text_w + CONSOLE_PAD_RIGHT;

    const S32 line_count = llmax(1, text_box->getLineCount());
    mModel.updateLineCount(row.mEntryId, line_count);
}

void VayuChatConsole::reformatAllActiveRows()
{
    const LLFontGL* fontp   = resolveConsoleFont();
    const S32       avail_w = computeTextAreaWidth();

    for (Row& row : mRows)
    {
        if (row.mEntryId != 0)
        {
            formatRow(row, fontp, avail_w);
        }
    }
}

void VayuChatConsole::addChat(const LLChat& chat_msg, const LLSD& args)
{
    loadSettings();
    pruneExpiredRows();

    LLUIColor chat_color = LLUIColorTable::instance().getColor("White");
    F32       chat_alpha = 1.0f;
    LLViewerChat::getChatColor(chat_msg, chat_color, chat_alpha);

    LLColor4   name_color;
    const bool has_name_color = ALAvatarGroups::instance().getChatNameColor(chat_msg, name_color);

    std::string sender_slurl;
    if ((chat_msg.mSourceType != CHAT_SOURCE_AGENT || !chat_msg.mRlvNamesFiltered) &&
        (chat_msg.mSourceType == CHAT_SOURCE_AGENT || chat_msg.mSourceType == CHAT_SOURCE_OBJECT))
    {
        sender_slurl = LLViewerChat::getSenderSLURL(chat_msg, args);
    }

    Row& row               = acquireRow();
    row.mData              = MessageData{};
    row.mData.mSessionId   = LLUUID::null;
    row.mData.mFromId      = chat_msg.mFromID;
    row.mData.mFromName    = chat_msg.mFromName;
    row.mData.mSenderSlurl = std::move(sender_slurl);
    row.mData.mText        = chat_msg.mText;
    row.mData.mTimestamp = chat_msg.mTimeStr.empty() ? LLLogChat::timestamp2LogString(0, false, mSettings.mShowSeconds) : chat_msg.mTimeStr;
    row.mData.mTextColor = chat_color.get();
    row.mData.mTextAlpha = chat_alpha;
    row.mData.mNameColor = name_color;
    row.mData.mHasNameColor  = has_name_color;
    row.mData.mSourceType    = chat_msg.mSourceType;
    row.mData.mChatType      = chat_msg.mChatType;
    row.mData.mChatStyle     = chat_msg.mChatStyle;
    row.mData.mIsInstantMsg  = false;
    row.mData.mIsGroup       = false;
    row.mData.mShowIconTip   = !chat_msg.mRlvNamesFiltered;
    row.mData.mRlvNameMasked = chat_msg.mRlvNamesFiltered;

    row.mEntryId = mModel.pushEntry(LLUUID::null, 1);
    formatRow(row, resolveConsoleFont(), computeTextAreaWidth());
    mLayoutDirty = true;
}

void VayuChatConsole::addInstantMessage(const LLUUID&      session_id,
                                        const LLUUID&      from_id,
                                        const std::string& from_name,
                                        const std::string& message,
                                        const std::string& time_str,
                                        bool               is_group,
                                        const std::string& group_name)
{
    loadSettings();
    pruneExpiredRows();

    const S32         group_name_len = gSavedSettings.getS32("VayuChatConsoleGroupNameLength");
    const std::string group_prefix   = is_group ? VayuChatConsoleModel::formatGroupPrefix(group_name, group_name_len) : std::string{};

    LLChat temp_chat;
    temp_chat.mFromID     = from_id;
    temp_chat.mFromName   = from_name;
    temp_chat.mText       = message;
    temp_chat.mSourceType = CHAT_SOURCE_AGENT;
    temp_chat.mChatType   = CHAT_TYPE_NORMAL;

    LLUIColor chat_color = LLUIColorTable::instance().getColor("AgentChatColor");
    F32       chat_alpha = 1.0f;
    LLViewerChat::getChatColor(temp_chat, chat_color, chat_alpha);

    LLColor4   name_color;
    const bool has_name_color = ALAvatarGroups::instance().getChatNameColor(temp_chat, name_color);

    Row& row                = acquireRow();
    row.mData               = MessageData{};
    row.mData.mSessionId    = session_id;
    row.mData.mFromId       = from_id;
    row.mData.mFromName     = from_name;
    row.mData.mSenderSlurl  = LLSLURL("agent", from_id, "about").getSLURLString();
    row.mData.mText         = message;
    row.mData.mTimestamp    = time_str.empty() ? LLLogChat::timestamp2LogString(0, false, mSettings.mShowSeconds) : time_str;
    row.mData.mGroupPrefix  = group_prefix;
    row.mData.mTextColor    = chat_color.get();
    row.mData.mTextAlpha    = chat_alpha;
    row.mData.mNameColor    = name_color;
    row.mData.mHasNameColor = has_name_color;
    row.mData.mSourceType   = CHAT_SOURCE_AGENT;
    row.mData.mChatType     = temp_chat.mChatType;
    row.mData.mChatStyle    = CHAT_STYLE_NORMAL;
    row.mData.mIsInstantMsg = true;
    row.mData.mIsGroup      = is_group;
    row.mData.mShowIconTip  = true;

    row.mEntryId = mModel.pushEntry(session_id, 1);
    formatRow(row, resolveConsoleFont(), computeTextAreaWidth());
    mLayoutDirty = true;
}

void VayuChatConsole::clear()
{
    mModel.clear();
    for (Row& row : mRows)
    {
        row.mEntryId = 0;
        row.mAvatarIcon->setVisible(false);
        row.mTextBox->setVisible(false);
    }
    mVisibleRowRects.clear();
    mVisibleEntryIds.clear();
    mLayoutDirty = true;
}

void VayuChatConsole::reshape(S32 width, S32 height, bool called_from_parent)
{
    const S32 old_width = getRect().getWidth();
    LLUICtrl::reshape(width, height, called_from_parent);

    if (width != old_width)
    {
        reformatAllActiveRows();
    }
    mLayoutDirty = true;
}

bool VayuChatConsole::isCursorOverVisibleRow(const std::vector<VayuChatConsoleModel::VisibleEntry>& visible) const
{
    if (visible.empty() || mVisibleRowRects.empty())
    {
        return false;
    }

    const S32 screen_x = gViewerWindow->getCurrentMouseX();
    const S32 screen_y = gViewerWindow->getCurrentMouseY();
    S32       local_x  = 0;
    S32       local_y  = 0;
    screenPointToLocal(screen_x, screen_y, &local_x, &local_y);

    for (const LLRect& rect : mVisibleRowRects)
    {
        if (rect.pointInRect(local_x, local_y))
        {
            return true;
        }
    }
    return false;
}

void VayuChatConsole::draw()
{
    mSettings.mUseConsole  = gSavedSettings.getBOOL("VayuUseNearbyChatConsole");
    mSettings.mShowConsole = gSavedSettings.getBOOL("VayuShowOnscreenConsole");

    const F64 now      = LLFrameTimer::getTotalSeconds();
    const F64 dt       = llclamp(now - mLastUpdateTimeSec, 0.0, 1.0);
    mLastUpdateTimeSec = now;

    // Hide all rows first; visible ones are re-enabled below.
    for (Row& row : mRows)
    {
        row.mAvatarIcon->setVisible(false);
        row.mTextBox->setVisible(false);
    }

    if (!mSettings.mUseConsole || !mSettings.mShowConsole)
    {
        mModel.advance(dt, false);
        pruneExpiredRows();
        mVisibleRowRects.clear();
        mVisibleEntryIds.clear();
        return;
    }

    const auto suppressed_fn = [this](const LLUUID& sid)
    {
        return isSessionSuppressed(sid);
    };
    std::vector<VayuChatConsoleModel::VisibleEntry> pre_visible = mModel.selectVisible(suppressed_fn);
    const bool                                      hovered =
        (mSettings.mInteractionMode != VayuChatConsoleModel::InteractionMode::FullClickThrough) && isCursorOverVisibleRow(pre_visible);

    mModel.advance(dt, hovered);
    pruneExpiredRows();
    const std::vector<VayuChatConsoleModel::VisibleEntry> visible = mModel.selectVisible(suppressed_fn);

    mVisibleRowRects.clear();
    mVisibleEntryIds.clear();

    if (visible.empty())
    {
        return;
    }

    const S32 max_top    = getRect().getHeight();
    const S32 icon_space = mSettings.mShowAvatars ? (CONSOLE_AVATAR_SIZE + CONSOLE_AVATAR_GAP) : 0;
    S32       y_bottom   = CONSOLE_BOTTOM_Y;
    S32       max_width  = 0;
    F32       max_alpha  = 0.0f;

    struct DrawItem
    {
        Row* row;
        F32  alpha;
    };
    std::vector<DrawItem> draw_items;
    draw_items.reserve(visible.size());

    for (const auto& entry : visible)
    {
        Row* row = findRowByEntryId(entry.mId);
        if (!row)
        {
            continue;
        }

        const S32 text_h     = row->mTextBox->getRect().getHeight();
        const S32 content_h  = mSettings.mShowAvatars ? llmax(text_h, CONSOLE_AVATAR_SIZE) : text_h;
        const S32 row_height = content_h + CONSOLE_PAD_TOP + CONSOLE_PAD_BOTTOM;

        if (!draw_items.empty() && y_bottom + row_height > max_top)
        {
            break;
        }

        const S32 row_w = llmin(row->mContentWidth, getRect().getWidth());
        row->mRowRect.setOriginAndSize(0, y_bottom, row_w, row_height);
        row->mLastAlpha = entry.mAlpha;

        const S32 text_left   = CONSOLE_PAD_LEFT + icon_space;
        const S32 text_bottom = y_bottom + CONSOLE_PAD_BOTTOM + (content_h - text_h);
        LLRect    text_rect   = row->mTextBox->getRect();
        text_rect.setOriginAndSize(text_left, text_bottom, text_rect.getWidth(), text_h);
        row->mTextBox->setRect(text_rect);
        row->mTextBox->setVisible(true);

        if (mSettings.mShowAvatars)
        {
            const S32 icon_bottom = y_bottom + CONSOLE_PAD_BOTTOM + content_h - CONSOLE_AVATAR_SIZE;
            LLRect    icon_rect;
            icon_rect.setOriginAndSize(CONSOLE_PAD_LEFT, icon_bottom, CONSOLE_AVATAR_SIZE, CONSOLE_AVATAR_SIZE);
            row->mAvatarIcon->setRect(icon_rect);
            row->mAvatarIcon->setVisible(true);
        }

        mVisibleRowRects.push_back(row->mRowRect);
        mVisibleEntryIds.push_back(row->mEntryId);
        draw_items.push_back({ row, entry.mAlpha });

        max_width = llmax(max_width, row_w);
        max_alpha = llmax(max_alpha, entry.mAlpha);
        y_bottom += row_height + CONSOLE_ROW_GAP;
    }

    if (draw_items.empty())
    {
        return;
    }

    const F32 bg_opacity = llclamp(gSavedSettings.getF32("ConsoleBackgroundOpacity"), 0.0f, 1.0f);
    LLColor4  base_bg    = LLUIColorTable::instance().getColor("ConsoleBackground").get();
    base_bg.mV[VALPHA] *= bg_opacity;

    if (mSettings.mClassicDrawMode)
    {
        const S32 block_bottom = CONSOLE_BOTTOM_Y;
        const S32 block_height = (y_bottom - CONSOLE_ROW_GAP) - block_bottom;
        LLColor4  bg_color     = base_bg;
        bg_color.mV[VALPHA] *= max_alpha;
        mBackgroundImage->draw(LLRect(0, block_bottom + block_height, max_width, block_bottom), bg_color);
    }

    for (const DrawItem& item : draw_items)
    {
        if (!mSettings.mClassicDrawMode)
        {
            LLColor4 bg_color = base_bg;
            bg_color.mV[VALPHA] *= item.alpha;
            mBackgroundImage->draw(item.row->mRowRect, bg_color);
        }

        LLViewDrawContext ctx(item.alpha);
        if (mSettings.mShowAvatars)
        {
            drawChild(item.row->mAvatarIcon);
        }
        drawChild(item.row->mTextBox);
    }

    mLayoutDirty = false;
}

VayuChatConsole::Row* VayuChatConsole::findAgentAvatarRowAt(S32 x, S32 y)
{
    if (!mSettings.mShowAvatars)
    {
        return nullptr;
    }

    for (const U64 id : mVisibleEntryIds)
    {
        Row* row = findRowByEntryId(id);
        if (!row || row->mData.mSourceType != CHAT_SOURCE_AGENT || row->mData.mFromId.isNull())
        {
            continue;
        }

        if (row->mAvatarIcon->getVisible() && row->mAvatarIcon->getRect().pointInRect(x, y))
        {
            return row;
        }
    }

    return nullptr;
}

bool VayuChatConsole::handleHover(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    if (findAgentAvatarRowAt(x, y))
    {
        if (LLWindow* window = getWindow())
        {
            window->setCursor(UI_CURSOR_HAND);
        }
        return true;
    }

    return LLUICtrl::handleHover(x, y, mask);
}

bool VayuChatConsole::handleMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    if (Row* row = findAgentAvatarRowAt(x, y))
    {
        mPressedAvatarId = row->mData.mFromId;
        gFocusMgr.setMouseCapture(this);
        return true;
    }

    return LLUICtrl::handleMouseDown(x, y, mask);
}

bool VayuChatConsole::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    if (mPressedAvatarId.notNull() && hasMouseCapture())
    {
        const LLUUID target = mPressedAvatarId;
        mPressedAvatarId.setNull();
        gFocusMgr.setMouseCapture(nullptr);

        if (Row* row = findAgentAvatarRowAt(x, y))
        {
            if (row->mData.mFromId == target)
            {
                LLAvatarActions::showProfile(target);
            }
        }
        return true;
    }

    return LLUICtrl::handleMouseUp(x, y, mask);
}

bool VayuChatConsole::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }

    if (Row* row = findAgentAvatarRowAt(x, y))
    {
        if (!row->mData.mSenderSlurl.empty())
        {
            const S32 text_x = x - row->mTextBox->getRect().mLeft;
            const S32 text_y = y - row->mTextBox->getRect().mBottom;
            row->mTextBox->createUrlContextMenu(text_x, text_y, row->mData.mSenderSlurl);
            return true;
        }
    }

    return LLUICtrl::handleRightMouseDown(x, y, mask);
}

bool VayuChatConsole::handleRightMouseUp(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLUICtrl::handleRightMouseUp(x, y, mask);
}

bool VayuChatConsole::handleMiddleMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLUICtrl::handleMiddleMouseDown(x, y, mask);
}

bool VayuChatConsole::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLUICtrl::handleDoubleClick(x, y, mask);
}

bool VayuChatConsole::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (!mSettings.mUseConsole || !mSettings.mShowConsole ||
        mSettings.mInteractionMode == VayuChatConsoleModel::InteractionMode::FullClickThrough)
    {
        return false;
    }
    return LLUICtrl::handleToolTip(x, y, mask);
}
