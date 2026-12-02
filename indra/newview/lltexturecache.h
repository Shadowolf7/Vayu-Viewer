/**
 * @file lltexturecache.h
 * @brief Object for managing texture cachees.
 *
 * $LicenseInfo:firstyear=2000&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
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

#ifndef LL_LLTEXTURECACHE_H
#define LL_LLTEXTURECACHE_H

#include "lldir.h"
#include "llstl.h"
#include "llstring.h"
#include "lluuid.h"

#include "llworkerthread.h"

class LLImageFormatted;
class LLTextureCacheWorker;
class LLImageRaw;
enum class EVayuTextureJob : U8;

// Mirrors the fields callers need to reconstruct a GL upload without
// depending on llimage's VayuBlockCompressionResult type directly.
struct VayuBCCacheEntryHeader
{
    U8  mFormat           = 0; // EVayuBlockCompressionFormat
    U8  mPreset           = 0; // EVayuBlockCompressionPreset
    U8  mIsMask           = 0; // 1 if alpha mask, 0 if alpha blend / no mask
    U8  mRole             = 0; // kRoleColor (0) or kRoleNormal (1)
    U8  mDiscardLevel     = 0; // Discard level (0 = full resolution)
    S32 mMipLevels        = 0;
    U32 mWidth            = 0;
    U32 mHeight           = 0;
    S32 mComponents       = 0;
    U32 mGLInternalFormat = 0;
    U32 mGLPrimaryFormat  = 0;
};

struct VayuBCCacheFileHeader
{
    U32                    mMagic   = 0; // kBCMagic ("VBC1")
    U32                    mVersion = 0; // kBCFormatVersion
    VayuBCCacheEntryHeader mMeta;
    U64                    mBufferSize = 0;
};

class LLTextureCache : public LLWorkerThread
{
    friend class LLTextureCacheWorker;
    friend class LLTextureCacheRemoteWorker;
    friend class LLTextureCacheLocalFileWorker;

private:
#if LL_WINDOWS
#pragma pack(push, 1)
#endif

    // Entries
    static const U32 sHeaderEncoderStringSize = 32;
    struct EntriesInfo
    {
        EntriesInfo() : mVersion(0.f), mAdressSize(0), mEntries(0) { memset(mEncoderVersion, 0, sHeaderEncoderStringSize); }
        F32  mVersion;
        U32  mAdressSize;
        char mEncoderVersion[sHeaderEncoderStringSize];
        U32  mEntries;
    };
    struct Entry
    {
        Entry() : mBodySize(0), mImageSize(0), mTime(0) {}
        Entry(const LLUUID& id, S32 imagesize, S32 bodysize, U32 time) : mID(id), mImageSize(imagesize), mBodySize(bodysize), mTime(time) {}
        void init(const LLUUID& id, U32 time)
        {
            mID = id, mImageSize = 0;
            mBodySize = 0;
            mTime     = time;
        }
        LLUUID mID;        // 16 bytes
        S32    mImageSize; // total size of image if known
        S32    mBodySize;  // size of body file in body cache
        U32    mTime;      // seconds since 1/1/1970
    };

#if LL_WINDOWS
#pragma pack(pop)
#endif

public:
    class Responder : public LLResponder
    {
    public:
        virtual void setData(U8* data, S32 datasize, S32 imagesize, S32 imageformat, bool imagelocal) = 0;
        virtual void setBCData(LLPointer<LLImageRaw> raw, S32 discard) {}
        virtual void setBCEntryAdequate(bool adequate) {}
    };

    class ReadResponder : public Responder
    {
    public:
        ReadResponder();
        ~ReadResponder() override;
        void setData(U8* data, S32 datasize, S32 imagesize, S32 imageformat, bool imagelocal) override;
        void setBCData(LLPointer<LLImageRaw> raw, S32 discard) override;
        void setBCEntryAdequate(bool adequate) override { mBCEntryAdequate = adequate; }
        void setImage(LLImageFormatted* image) { mFormattedImage = image; }

    protected:
        LLPointer<LLImageFormatted> mFormattedImage;
        S32                         mImageSize;
        bool                        mImageLocal;
        LLPointer<LLImageRaw>       mBCImageRaw;
        S32                         mBCDiscardLevel;
        bool                        mBCEntryAdequate;
    };

    class WriteResponder : public Responder
    {
        void setData(U8* data, S32 datasize, S32 imagesize, S32 imageformat, bool imagelocal)
        {
            // not used
        }
    };

    LLTextureCache(bool threaded);
    ~LLTextureCache();

    /*virtual*/ size_t update(F32 max_time_ms);

    void purgeCache(ELLPath location, bool remove_dir = true);
    // Removes the cache directories of the retired BC cache implementations.
    static void purgeLegacyBCDirs(ELLPath location);
    void setReadOnly(bool read_only);
    S64  initCache(ELLPath location, S64 maxsize, bool texture_cache_mismatch);

    handle_t readFromCache(const std::string& local_filename, const LLUUID& id, S32 offset, S32 size, ReadResponder* responder);

    handle_t readFromCache(const LLUUID& id, S32 offset, S32 size, ReadResponder* responder);
    handle_t readFromCache(const LLUUID& id, S32 offset, S32 size, ReadResponder* responder, bool allow_bc, S32 desired_discard,
                           EVayuTextureJob texture_job);
    bool     readComplete(handle_t handle, bool abort);
    handle_t writeToCache(const LLUUID& id, const U8* data, S32 datasize, S32 imagesize, LLPointer<LLImageRaw> rawimage, S32 discardlevel,
                          WriteResponder* responder);
    // Stores only the block compressed payload, leaving the JPEG2000 header record,
    // body and entry index untouched: the counterpart of a readFromCache that already
    // found the JPEG2000 data and did not need to download it again.
    handle_t              writeBCToCache(const LLUUID& id, LLPointer<LLImageRaw> rawimage, S32 discardlevel, WriteResponder* responder);
    LLPointer<LLImageRaw> readFromFastCache(const LLUUID& id, S32& discardlevel);
    bool                  writeComplete(handle_t handle, bool abort = false);
    void                  prioritizeWrite(handle_t handle);

    bool removeFromCache(const LLUUID& id);

    // For LLTextureCacheWorker::Responder
    LLTextureCacheWorker* getReader(handle_t handle);
    LLTextureCacheWorker* getWriter(handle_t handle);
    void                  lockWorkers() { mWorkersMutex.lock(); }
    void                  unlockWorkers() { mWorkersMutex.unlock(); }

    // debug
    S32      getNumReads() { return static_cast<S32>(mReaders.size()); }
    S32      getNumWrites() { return static_cast<S32>(mWriters.size()); }
    S64Bytes getUsage() { return S64Bytes(mTexturesSizeTotal); }
    S64Bytes getMaxUsage() { return S64Bytes(sCacheMaxTexturesSize); }
    U32      getEntries() { return mHeaderEntriesInfo.mEntries; }
    U32      getMaxEntries() { return sCacheMaxEntries; };
    bool     isInCache(const LLUUID& id);
    bool     isInLocal(const LLUUID& id); // not thread safe at the moment
    LLMutex* getFastCacheMutex() { return &mFastCacheMutex; }

    // Block compression (BC) entry support
    static constexpr U32 kBCMagic         = 0x31434256; // "VBC1"
    static constexpr U32 kBCFormatVersion = 12;

    static constexpr U8 kFormatBC1 = 1;
    static constexpr U8 kFormatBC3 = 2;
    static constexpr U8 kFormatBC5 = 4;
    static constexpr U8 kFormatBC7 = 5;

    static constexpr U8 kRoleColor  = 0;
    static constexpr U8 kRoleNormal = 1;
    static constexpr U8 kRoleAny    = 0xFF;

    enum class EBCColorSpace : U8
    {
        Any = 0,
        Linear,
        SRGB
    };

    static std::string formatExtension(U8 format);

    std::filesystem::path getTextureFileName(const LLUUID& id, const std::string& ext = ".texture");
    bool                  readBCEntry(const LLUUID&           id,
                                      S32                     discard_level,
                                      VayuBCCacheEntryHeader& header,
                                      std::vector<U8>&        buffer,
                                      const std::string&      ext                  = "",
                                      U8                      expected_format      = 0,
                                      EBCColorSpace           expected_color_space = EBCColorSpace::Any,
                                      U8                      expected_role        = kRoleAny);
    bool                  readBCEntryForJob(const LLUUID&           id,
                                            S32                     discard_level,
                                            EVayuTextureJob         job,
                                            VayuBCCacheEntryHeader& header,
                                            std::vector<U8>&        buffer);
    bool writeBCEntry(const LLUUID& id, S32 discard_level, const VayuBCCacheEntryHeader& header, const U8* data, size_t datasize);
    static size_t         calcSubBufferBytes(U8 format, U32 width, U32 height, S32 num_mips, S32 diff);

