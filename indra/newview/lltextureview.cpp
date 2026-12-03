/**
 * @file lltextureview.cpp
 * @brief LLTextureView class implementation
 *
 * $LicenseInfo:firstyear=2001&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2012-2013, Linden Research, Inc.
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
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#include "llviewerprecompiledheaders.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <set>
#include <string_view>
#include <utility>

#include <fmt/format.h>

#include "lltextureview.h"
#include "pipeline.h"

#include "llrect.h"
#include "llerror.h"
#include "llfocusmgr.h"
#include "lllfsthread.h"
#include "llui.h"
#include "llimageworker.h"
#include "alvramusage.h"
#include "llrender.h"

#include "lltooltip.h"
#include "llappviewer.h"
#include "llmeshrepository.h"
#include "llselectmgr.h"
#include "llviewertexlayer.h"
#include "lltexturecache.h"
#include "lltexturefetch.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewerobjectlist.h"
#include "llviewertexture.h"
#include "llviewertexturelist.h"
#include "llviewerthrottle.h"
#include "llviewerwindow.h"
#include "llwindow.h"
#include "llvovolume.h"
#include "llviewerstats.h"
#include "llworld.h"

// For avatar texture view
#include "llvoavatarself.h"
#include "lltexlayer.h"

LLTextureView *gTextureView = NULL;

#define HIGH_PRIORITY 100000000.f

//static
std::set<LLViewerFetchedTexture*> LLTextureView::sDebugImages;

////////////////////////////////////////////////////////////////////////////

// Column layout — recomputed each frame in LLTextureView::draw() based on the
// current monospace font's metrics so widening the font doesn't make headers
// overlap each other or the per-row pip / progress-bar columns.
//
// The headers and the data rows are both generated from these widths, because
// hand-spacing a header to line up with a llformat() call is exactly the drift
// this view had: a comment once described columns the row no longer rendered,
// and nothing but a human reading both strings side by side could catch it.
// left_w is the bar/progress-bar block between col-1 and the state column.
static constexpr S32 UUID_W  = 7;
static constexpr S32 SIZE_W  = 9;  // "%4dx%-4d"
static constexpr S32 DISC_W  = 11; // "dis/des/req"
static constexpr S32 FMT_W   = 4;
static constexpr S32 JOB_W   = 4;
static constexpr S32 MEM_W   = 9;
static constexpr S32 VAREA_W = 9;

// A header built from the same field widths and alignment as the row it labels,
// so the labels land directly over their columns by construction.
enum class ColAlign
{
    Left,
    Right,
    Center
};

struct ColSpec
{
    const char* label;
    S32         width;
    ColAlign    align;
};

static std::string header_row(std::initializer_list<ColSpec> fields)
{
    std::string out;
    for (const auto& [label, width, align] : fields)
    {
        if (!out.empty())
        {
            out += ' ';
        }
        const std::string_view sv(label);
        const S32              len = static_cast<S32>(sv.size());
        const S32              pad = llmax(0, width - len);
        switch (align)
        {
            case ColAlign::Left:
                out.append(sv);
                out.append(pad, ' ');
                break;
            case ColAlign::Right:
                out.append(pad, ' ');
                out.append(sv);
                break;
            case ColAlign::Center:
            {
                const S32 left_pad = pad / 2;
                out.append(left_pad, ' ');
                out.append(sv);
                out.append(pad - left_pad, ' ');
                break;
            }
        }
    }
    return out;
}

static std::string col1_header()
{
    return header_row({ { "UUID", UUID_W, ColAlign::Left },
                        { "src", SIZE_W, ColAlign::Center },
                        { "live", SIZE_W, ColAlign::Center },
                        { "dis/des/req", DISC_W, ColAlign::Right } });
}

static std::string col1_row(std::string_view uuid, S32 sw, S32 sh, S32 lw, S32 lh, S32 dis, S32 des, S32 req)
{ return fmt::format("{:<{}} {:4d}x{:<4d} {:4d}x{:<4d} {:3d}/{:3d}/{:3d}", uuid, UUID_W, sw, sh, lw, lh, dis, des, req); }

static std::string title_string2("State");
static std::string title_string3("Pkt Bnd");

// Col-4 data, and the header aligned to it.
static std::string col4_row(std::string_view fmt, std::string_view job, S64 mem, F32 varea)
{ return fmt::format("{:<{}} {:<{}} {:>{}} {:>{}}", fmt, FMT_W, job, JOB_W, mem, MEM_W, static_cast<S32>(varea), VAREA_W); }

static std::string col4_header()
{
    return header_row({ { "fmt", FMT_W, ColAlign::Left },
                        { "job", JOB_W, ColAlign::Left },
                        { "mem", MEM_W, ColAlign::Right },
                        { "varea", VAREA_W, ColAlign::Right } });
}

// Cached because update_layout() and required_view_width() ask for these every
// frame. "[download]" is the label the progress-bar block lines up under, so it
// belongs on the col-1 header.
static const std::string& title_string1()
{
    static const std::string header = col1_header() + "  [download]";
    return header;
}

static const std::string& title_string4()
{
    static const std::string header = col4_header();
    return header;
}

// Short names for the block format the texture's storage actually holds, and for
// the role claim that decided it. A texture absent from here is either not
// compressed or has no role -- both worth being able to see at a glance, which
// is why the job column is here rather than only in the log.
static std::string storage_format_string(const LLViewerFetchedTexture* imagep)
{
    if (!imagep->hasGLTexture())
    {
        return "-";
    }
    switch (imagep->getGLTexture()->getStorageInternalFormat())
    {
        case GL_COMPRESSED_RGBA_S3TC_DXT1_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT:
            return "BC1";
        case GL_COMPRESSED_RGBA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT:
        case GL_COMPRESSED_RGBA_S3TC_DXT5_EXT:
        case GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT:
            return "BC3";
        case GL_COMPRESSED_RED_RGTC1:
        case GL_COMPRESSED_SIGNED_RED_RGTC1:
            return "BC4";
        case GL_COMPRESSED_RG_RGTC2:
        case GL_COMPRESSED_SIGNED_RG_RGTC2:
            return "BC5";
        case GL_COMPRESSED_RGBA_BPTC_UNORM:
        case GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM:
            return "BC7";
        default:
            return "raw";
    }
}

static std::string job_string(EVayuTextureJob job)
{
    switch (job)
    {
        case EVayuTextureJob::Albedo:
            return "alb";
        case EVayuTextureJob::RGBA:
            return "rgb";
        case EVayuTextureJob::LegacyMaterialNormal:
            return "nrm";
        case EVayuTextureJob::LegacySpecular:
            return "spc";
        case EVayuTextureJob::PBRNormal:
            return "pnrm";
        case EVayuTextureJob::MetallicRoughness:
            return "orm";
        case EVayuTextureJob::Emissive:
            return "emi";
        case EVayuTextureJob::Unknown:
            return "none";
        default:
            return "?";
    }
}

// Column layout — recomputed each frame in LLTextureView::draw() based on the
// current monospace font's metrics so widening the font doesn't make headers
// overlap each other or the per-row pip / progress-bar columns.
static S32 title_x1 = 0;
static S32 title_x2 = 460;
static S32 title_x3 = title_x2 + 40;
static S32 title_x4 = title_x3 + 46;
static S32 char_w = 8;
static S32 bar_left = 260;
static S32 bar_width = 100;
// Right-edge (in child local coords) of the widest status line drawn by
// LLGLTexMemBar / LLTextureStatusBar; published each frame in draw() and read
// on the next frame by required_view_width() so the parent view grows to fit.
static S32 mem_bar_w    = 0;
static S32 status_bar_w = 0;

static void update_layout()
{
    const LLFontGL* font = LLFontGL::getFontMonospace();
    char_w = llmax(1, font->getWidth("M"));

    // Align the progress bar with "[download]" in the column-1 header so the
    // bar sits where its label says.
    const size_t dl_pos = title_string1().find("[download]");
    if (dl_pos != std::string::npos)
    {
        bar_left  = font->getWidth(title_string1().substr(0, dl_pos));
        bar_width = font->getWidth(title_string1().substr(dl_pos));
    }
    else
    {
        bar_left = char_w * 26;
        bar_width = char_w * 10;
    }

    const S32 title1_w = font->getWidth(title_string1());
    // Two 6px pips with 14px spacing need ~50px regardless of font.
    const S32 pip_column_w = 50;

    title_x1 = 0;
    title_x2 = llmax(bar_left + bar_width + char_w * 2, title1_w + char_w);
    title_x3 = title_x2 + font->getWidth(title_string2) + char_w * 2;
    title_x4 = title_x3 + llmax(font->getWidth(title_string3), pip_column_w) + char_w * 2;
}

static S32 required_view_width()
{
    const LLFontGL* font = LLFontGL::getFontMonospace();
    const S32       col4_w    = llmax(font->getWidth(title_string4()), char_w * (FMT_W + 1 + JOB_W + 1 + MEM_W + 1 + VAREA_W));
    const S32       columns_w = title_x4 + col4_w;
    // Quantize status width upward to 4-char increments so single-digit counter
    // fluctuations don't jitter the console width frame-to-frame.
    const S32 raw_status_w = llmax(mem_bar_w, status_bar_w);
    const S32 step         = char_w * 4;
    const S32 quantized_w  = raw_status_w > 0 ? ((raw_status_w + step - 1) / step) * step : 0;
    const S32 content_w    = llmax(columns_w, llmax(quantized_w, char_w * 12));
    // arrange() pads with left=10 / right=2 around each child (12 total).
    return content_w + char_w + 12;
}

////////////////////////////////////////////////////////////////////////////

class LLTextureBar final : public LLView
{
public:
    AL_VIEW_TYPE(LLTextureBar, LLView);
    LLPointer<LLViewerFetchedTexture> mImagep;
    S32 mHilite;

public:
    struct Params : public LLInitParam::Block<Params, LLView::Params>
    {
        Mandatory<LLTextureView*> texture_view;
        Params()
        :   texture_view("texture_view")
        {
            changeDefault(mouse_opaque, false);
        }
    };
    LLTextureBar(const Params& p)
    :   LLView(p),
        mHilite(0),
        mTextureView(p.texture_view)
    {}

    virtual void draw() override;
    virtual bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    virtual LLRect getRequiredRect() override;   // Return the height of this object, given the set options.

private:
    LLTextureView* mTextureView;
};

void LLTextureBar::draw()
{
    if (!mImagep)
    {
        return;
    }

    LLColor4 color;
    if (mImagep->getID() == LLAppViewer::getTextureFetch()->mDebugID)
    {
        color = LLColor4::cyan2;
    }
    else if (mHilite)
    {
        S32 idx = llclamp(mHilite,1,3);
        if (idx==1) color = LLColor4::orange;
        else if (idx==2) color = LLColor4::yellow;
        else color = LLColor4::pink2;
    }
    else if (mImagep->mDontDiscard)
    {
        color = LLColor4::green4;
    }
    else if (mImagep->getMaxVirtualSize() <= 0.0f)
    {
        color = LLColor4::grey; color[VALPHA] = .7f;
    }
    else
    {
        color = LLColor4::white; color[VALPHA] = .7f;
    }

    // We need to draw:
    // The texture UUID or name
    // The progress bar for the texture, highlighted if it's being download
    // Various numerical stats.
    std::string tex_str;
    S32 left, right;
    S32 top = 0;
    S32 bottom = top + 6;
    LLColor4 clr;

    LLGLSUIDefault gls_ui;

    // UUID, source size, resident size, discard (desired)
    //
    // mFullWidth/mFullHeight rather than getWidth()/getHeight(): those report
    // the size resident AFTER the discard shift, so a texture held at discard 2
    // reads 512x256 whether it arrived as 2048x1024 or as 512x256, and the two
    // need telling apart to answer "why is this soft". Zero source dimensions
    // mean nothing has arrived yet, which the mem column already reports.
    char uuid_buf[UUID_STR_LENGTH];
    mImagep->getID().to_chars(uuid_buf);
    const std::string_view uuid_str(uuid_buf, UUID_W);

    const S32 src_w  = mImagep->getFullWidth();
    const S32 src_h  = mImagep->getFullHeight();
    const S32 live_w = mImagep->getWidth();
    const S32 live_h = mImagep->getHeight();

    tex_str = col1_row(uuid_str, src_w, src_h, live_w, live_h, mImagep->getDiscardLevel(), mImagep->mDesiredDiscardLevel,
                       mImagep->mRequestedDiscardLevel);

    LLFontGL::getFontMonospace()->renderUTF8(tex_str, 0, title_x1, getRect().getHeight(),
                                     color, LLFontGL::LEFT, LLFontGL::TOP);

    // State
    // Hack: mirrored from lltexturefetch.cpp
    struct
    {
        const std::string desc;
        LLColor4          color;
    } fetch_state_desc[] = {
        { "---", LLColor4::red },    // INVALID
        { "INI", LLColor4::white },  // INIT
        { "DSK", LLColor4::cyan },   // LOAD_FROM_TEXTURE_CACHE
        { "DSK", LLColor4::blue },   // CACHE_POST
        { "NET", LLColor4::green },  // LOAD_FROM_NETWORK
        { "HTW", LLColor4::green },  // WAIT_HTTP_RESOURCE
        { "HTW", LLColor4::green },  // WAIT_HTTP_RESOURCE2
        { "REQ", LLColor4::yellow }, // SEND_HTTP_REQ
        { "HTP", LLColor4::green },  // WAIT_HTTP_REQ
        { "DEC", LLColor4::yellow }, // DECODE_IMAGE
        { "DEU", LLColor4::green },  // DECODE_IMAGE_UPDATE
        { "WRT", LLColor4::purple }, // WRITE_TO_CACHE
        { "WWT", LLColor4::orange }, // WAIT_ON_WRITE
        { "END", LLColor4::red },    // DONE
#define LAST_STATE 13
        { "CRE", LLColor4::magenta }, // LAST_STATE+1
        { "FUL", LLColor4::green },   // LAST_STATE+2
        { "BAD", LLColor4::red },     // LAST_STATE+3
        { "MIS", LLColor4::red },     // LAST_STATE+4
        { "---", LLColor4::white },   // LAST_STATE+5
    };
    const S32 fetch_state_desc_size = (S32)LL_ARRAY_SIZE(fetch_state_desc);
    S32 state =
        mImagep->mNeedsCreateTexture ? LAST_STATE+1 :
        mImagep->mFullyLoaded ? LAST_STATE+2 :
        mImagep->mMinDiscardLevel > 0 ? LAST_STATE+3 :
        mImagep->mIsMissingAsset ? LAST_STATE+4 :
        !mImagep->mIsFetching ? LAST_STATE+5 :
        mImagep->mFetchState;
    state = llclamp(state,0,fetch_state_desc_size-1);

    LLFontGL::getFontMonospace()->renderUTF8(fetch_state_desc[state].desc, 0, title_x2, getRect().getHeight(),
                                     fetch_state_desc[state].color,
                                     LLFontGL::LEFT, LLFontGL::TOP);
    gGL.getTextureSlot(0)->unbind();

    // Draw the progress bar (column / width set in update_layout()).
    left = bar_left;
    right = left + bar_width;

    gGL.color4f(0.f, 0.f, 0.f, 0.75f);
    gl_rect_2d(left, top, right, bottom);

    // Clamp: mDownloadProgress can temporarily exceed 1.0 mid-fetch; an unclamped
    // value paints the blue bar far past its column.
    F32 data_progress = llclamp(mImagep->mDownloadProgress, 0.f, 1.f);

    if (data_progress > 0.0f)
    {
        // Downloaded bytes
        right = left + llfloor(data_progress * (F32)bar_width);
        if (right > left)
        {
            gGL.color4f(0.f, 0.f, 1.f, 0.75f);
            gl_rect_2d(left, top, right, bottom);
        }
    }

    S32 pip_width = 6;
    S32 pip_space = 14;
    S32 pip_x = title_x3 + pip_space/2;

    // Draw the packet pip
    const F32 pip_max_time = 5.f;
    F32 last_event = mImagep->mLastPacketTimer.getElapsedTimeF32();
    if (last_event < pip_max_time)
    {
        clr = LLColor4::white;
    }
    else
    {
        last_event = mImagep->mRequestDeltaTime;
        if (last_event < pip_max_time)
        {
            clr = LLColor4::green;
        }
        else
        {
            last_event = mImagep->mFetchDeltaTime;
            if (last_event < pip_max_time)
            {
                clr = LLColor4::yellow;
            }
        }
    }
    if (last_event < pip_max_time)
    {
        clr.setAlpha(1.f - last_event/pip_max_time);
        gGL.color4fv(clr.mV);
        gl_rect_2d(pip_x, top, pip_x + pip_width, bottom);
    }
    pip_x += pip_width + pip_space;

    // we don't want to show bind/resident pips for textures using the default texture
    if (mImagep->hasGLTexture())
    {
        // Draw the bound pip
        last_event = mImagep->getTimePassedSinceLastBound();
        if (last_event < 1.f)
        {
            clr = mImagep->getMissed() ? LLColor4::red : LLColor4::magenta1;
            clr.setAlpha(1.f - last_event);
            gGL.color4fv(clr.mV);
            gl_rect_2d(pip_x, top, pip_x + pip_width, bottom);
        }
    }
    pip_x += pip_width + pip_space;


    {
        LLGLSUIDefault gls_ui;
        // draw the image size at the end
        {
            // mem is what the live texture costs; varea is the on-screen area the
            // LOD system believes the texture is worth, which is the number the
            // discard level is computed from (llviewertexture.cpp: the
            // log(mTexelsPerImage / mMaxVirtualSize) branch). Seeing them apart is
            // how a wrong estimate becomes visible: varea far below the src area
            // of something filling the screen.
            std::string num_str = col4_row(storage_format_string(mImagep),
                                           job_string(mImagep->getTextureJob()),
                                           mImagep->hasGLTexture() ? mImagep->getTextureMemory().value() : (S64)0,
                                           mImagep->getMaxVirtualSize());
            LLFontGL::getFontMonospace()->renderUTF8(num_str, 0, title_x4, getRect().getHeight(), color,
                                            LLFontGL::LEFT, LLFontGL::TOP);
        }
    }

}

bool LLTextureBar::handleMouseDown(S32 x, S32 y, MASK mask)
{
    // Plain ALT on a row filters the console to that texture UUID; all other
    // clicks pass through to the world.
    if ((mask & (MASK_CONTROL | MASK_SHIFT | MASK_ALT)) == MASK_ALT)
    {
        if (mImagep)
        {
            std::string id;
            mImagep->getID().toString(id);
            mTextureView->mFilter = id;
            mTextureView->setFirstRow(0);
            mTextureView->mFreezeView = false;
            mTextureView->setFocus(true);
        }
        return true;
    }
    return false;
}

LLRect LLTextureBar::getRequiredRect()
{
    LLRect rect;
    // One line of text plus the 6px progress bar at the bottom; keep a small floor
    // so tiny fonts still leave room for the pip drawing at y=0..6.
    rect.mTop = llmax(LLFontGL::getFontMonospace()->getLineHeight(), 8);
    return rect;
}

////////////////////////////////////////////////////////////////////////////

class LLAvatarTexBar final : public LLView
{
public:
    AL_VIEW_TYPE(LLAvatarTexBar, LLView);
    struct Params : public LLInitParam::Block<Params, LLView::Params>
    {
        Mandatory<LLTextureView*>   texture_view;
        Params()
        :   texture_view("texture_view")
        {
            S32 line_height = LLFontGL::getFontMonospace()->getLineHeight();
            changeDefault(rect, LLRect(0,0,100,line_height * 4));
        }
    };

    LLAvatarTexBar(const Params& p)
    :   LLView(p),
        mTextureView(p.texture_view)
    {}

    virtual void draw() override;
    virtual bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    virtual LLRect getRequiredRect() override;   // Return the height of this object, given the set options.

private:
    LLTextureView* mTextureView;
};

static S32 avatar_bar_height()
{
    if (!gSavedSettings.getBOOL("DebugAvatarRezTime"))
    {
        return 0;
    }

    LLVOAvatarSelf* avatarp = gAgentAvatarp;
    if (!avatarp)
    {
        return 0;
    }

    // Count exactly what LLAvatarTexBar::draw() renders: one line per baked
    // layerset that has a viewer composite buffer, plus the two header lines.
    S32 line_count = 0;
    for (const LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::BakedEntry& baked_entry :
         LLAvatarAppearance::getDictionary()->getBakedTextures())
    {
        const LLViewerTexLayerSet* layerset = avatarp->debugGetLayerSet(baked_entry.mIndex);
        if (!layerset || !layerset->getViewerComposite())
        {
            continue;
        }
        ++line_count;
    }
    line_count += 2; // header_text + section_text
    return LLFontGL::getFontMonospace()->getLineHeight() * line_count;
}

void LLAvatarTexBar::draw()
{
    if (!gSavedSettings.getBOOL("DebugAvatarRezTime")) return;

    LLVOAvatarSelf* avatarp = gAgentAvatarp;
    if (!avatarp) return;

    const S32 line_height = LLFontGL::getFontMonospace()->getLineHeight();
    const S32 v_offset = 0;
    const S32 l_offset = 3;

    //----------------------------------------------------------------------------
    LLGLSUIDefault gls_ui;
    LLColor4 color;

    U32 line_num = 1;
    for (const LLAvatarAppearanceDefines::LLAvatarAppearanceDictionary::BakedEntry& baked_entry : LLAvatarAppearance::getDictionary()->getBakedTextures())
    {
        const LLAvatarAppearanceDefines::EBakedTextureIndex baked_index = baked_entry.mIndex;
        const LLViewerTexLayerSet *layerset = avatarp->debugGetLayerSet(baked_index);
        if (!layerset) continue;
        const LLViewerTexLayerSetBuffer *layerset_buffer = layerset->getViewerComposite();
        if (!layerset_buffer) continue;

        LLColor4 text_color = LLColor4::white;

        std::string text = layerset_buffer->dumpTextureInfo();
        LLFontGL::getFontMonospace()->renderUTF8(text, 0, l_offset, v_offset + line_height*line_num,
                                                 text_color, LLFontGL::LEFT, LLFontGL::TOP); //, LLFontGL::BOLD, LLFontGL::DROP_SHADOW_SOFT);
        line_num++;
    }
    const U32 texture_timeout = gSavedSettings.getU32("AvatarBakedTextureUploadTimeout");
    const U32 override_tex_discard_level = gSavedSettings.getU32("TextureDiscardLevel");

    LLColor4 header_color(1.f, 1.f, 1.f, 0.9f);

    const std::string texture_timeout_str = texture_timeout ? llformat("%d", texture_timeout) : "Disabled";
    const std::string override_tex_discard_level_str = override_tex_discard_level ? llformat("%d",override_tex_discard_level) : "Disabled";
    std::string header_text = llformat("[ Timeout('AvatarBakedTextureUploadTimeout'):%s ] [ LOD_Override('TextureDiscardLevel'):%s ]", texture_timeout_str.c_str(), override_tex_discard_level_str.c_str());
    LLFontGL::getFontMonospace()->renderUTF8(header_text, 0, l_offset, v_offset + line_height*line_num,
                                             header_color, LLFontGL::LEFT, LLFontGL::TOP); //, LLFontGL::BOLD, LLFontGL::DROP_SHADOW_SOFT);
    line_num++;
    std::string section_text = "Avatar Textures Information:";
    LLFontGL::getFontMonospace()->renderUTF8(section_text, 0, 0, v_offset + line_height*line_num,
                                             header_color, LLFontGL::LEFT, LLFontGL::TOP, LLFontGL::BOLD, LLFontGL::DROP_SHADOW_SOFT);
}

bool LLAvatarTexBar::handleMouseDown(S32 x, S32 y, MASK mask)
{ return false; }

LLRect LLAvatarTexBar::getRequiredRect()
{
    LLRect rect;
    rect.mTop = avatar_bar_height();
    return rect;
}

////////////////////////////////////////////////////////////////////////////

class LLGLTexMemBar final : public LLView
{
public:
    AL_VIEW_TYPE(LLGLTexMemBar, LLView);
    struct Params : public LLInitParam::Block<Params, LLView::Params>
    {
        Mandatory<LLTextureView*>   texture_view;
        Params()
        :   texture_view("texture_view")
        {
            S32 line_height = LLFontGL::getFontMonospace()->getLineHeight();
            changeDefault(rect, LLRect(0, 0, 0, line_height * LLTextureView::MEM_BAR_LINES));
        }
    };

    LLGLTexMemBar(const Params& p)
    :   LLView(p),
        mTextureView(p.texture_view)
    {}

    virtual void draw() override;
    virtual bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    virtual LLRect getRequiredRect() override;   // Return the height of this object, given the set options.

private:
    LLTextureView* mTextureView;
};

void LLGLTexMemBar::draw()
{
    F32 discard_bias = LLViewerTexture::sDesiredDiscardBias;
    F32 cache_usage = (F32)LLAppViewer::getTextureCache()->getUsage() / (F32)(1024 * 1024);
    F32 cache_max_usage = (F32)LLAppViewer::getTextureCache()->getMaxUsage() / (F32)(1024 * 1024);
    S32 line_height = LLFontGL::getFontMonospace()->getLineHeight();
    S32 v_offset = 0;
    F32Bytes total_texture_downloaded = gTotalTextureData;
    F32Bytes total_object_downloaded = gTotalObjectData;
    U32 total_http_requests = LLAppViewer::getTextureFetch()->getTotalNumHTTPRequests();
    U32 total_active_cached_objects = LLWorld::getInstance()->getNumOfActiveCachedObjects();
    U32 total_objects = gObjectList.getNumObjects();
    F32 x_right = 0.0;
    // Right-edge of the widest status line drawn this frame; published to the
    // file-scope max_status_w at the bottom so the view grows to fit.
    S32 widest = 0;
    const LLFontGL* font_mono = LLFontGL::getFontMonospace();

    U32 image_count = gTextureList.getNumImages();
    U32 raw_image_count = 0;
    U64 raw_image_bytes = 0;

    U32 saved_raw_image_count = 0;
    U64 saved_raw_image_bytes = 0;

    U32 aux_raw_image_count = 0;
    U64 aux_raw_image_bytes = 0;

    for (auto& image : gTextureList)
    {
        const LLImageRaw* raw_image = image->getRawImage();

        if (raw_image)
        {
            raw_image_count++;
            raw_image_bytes += raw_image->getDataSize();
        }

        raw_image = image->getSavedRawImage();
        if (raw_image)
        {
            saved_raw_image_count++;
            saved_raw_image_bytes += raw_image->getDataSize();
        }

        raw_image = image->getAuxRawImage();
        if (raw_image)
        {
            aux_raw_image_count++;
            aux_raw_image_bytes += raw_image->getDataSize();
        }
    }

   F64 raw_image_bytes_MB = raw_image_bytes / (1024.0 * 1024.0);
   F64 saved_raw_image_bytes_MB = saved_raw_image_bytes / (1024.0 * 1024.0);
   F64 aux_raw_image_bytes_MB = aux_raw_image_bytes / (1024.0 * 1024.0);
   constexpr F64 MB = 1024.0 * 1024.0;
   const ALVRAMUsage vram = ALVRAMUsage::current();

    //----------------------------------------------------------------------------
    LLGLSUIDefault gls_ui;
    LLColor4 text_color(1.f, 1.f, 1.f, 0.75f);
    LLColor4 color;

    std::string text = "";

    LLTrace::Recording& recording = LLViewerStats::instance().getRecording();

    F64 cacheHits     = recording.getSampleCount(LLTextureFetch::sCacheHit);
    F64 cacheAttempts = recording.getSampleCount(LLTextureFetch::sCacheAttempt);

    F32 cacheHitRate = (cacheAttempts > 0.0) ? F32((cacheHits / cacheAttempts) * 100.0f) : 0.0f;

    U32 cacheReadLatMin = U32(recording.getMin(LLTextureFetch::sCacheReadLatency).value() * 1000.0f);
    U32 cacheReadLatMed = U32(recording.getMean(LLTextureFetch::sCacheReadLatency).value() * 1000.0f);
    U32 cacheReadLatMax = U32(recording.getMax(LLTextureFetch::sCacheReadLatency).value() * 1000.0f);

    U32 texDecodeLatMin = U32(recording.getMin(LLTextureFetch::sTexDecodeLatency).value() * 1000.0f);
    U32 texDecodeLatMed = U32(recording.getMean(LLTextureFetch::sTexDecodeLatency).value() * 1000.0f);
    U32 texDecodeLatMax = U32(recording.getMax(LLTextureFetch::sTexDecodeLatency).value() * 1000.0f);

    U32 texFetchLatMin = U32(recording.getMin(LLTextureFetch::sTexFetchLatency).value() * 1000.0f);
    U32 texFetchLatMed = U32(recording.getMean(LLTextureFetch::sTexFetchLatency).value() * 1000.0f);
    U32 texFetchLatMax = U32(recording.getMax(LLTextureFetch::sTexFetchLatency).value() * 1000.0f);

    // Parent LLContainerView already paints the full-rect background; this bar's
    // required height (see getRequiredRect) covers all seven status lines below.
    // The two video memory lines are formatted into a buffer of the frame's, not a string.
    std::array<char, 384> line;
    {
        // What the bias works from: the VRAM detected, the budget, the target it keeps used under, used and free.
        F32 budget = 0.f;
        F32 target = 0.f;
        LLViewerTexture::getVRAMBudget(budget, target);
        const F64 used = vram.total() / MB;
        const auto out = fmt::format_to_n(line.data(), line.size(),
                                          "VRAM: {} MB  Budget: {:.0f}  Target: {:.0f}  Used: {:.0f}  Free: {:.0f} MB  "
                                          "Bias: {:.2f}  Sys Free: {} MB  Cache: {:.1f}/{:.1f} MB",
                                          gGLManager.mVRAM, budget, target, used, target - used, discard_bias,
                                          LLMemory::getAvailableMemKB().valueInUnits<LLUnits::Megabytes>(), cache_usage,
                                          cache_max_usage);
        const std::string_view status(line.data(), std::min(out.size, line.size()));
        widest = llmax(widest, font_mono->getWidth(status));
        font_mono->renderUTF8(status, 0, 0, v_offset + line_height * 7, text_color, LLFontGL::LEFT, LLFontGL::TOP);
    }

    text = llformat("Images: %d   Raw: %d (%.2f MB)  Saved: %d (%.2f MB) Aux: %d (%.2f MB)", image_count, raw_image_count, raw_image_bytes_MB,
        saved_raw_image_count, saved_raw_image_bytes_MB,
        aux_raw_image_count, aux_raw_image_bytes_MB);
    widest = llmax(widest, font_mono->getWidth(text));
    font_mono->renderUTF8(text, 0, 0, v_offset + line_height * 6, text_color, LLFontGL::LEFT, LLFontGL::TOP);

    {
        // What used is made of, each allocation once: the textures of each kind, the render targets with the
        // transient pool's share of them, the reflection and hero probes' arrays with the count of reflection probes,
        // geometry with the pool's share, and the other buffers.
        const auto out = fmt::format_to_n(
            line.data(), line.size(),
            "Streamed: {:.1f}  Other: {:.1f}  Targets: {:.1f} (pool {:.1f})  Probes: {:.1f} ({} reflection)  "
            "Geometry: {:.1f} (pool {:.1f})  Buffers: {:.1f}  Total: {:.1f} MB",
            vram.mStreamedTextures / MB, vram.mOtherTextures / MB, vram.mRenderTargets / MB,
            gPipeline.mTransientTargets.stats().mBytes / MB, vram.mReflectionProbes / MB,
            gPipeline.mReflectionMapManager.probeCount(), vram.mGeometry / MB, vram.mGeometryPooled / MB,
            vram.mGPUBuffers / MB, vram.total() / MB);
        const std::string_view classes(line.data(), std::min(out.size, line.size()));
        widest = llmax(widest, font_mono->getWidth(classes));
        font_mono->renderUTF8(classes, 0, 0, v_offset + line_height * 5, text_color, LLFontGL::LEFT, LLFontGL::TOP);
    }

    U32 cache_read(0U), cache_write(0U), res_wait(0U);
    LLAppViewer::getTextureFetch()->getStateStats(&cache_read, &cache_write, &res_wait);

    text = llformat("Net Tot Tex: %.1f MB Tot Obj: %.1f MB #Objs/#Cached: %d/%d Tot Htp: %d Cread: %u Cwrite: %u Rwait: %u",
                    total_texture_downloaded.valueInUnits<LLUnits::Megabytes>(),
                    total_object_downloaded.valueInUnits<LLUnits::Megabytes>(),
                    total_objects,
                    total_active_cached_objects,
                    total_http_requests,
                    cache_read,
                    cache_write,
                    res_wait);
    widest = llmax(widest, font_mono->getWidth(text));
    font_mono->renderUTF8(text, 0, 0, v_offset + line_height * 4, text_color, LLFontGL::LEFT, LLFontGL::TOP);

    text = llformat("CacheHitRate: %3.2f Read: %d/%d/%d Decode: %d/%d/%d Fetch: %d/%d/%d",
                    cacheHitRate,
                    cacheReadLatMin,
                    cacheReadLatMed,
                    cacheReadLatMax,
                    texDecodeLatMin,
                    texDecodeLatMed,
                    texDecodeLatMax,
                    texFetchLatMin,
                    texFetchLatMed,
                    texFetchLatMax);

    widest = llmax(widest, font_mono->getWidth(text));
    font_mono->renderUTF8(text, 0, 0, v_offset + line_height * 3, text_color, LLFontGL::LEFT, LLFontGL::TOP);

    //----------------------------------------------------------------------------

    text = llformat("Textures: %d Fetch: %d(%d) Cache R/W: %d/%d LFS:%d RAW:%d HTP:%d DEC:%d CRE:%d ",
                    gTextureList.getNumImages(),
                    LLAppViewer::getTextureFetch()->getNumRequests(), LLAppViewer::getTextureFetch()->getNumDeletes(),
                    LLAppViewer::getTextureCache()->getNumReads(), LLAppViewer::getTextureCache()->getNumWrites(),
                    LLLFSThread::sLocal->getPending(),
                    LLImageRaw::sRawImageCount.load(std::memory_order_relaxed),
                    LLAppViewer::getTextureFetch()->getNumHTTPRequests(),
                    LLAppViewer::getImageDecodeThread()->getPending(),
                    gTextureList.mCreateTextureList.size());

    x_right = 550.0f;
    font_mono->renderUTF8(text, 0, 0.f, (F32)(v_offset + line_height * 2), text_color, LLFontGL::LEFT, LLFontGL::TOP, LLFontGL::NORMAL,
                          LLFontGL::NO_SHADOW, S32_MAX, S32_MAX, &x_right);

    F32Kilobits bandwidth(LLAppViewer::getTextureFetch()->getTextureBandwidth());
    F32Kilobits max_bandwidth(LLViewerThrottle::getMaxBandwidthKbps());
    color = bandwidth > max_bandwidth ? LLColor4::red : bandwidth > max_bandwidth*.75f ? LLColor4::yellow : text_color;
    color[VALPHA] = text_color[VALPHA];
    text = llformat("BW:%.0f/%.0f",bandwidth.value(), max_bandwidth.value());
    // x_right is the right-edge of the previous main segment; BW is drawn at it.
    widest = llmax(widest, (S32)x_right + font_mono->getWidth(text));
    font_mono->renderUTF8(text, 0, (S32)x_right, v_offset + line_height * 2, color, LLFontGL::LEFT, LLFontGL::TOP);

    // Mesh status line
    text = llformat("Mesh: Reqs(Tot/Htp/Big): %u/%u/%u Rtr/Err: %u/%u Cread/Cwrite: %u/%u Low/At/High: %d/%d/%d",
                    LLMeshRepository::sMeshRequestCount.load(), LLMeshRepository::sHTTPRequestCount.load(),
                    LLMeshRepository::sHTTPLargeRequestCount.load(),
                    LLMeshRepository::sHTTPRetryCount.load(), LLMeshRepository::sHTTPErrorCount.load(),
                    LLMeshRepository::sCacheReads.load(), LLMeshRepository::sCacheWrites.load(),
                    LLMeshRepoThread::sRequestLowWater.load(), LLMeshRepoThread::sRequestWaterLevel.load(),
                    LLMeshRepoThread::sRequestHighWater.load());
    widest = llmax(widest, font_mono->getWidth(text));
    font_mono->renderUTF8(text, 0, 0, v_offset + line_height, text_color, LLFontGL::LEFT, LLFontGL::TOP);

    // Publish for next frame's required_view_width().
    mem_bar_w = widest;
}

bool LLGLTexMemBar::handleMouseDown(S32 x, S32 y, MASK mask)
{ return false; }

LLRect LLGLTexMemBar::getRequiredRect()
{
    LLRect rect;
    // draw() renders seven status lines at v_offset + line_height * (1..7).
    rect.mTop = LLFontGL::getFontMonospace()->getLineHeight() * LLTextureView::MEM_BAR_LINES;
    return rect;
}
////////////////////////////////////////////////////////////////////////////

// Filter / page indicator on the top line, and the texture table column headers
// on the bottom line so headers sit directly above the texture rows.
class LLTextureStatusBar final : public LLView
{
public:
    AL_VIEW_TYPE(LLTextureStatusBar, LLView);
    struct Params : public LLInitParam::Block<Params, LLView::Params>
    {
        Mandatory<LLTextureView*> texture_view;
        Params() : texture_view("texture_view") { changeDefault(mouse_opaque, true); }
    };

    LLTextureStatusBar(const Params& p) : LLView(p), mTextureView(p.texture_view) {}

    void   draw() override;
    bool   handleMouseDown(S32 x, S32 y, MASK mask) override;
    LLRect getRequiredRect() override;

private:
    LLTextureView* mTextureView;
};

void LLTextureStatusBar::draw()
{
    const LLFontGL*   font_mono   = LLFontGL::getFontMonospace();
    const S32         line_height = font_mono->getLineHeight();
    const S32         first       = mTextureView->mRowCount ? mTextureView->mFirstRow + 1 : 0;
    const S32         last        = llmin(mTextureView->mFirstRow + mTextureView->rowsPerPage(), mTextureView->mRowCount);
    const bool        focused     = mTextureView->hasFocus();
    const bool        paused      = LLAppViewer::getTextureFetch()->mDebugPause;
    const bool        frozen      = mTextureView->mFreezeView;
    const char*       focus_tag   = focused ? "[FOCUSED - Esc to walk]" : "(click here to type)";
    const std::string filter_str = mTextureView->mFilter.empty() ? "(all)" : (mTextureView->mFilter + (focused ? "_" : ""));
    const std::string status_line = fmt::format("[Filter: {}]  [Rows {}-{} of {}]  [Sort: {}]{}{}  {}", filter_str, first, last,
                                                mTextureView->mRowCount, mTextureView->mOrderFetch ? "fetch priority" : "virtual area",
                                                paused ? "  [PAUSED]" : "", frozen ? "  [FROZEN]" : "", focus_tag);
    status_bar_w                  = font_mono->getWidth(status_line);
    font_mono->renderUTF8(status_line, 0, 0, line_height * 2, focused ? LLColor4::cyan : LLColor4::white, LLFontGL::LEFT, LLFontGL::TOP);

    const LLColor4 header_color(1.f, 1.f, 1.f, 0.75f);
    font_mono->renderUTF8(title_string1(), 0, title_x1, line_height, header_color, LLFontGL::LEFT, LLFontGL::TOP);
    font_mono->renderUTF8(title_string2, 0, title_x2, line_height, header_color, LLFontGL::LEFT, LLFontGL::TOP);
    font_mono->renderUTF8(title_string3, 0, title_x3, line_height, header_color, LLFontGL::LEFT, LLFontGL::TOP);
    font_mono->renderUTF8(title_string4(), 0, title_x4, line_height, header_color, LLFontGL::LEFT, LLFontGL::TOP);
}

bool LLTextureStatusBar::handleMouseDown(S32 x, S32 y, MASK mask)
{
    mTextureView->setFocus(true);
    return true;
}

LLRect LLTextureStatusBar::getRequiredRect()
{
    LLRect rect;
    rect.mTop = LLFontGL::getFontMonospace()->getLineHeight() * LLTextureView::STATUS_LINES;
    return rect;
}

////////////////////////////////////////////////////////////////////////////

LLTextureView::LLTextureView(const LLTextureView::Params& p) :
    LLContainerView(p),
    mFreezeView(false),
    mOrderFetch(false),
    mPrintList(false),
    mFilter(),
    mFirstRow(0),
    mRowCount(0),
    mNumTextureBars(0)
{
    setVisible(false);

    setDisplayChildren(true);
    mGLTexMemBar = 0;
    mAvatarTexBar = 0;
    mStatusBar    = 0;
}

LLTextureView::~LLTextureView()
{
    // Children all cleaned up by default view destructor.
    delete mGLTexMemBar;
    mGLTexMemBar = 0;

    delete mAvatarTexBar;
    mAvatarTexBar = 0;
}

struct KillView
{
    void operator()(LLView* viewp)
    {
        viewp->getParent()->removeChild(viewp);
        viewp->die();
    }
};

void LLTextureView::draw()
{
    if (!mFreezeView)
    {
        // Recompute column positions for the current font, then make sure this
        // view is wide enough to hold all the content + LLContainerView padding,
        // clamped to the available parent width so it doesn't overflow off-screen.
        update_layout();
        S32 req_w = required_view_width();
        if (getParent())
        {
            req_w = llmin(req_w, llmax(200, getParent()->getRect().getWidth() - getRect().mLeft));
        }
        if (getRect().getWidth() != req_w)
        {
            LLRect r = getRect();
            r.mRight = r.mLeft + req_w;
            setRect(r);
        }

        for_each(mTextureBars.begin(), mTextureBars.end(), KillView());
        mTextureBars.clear();

        if (mGLTexMemBar)
        {
            removeChild(mGLTexMemBar);
            mGLTexMemBar->die();
            mGLTexMemBar = 0;
        }

        if (mAvatarTexBar)
        {
            removeChild(mAvatarTexBar);
            mAvatarTexBar->die();
            mAvatarTexBar = 0;
        }

        if (mStatusBar)
        {
            removeChild(mStatusBar);
            mStatusBar->die();
            mStatusBar = 0;
        }

        // Collect selected and hovered object textures once per frame rather than
        // walking the selection for every texture in gTextureList.
        static std::vector<const LLViewerTexture*> selected_images;
        static std::vector<const LLViewerTexture*> hovered_images;
        selected_images.clear();
        hovered_images.clear();

        if (!mOrderFetch)
        {
            if (LLSelectMgr::getInstance())
            {
                struct CollectSelected : public LLSelectedTEFunctor
                {
                    bool apply(LLViewerObject* object, S32 te) override
                    {
                        selected_images.push_back(object->getTEImage(te));
                        return false;
                    }
                } collect_selected;
                LLSelectMgr::getInstance()->getSelection()->applyToTEs(&collect_selected, false);
                std::sort(selected_images.begin(), selected_images.end());
                selected_images.erase(std::unique(selected_images.begin(), selected_images.end()), selected_images.end());
            }

            if (LLSelectNode* hover_node = LLSelectMgr::instance().getHoverNode())
            {
                if (LLViewerObject* objectp = hover_node->getObject())
                {
                    const S32 tex_count = objectp->getNumTEs();
                    for (S32 i = 0; i < tex_count; ++i)
                    {
                        hovered_images.push_back(objectp->getTEImage(i));
                    }
                    std::sort(hovered_images.begin(), hovered_images.end());
                    hovered_images.erase(std::unique(hovered_images.begin(), hovered_images.end()), hovered_images.end());
                }
            }
        }

        struct DisplayRow
        {
            LLViewerFetchedTexture* imagep;
            F32                     varea;
            U32                     fetch_pri;
            S32                     hilite;
            bool                    has_fetcher;
        };
        static std::vector<DisplayRow> display_rows;
        display_rows.clear();

        if (mPrintList)
        {
            LL_INFOS() << "ID\tMEM\tBOOST\tPRI\tWIDTH\tHEIGHT\tDISCARD" << LL_ENDL;
        }

        for (LLViewerTextureList::image_table_t::const_iterator iter = gTextureList.begin();
             iter != gTextureList.end(); )
        {
            LLViewerFetchedTexture* imagep = *iter++;
            if (!imagep->hasFetcher() && !imagep->hasGLTexture() && imagep->getMaxVirtualSize() <= 0.0f)
            {
                continue;
            }

            const S32 cur_discard     = imagep->getDiscardLevel();
            const S32 desired_discard = imagep->mDesiredDiscardLevel;

            if (mPrintList)
            {
                S32 tex_mem = imagep->hasGLTexture() ? imagep->getTextureMemory().value() : 0 ;
                LL_INFOS() << imagep->getID()
                        << "\t" << tex_mem
                        << "\t" << imagep->getBoostLevel()
                        << "\t" << imagep->getMaxVirtualSize()
                        << "\t" << imagep->getWidth()
                        << "\t" << imagep->getHeight()
                        << "\t" << cur_discard
                        << LL_ENDL;
            }

            if (!matchesFilter(imagep))
            {
                continue;
            }

            S32 hilite = 0;
            if (sDebugImages.find(imagep) != sDebugImages.end())
            {
                hilite = 3;
            }
            else if (!mOrderFetch)
            {
                const LLViewerTexture* tex_key = imagep;
                if (std::binary_search(selected_images.begin(), selected_images.end(), tex_key))
                {
                    hilite = 2;
                }
                else if ((cur_discard < 0 || desired_discard < cur_discard) &&
                         std::binary_search(hovered_images.begin(), hovered_images.end(), tex_key))
                {
                    hilite = 1;
                }
            }

            display_rows.push_back({ imagep, imagep->getMaxVirtualSize(), imagep->getFetchPriority(), hilite, imagep->hasFetcher() });
        }

        if (mPrintList)
        {
            mPrintList = false;
        }

        std::sort(display_rows.begin(), display_rows.end(),
                  [order_fetch = mOrderFetch](const DisplayRow& a, const DisplayRow& b)
                  {
                      if (a.hilite != b.hilite)
                      {
                          return a.hilite > b.hilite;
                      }
                      if (order_fetch)
                      {
                          if (a.has_fetcher != b.has_fetcher)
                          {
                              return a.has_fetcher > b.has_fetcher;
                          }
                          if (a.fetch_pri != b.fetch_pri)
                          {
                              return a.fetch_pri > b.fetch_pri;
                          }
                          if (a.varea != b.varea)
                          {
                              return a.varea > b.varea;
                          }
                      }
                      else
                      {
                          if (a.varea != b.varea)
                          {
                              return a.varea > b.varea;
                          }
                          if (a.has_fetcher != b.has_fetcher)
                          {
                              return a.has_fetcher > b.has_fetcher;
                          }
                      }
                      return a.imagep->getID() < b.imagep->getID();
                  });

        const S32 page = rowsPerPage();
        mRowCount      = static_cast<S32>(display_rows.size());
        setFirstRow(mFirstRow);
        mNumTextureBars = 0;

        const S32 end = llmin(mFirstRow + page, mRowCount);
        for (S32 i = mFirstRow; i < end; ++i)
        {
            addBar(display_rows[i].imagep, display_rows[i].hilite);
        }

        LLGLTexMemBar::Params tmbp;
        LLRect tmbr;
        tmbp.name("gl texmem bar");
        tmbp.rect(tmbr);
        tmbp.follows.flags = FOLLOWS_LEFT|FOLLOWS_TOP;
        tmbp.texture_view(this);
        mGLTexMemBar = LLUICtrlFactory::create<LLGLTexMemBar>(tmbp);
        addChild(mGLTexMemBar);

        LLTextureStatusBar::Params sbp;
        LLRect                     sbr;
        sbp.name("texture status bar");
        sbp.rect(sbr);
        sbp.texture_view(this);
        mStatusBar = LLUICtrlFactory::create<LLTextureStatusBar>(sbp);
        addChild(mStatusBar);

        LLAvatarTexBar::Params atbp;
        LLRect atbr;
        atbp.name("gl avatartex bar");
        atbp.texture_view(this);
        atbp.rect(atbr);
        mAvatarTexBar = LLUICtrlFactory::create<LLAvatarTexBar>(atbp);
        addChild(mAvatarTexBar);

        // Front of the child list is the TOP of the view: arrange() places the
        // first child highest, yielding [avatar bar, mem bar, status+headers, rows...].
        sendChildToFront(mStatusBar);
        sendChildToFront(mGLTexMemBar);
        sendChildToFront(mAvatarTexBar);

        reshape(getRect().getWidth(), getRect().getHeight(), true);

        LLUI::popMatrix();
        LLUI::pushMatrix();
        LLUI::translate((F32)getRect().mLeft, (F32)getRect().mBottom);

        for (child_list_const_iter_t child_iter = getChildList()->begin();
             child_iter != getChildList()->end(); ++child_iter)
        {
            LLView *viewp = *child_iter;
            if (viewp->getRect().mBottom < 0)
            {
                viewp->setVisible(false);
            }
        }
    }

    LLContainerView::draw();

}

bool LLTextureView::matchesFilter(const LLViewerFetchedTexture* imagep) const
{
    if (mFilter.empty())
    {
        return true;
    }
    char id_buf[UUID_STR_LENGTH];
    imagep->getID().to_chars(id_buf);
    return std::string_view(id_buf, UUID_STR_SIZE).find(mFilter) != std::string_view::npos;
}

S32 LLTextureView::rowsPerPage() const
{
    const S32 line        = LLFontGL::getFontMonospace()->getLineHeight();
    const S32 row_cost    = llmax(line, 8) + CHILD_GAP;
    const S32 header_cost = (MEM_BAR_LINES * line + CHILD_GAP) + (STATUS_LINES * line + CHILD_GAP) + (avatar_bar_height() + CHILD_GAP);
    // LLContainerView::arrange() shrink-wraps this view's rect around its current
    // children, so getRect().getHeight() collapses to whatever rows were added on
    // the previous frame. To avoid a feedback loop that collapses page capacity
    // to 1, derive available height from the parent window's bounds: LLDebugView
    // anchors this view at (height - 60) down to 110px above the bottom bar.
    const S32 max_view_h = getParent() ? llmax(200, getParent()->getRect().getHeight() - 170) : llmax(200, getRect().mTop - 110);
    const S32 usable     = max_view_h - header_cost;
    return llmax(1, usable / llmax(1, row_cost));
}

void LLTextureView::setFirstRow(S32 row)
{
    // Clamped at both ends. Without the upper clamp, paging past the end scrolls
    // into an empty region -- no rows are in the page, and the status line
    // reports a range like "101-50 of 50". mRowCount is last frame's count,
    // which is the best available before the list is walked again.
    const S32 last = llmax(0, mRowCount - rowsPerPage());
    mFirstRow      = llclamp(row, 0, last);
}

void LLTextureView::scrollBy(S32 rows)
{
    setFirstRow(mFirstRow + rows);
    // The page is a different set of bars, so the frozen row set has to be
    // rebuilt -- freezing keeps the list still, it does not pin it to one page.
    mFreezeView = false;
}

bool LLTextureView::handleKeyHere(KEY key, MASK mask)
{
    switch (key)
    {
        case KEY_ESCAPE:
            if (!mFilter.empty())
            {
                mFilter.clear();
                setFirstRow(0);
                mFreezeView = false;
            }
            else
            {
                setFocus(false);
            }
            return true;

        case KEY_BACKSPACE:
            if (!mFilter.empty())
            {
                mFilter.resize(mFilter.size() - 1);
                setFirstRow(0);
                mFreezeView = false;
            }
            return true;

        case KEY_UP:
            scrollBy(-1);
            return true;

        case KEY_DOWN:
            scrollBy(1);
            return true;

        case KEY_PAGE_UP:
            scrollBy(-rowsPerPage());
            return true;

        case KEY_PAGE_DOWN:
            scrollBy(rowsPerPage());
            return true;

        case KEY_HOME:
            setFirstRow(0);
            mFreezeView = false;
            return true;

        case KEY_END:
            // setFirstRow clamps to the last full page, so END parks the final row at
            // the bottom of the view rather than alone at the top of an empty one.
            setFirstRow(llmax(0, mRowCount - rowsPerPage()));
            mFreezeView = false;
            return true;

        case KEY_TAB:
            mOrderFetch = !mOrderFetch;
            setFirstRow(0);
            mFreezeView = false;
            return true;

        default:
            break;
    }

    return false;
}

bool LLTextureView::handleUnicodeCharHere(llwchar uni_char)
{
    if (uni_char == ' ')
    {
        mFreezeView = !mFreezeView;
        return true;
    }

    if (uni_char == 'i' || uni_char == 'I')
    {
        mPrintList = true;
        return true;
    }

    // A bare printable character extends the filter. UUIDs are hex + hyphen, so
    // nothing else is accepted -- silently swallowing other keys would leave the
    // view looking frozen when it is merely ignoring you.
    if ((uni_char >= '0' && uni_char <= '9') || (uni_char >= 'a' && uni_char <= 'f') || (uni_char >= 'A' && uni_char <= 'F') ||
        uni_char == '-')
    {
        // LLUUID::toString() emits lowercase hex and matchesFilter compares
        // case-sensitively against it, so the keystroke has to be folded or
        // every filter containing a-f matches nothing at all.
        mFilter += (char)::tolower((int)uni_char);
        setFirstRow(0);
        mFreezeView = false;
        return true;
    }

    return false;
}

bool LLTextureView::addBar(LLViewerFetchedTexture *imagep, S32 hilite)
{
    llassert(imagep);

    LLTextureBar *barp;
    LLRect r;

    mNumTextureBars++;

    LLTextureBar::Params tbp;
    tbp.name("texture bar");
    tbp.rect(r);
    tbp.texture_view(this);
    barp = LLUICtrlFactory::create<LLTextureBar>(tbp);
    barp->mImagep = imagep;
    barp->mHilite = hilite;

    addChild(barp);
    mTextureBars.push_back(barp);

    return true;
}

bool LLTextureView::handleMouseDown(S32 x, S32 y, MASK mask)
{
    if ((mask & (MASK_CONTROL|MASK_SHIFT|MASK_ALT)) == (MASK_ALT|MASK_SHIFT))
    {
        mPrintList = true;
        return true;
    }
    if ((mask & (MASK_CONTROL|MASK_SHIFT|MASK_ALT)) == (MASK_CONTROL|MASK_SHIFT))
    {
        LLAppViewer::getTextureFetch()->mDebugPause = !LLAppViewer::getTextureFetch()->mDebugPause;
        return true;
    }
    if (mask & MASK_SHIFT)
    {
        mFreezeView = !mFreezeView;
        return true;
    }
    if (mask & MASK_CONTROL)
    {
        mOrderFetch = !mOrderFetch;
        return true;
    }
    return LLView::handleMouseDown(x, y, mask);
}

bool LLTextureView::handleMouseUp(S32 x, S32 y, MASK mask)
{
    return false;
}

void LLTextureView::setVisible(bool visible)
{
    if (!visible)
    {
        setFocus(false);
    }
    LLContainerView::setVisible(visible);
}

void LLTextureView::setFocus(bool b)
{
    if (b)
    {
        if (getEnabled() && !hasFocus())
        {
            gFocusMgr.setKeyboardFocus(this);
        }
    }
    else if (gFocusMgr.childHasKeyboardFocus(this))
    {
        gFocusMgr.setKeyboardFocus(nullptr);
    }
}

bool LLTextureView::handleScrollWheel(S32 x, S32 y, LLScrollDelta delta)
{
    scrollBy(delta.mClicks * 2);
    return true;
}
