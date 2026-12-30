cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(NOT DEFINED ENV{VITASDK})
    message(FATAL_ERROR "Set VITASDK to your VitaSDK folder.")
  endif()
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain")
endif()
project(OldChatVita C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(CURL REQUIRED libcurl)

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
add_executable(oldchat src/main.c src/net.c src/json.c src/ws.c)
target_link_libraries(oldchat
  vita2d ${CURL_STATIC_LIBRARIES} ssl crypto freetype png jpeg bz2 z pthread m
  SceDisplay_stub SceGxm_stub SceCtrl_stub SceSysmodule_stub ScePgf_stub ScePvf_stub
  SceCommonDialog_stub SceAppUtil_stub SceAppMgr_stub SceSharedFb_stub SceNet_stub SceNetCtl_stub ScePower_stub)

vita_create_self(eboot.bin oldchat)
vita_create_vpk(OldChatVita.vpk OLDC00001 eboot.bin
  VERSION "01.00"
  NAME "OldChat"
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE ${CMAKE_BINARY_DIR}/cacert.pem cacert.pem)