protected:
    // Accessed by LLTextureCacheWorker
    std::string           getLocalFileName(const LLUUID& id);
    void                  addCompleted(Responder* responder, bool success);

private:
    // Requires mHeaderMutex
    S64     removeSiblingBCFiles(const LLUUID& id);
    void    purgeOrphanedBCEntries();
    void    setDirNames(ELLPath location);
    void    readHeaderCache();
    void    clearCorruptedCache();
    void    purgeAllTextures(bool purge_directories);
    void    purgeTexturesLazy(F32 time_limit_sec);
    void    maybePurgeTexturesLazy(); // from the write entry points only: needs the control thread
    void    purgeTextures(bool validate);
    LLFile* openHeaderEntriesFile(bool readonly, S32 offset);
    void    closeHeaderEntriesFile();
    void    readEntriesHeader();
    void    setEntriesHeader();
    void    writeEntriesHeader();
    S32     openAndReadEntry(const LLUUID& id, Entry& entry, bool create);
    bool    updateEntry(S32& idx, Entry& entry, S32 new_image_size, S32 new_body_size);
    bool    needsTimeStampUpdate() const;
    void    updateEntryTimeStamp(S32 idx, Entry& entry);
    U32     openAndReadEntries(std::vector<Entry>& entries);
    void    writeEntriesAndClose(const std::vector<Entry>& entries);
    void    readEntryFromHeaderImmediately(S32& idx, Entry& entry);
    void    writeEntryToHeaderImmediately(S32& idx, Entry& entry, bool write_header = false);
    void    removeEntry(S32 idx, Entry& entry, const std::filesystem::path& filename);
    void    removeCachedTexture(const LLUUID& id);
    S32     getHeaderCacheEntry(const LLUUID& id, Entry& entry, bool* has_bc = nullptr);
    S32     setHeaderCacheEntry(const LLUUID& id, Entry& entry, S32 imagesize, S32 datasize);
    void    writeUpdatedEntries();
    void    updatedHeaderEntriesFile();
    void    lockHeaders() { mHeaderMutex.lock(); }
    void    unlockHeaders() { mHeaderMutex.unlock(); }

    void openFastCache(bool first_time = false);
    void closeFastCache(bool forced = false);
    bool writeToFastCache(LLUUID image_id, S32 cache_id, LLPointer<LLImageRaw> raw, S32 discardlevel);

