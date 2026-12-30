cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(NOT DEFINED ENV{VITASDK})
    message(FATAL_ERROR "Set VITASDK to your VitaSDK folder.")
  endif()
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain")
endif()
project(OldChatVita C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED libcurl)
pkg_check_modules(FT REQUIRED freetype2)

# the certificates curl checks the server against
if(NOT EXISTS "${CMAKE_BINARY_DIR}/cacert.pem")
  file(DOWNLOAD https://curl.se/ca/cacert.pem "${CMAKE_BINARY_DIR}/cacert.pem" TLS_VERIFY ON STATUS got)
  list(GET got 0 code)
  if(NOT code EQUAL 0)
    file(REMOVE "${CMAKE_BINARY_DIR}/cacert.pem")
    message(FATAL_ERROR "Could not download cacert.pem: ${got}")
  endif()
endif()

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2 -std=gnu11")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -O2 -std=gnu++17")
add_executable(oldchat src/main.cpp src/core.cpp src/util.cpp src/chat.cpp src/lists.cpp src/me.cpp src/editor.cpp
  src/net.cpp src/img.cpp src/md.c src/ws.c)
target_include_directories(oldchat PRIVATE src ${FT_INCLUDE_DIRS})
target_link_libraries(oldchat
  vita2d ${CURL_STATIC_LIBRARIES} ssl crypto ${FT_STATIC_LIBRARIES} png jpeg webp sharpyuv bz2 z pthread m
  SceDisplay_stub SceGxm_stub SceCtrl_stub SceTouch_stub SceSysmodule_stub ScePgf_stub ScePvf_stub
  SceCommonDialog_stub SceAppUtil_stub SceAppMgr_stub SceNet_stub SceNetCtl_stub ScePower_stub)

# UNSAFE: needed to read the photos in ux0:picture
vita_create_self(eboot.bin oldchat UNSAFE)
file(GLOB FONTS RELATIVE ${CMAKE_SOURCE_DIR}/assets/fonts ${CMAKE_SOURCE_DIR}/assets/fonts/*)
set(FILES)
foreach(f ${FONTS})
  list(APPEND FILES FILE ${CMAKE_SOURCE_DIR}/assets/fonts/${f} fonts/${f})
endforeach()
vita_create_vpk(OldChatVita.vpk OLDC00001 eboot.bin
  VERSION "01.10"
  NAME "OldChat"
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE ${CMAKE_BINARY_DIR}/cacert.pem cacert.pem
  ${FILES})
