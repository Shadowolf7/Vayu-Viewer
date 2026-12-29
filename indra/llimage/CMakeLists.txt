# -*- cmake -*-

add_library(llimage STATIC)

find_program(ISPC_EXECUTABLE ispc DOC "Intel Implicit SPMD Program Compiler")
# Only enable ISPC on x86 targets outside Darwin; portable bc7enc is used on Darwin and ARM64
if(ISPC_EXECUTABLE AND NOT DARWIN AND NOT BUILD_TARGET_IS_ARM64)
  set(ISPC_TARGETS "sse2-i32x4,sse4-i32x4,avx1-i32x8,avx2-i32x8")
  set(
    BC7E_ISPC_OUTPUTS
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e_sse2.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e_sse4.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e_avx.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e_avx2.o
  )
  file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bc7e)
  add_custom_command(
    OUTPUT ${BC7E_ISPC_OUTPUTS} ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc7e_ispc.h
    COMMAND ${ISPC_EXECUTABLE} -O3 --pic --opt=fast-math --target=${ISPC_TARGETS} -h ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc7e_ispc.h -o ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc7e.o ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc7e.ispc
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc7e.ispc
    COMMENT "Compiling bc7e.ispc with ISPC multi-target (SSE2, SSE4, AVX, AVX2)"
  )
  add_compile_definitions(HAVE_BC7E_ISPC)
  target_compile_definitions(llimage PUBLIC HAVE_BC7E_ISPC)
  set(
    BC5E_ISPC_OUTPUTS
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e_sse2.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e_sse4.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e_avx.o
    ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e_avx2.o
  )
  add_custom_command(
    OUTPUT ${BC5E_ISPC_OUTPUTS} ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc5e_ispc.h
    COMMAND ${ISPC_EXECUTABLE} -O3 --pic --opt=fast-math --target=${ISPC_TARGETS} -h ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc5e_ispc.h -o ${CMAKE_CURRENT_BINARY_DIR}/bc7e/bc5e.o ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc5e.ispc
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bc7e/bc5e.ispc
    COMMENT "Compiling bc5e.ispc with ISPC multi-target (SSE2, SSE4, AVX, AVX2)"
  )
  set(BC7E_SOURCES ${BC7E_ISPC_OUTPUTS} ${BC5E_ISPC_OUTPUTS})
else()
  set(BC7E_SOURCES bc7e/bc7enc.cpp)
endif()

target_sources(
  llimage
  PRIVATE
    alj2clayout.cpp
    llimagebmp.cpp
    llimage.cpp
    llimagedimensionsinfo.cpp
    llimagedxt.cpp
    llimagefilter.cpp
    llimagej2c.cpp
    llimagejpeg.cpp
    llimagepng.cpp
    llimagetga.cpp
    llimagewebp.cpp
    llimageavif.cpp
    llimageworker.cpp
    llpngwrapper.cpp
    vayuimageblockcompressor.cpp
    bc7e/rgbcx.cpp
    ${BC7E_SOURCES}
)

if(NOT MSVC)
  set_source_files_properties(
    bc7e/rgbcx.cpp
    PROPERTIES
    COMPILE_FLAGS "-Wno-unused-function -Wno-unused-variable"
  )

  set_source_files_properties(
    bc7e/bc7enc.cpp
    PROPERTIES
    COMPILE_FLAGS "-Wno-unused-function -Wno-unused-variable -fno-strict-aliasing"
  )
else()
  set_source_files_properties(
    bc7e/rgbcx.cpp
    PROPERTIES
    COMPILE_FLAGS "/wd4505 /wd4101"
  )

  set_source_files_properties(
    bc7e/bc7enc.cpp
    PROPERTIES
    COMPILE_FLAGS "/wd4505 /wd4101"
  )
endif()

target_sources(
  llimage
  PUBLIC
    FILE_SET HEADERS
      FILES
        alj2clayout.h
        llimage.h
        llimagebmp.h
        llimagedimensionsinfo.h
        llimagedxt.h
        llimagefilter.h
        llimagej2c.h
        llimagejpeg.h
        llimagepng.h
        llimagetga.h
        llimagewebp.h
        llimageavif.h
        llimageworker.h
        llmapimagetype.h
        llpngwrapper.h
        vayuimageblockcompressor.h
        bc7e/rgbcx.h
        bc7e/bc7enc.h
        bc7e/bc7e_ispc.h
)

target_link_libraries(llimage PRIVATE al::flags)
if(AL_USE_PNJ2K)
  target_link_libraries(llimage PUBLIC llimagej2crs)
else()
  target_link_libraries(llimage PUBLIC llimagej2coj)
endif()

target_link_libraries(
  llimage
  PUBLIC
    llfilesystem
    llmath
    llcommon
    ll::libwebp
    ll::libavif
    ll::libpng
    ll::libjpeg
    ll::libyuv
)

target_precompile_headers(llimage REUSE_FROM llprecompiled)

# Add tests
if(AL_BUILD_TESTS)
  # The BC texture cache, the block compressor and the decode thread that uses
  # them: one binary, as Alchemy builds a library's tests, and the sources they
  # share belong to that binary alone.
  al_add_test_binary(
    llimage_vayu_tests
    PROJECT llimage
    SOURCES
      tests/llimageworker_test.cpp
      tests/vayuimageblockcompressor_test.cpp
    UNIT
      llimageworker.cpp
      vayuimageblockcompressor.cpp
      bc7e/rgbcx.cpp
      ${BC7E_SOURCES}
    LIBRARIES llfilesystem ll::libyuv
  )

  # The library itself: the locks images are read and written under,
  # LLImageJ2C over the build's codec, and the J2C codestream layout and the
  # byte targets it gives. The layout's cases on one layer and on several
  # tiles encode through the build's codec's own API, pnj2k's or OpenJPEG's.
  al_add_test_binary(
    llimage_tests
    PROJECT llimage
    SOURCES tests/llimage_test.cpp tests/llimagej2c_test.cpp tests/alj2clayout_test.cpp
    LIBRARIES llimage ll::pnj2k ll::openjpeg
    DEFINES LL_PNJ2K=$<BOOL:${AL_USE_PNJ2K}> LL_OPENJPEG=$<BOOL:${AL_USE_OPENJPEG}>
  )
endif()