private:
    // Internal
    LLMutex mWorkersMutex;
    LLMutex mHeaderMutex;
    LLMutex mHeaderIDMapMutex; // To avoid deadlocks, never lock mFastCacheMutex after mHeaderIDMapMutex.
    LLMutex mListMutex;
    LLMutex mFastCacheMutex;
    LLFile* mHeaderAPRFile;

    typedef std::map<handle_t, LLTextureCacheWorker*> handle_map_t;
    handle_map_t                                      mReaders;
    handle_map_t                                      mWriters;

    typedef std::vector<handle_t> handle_list_t;
    handle_list_t                 mPrioritizeWriteList;

    typedef std::vector<std::pair<LLPointer<Responder>, bool>> responder_list_t;
    responder_list_t                                           mCompletedList;

    bool mReadOnly;

    // HEADERS (Include first mip)
    std::filesystem::path                     mHeaderEntriesFilePath;
    std::filesystem::path                     mHeaderDataFilePath;
    std::filesystem::path                     mFastCacheFilePath;
    EntriesInfo                               mHeaderEntriesInfo;
    std::set<S32>                             mFreeList; // deleted entries
    std::set<LLUUID>                          mLRU;
    typedef boost::unordered_map<LLUUID, S32> id_map_t;
    id_map_t                                  mHeaderIDMap;

    LLFile* mFastCachep;
    LLTimer mFastCacheTimer; // the cache threads keep the file open by it, so not the frame clock
    U8*     mFastCachePadBuffer;

    // BODIES (TEXTURES minus headers)
    std::filesystem::path                     mTexturesDirPath;
    typedef boost::unordered_map<LLUUID, S32> size_map_t;
    size_map_t                                mTexturesSizeMap;
    size_map_t                                mBCSizeMap;
    S64                                       mTexturesSizeTotal;
    LLAtomicBool                              mDoPurge;

    typedef std::map<S32, Entry>               idx_entry_map_t;
    idx_entry_map_t                            mUpdatedEntryMap;
    typedef std::vector<std::pair<S32, Entry>> idx_entry_vector_t;
    idx_entry_vector_t                         mPurgeEntryList;

    // Statics
    static F32         sHeaderCacheVersion;
    static U32         sHeaderCacheAddressSize;
    static std::string sHeaderCacheEncoderVersion;
    static U32         sCacheMaxEntries;
    static S64         sCacheMaxTexturesSize;
};

extern const S32 TEXTURE_CACHE_ENTRY_SIZE;

#endif // LL_LLTEXTURECACHE_H
