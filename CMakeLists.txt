# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.25)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/deploy/VERSION" BRS_VERSION LIMIT_COUNT 1)
project(BrStream VERSION ${BRS_VERSION} LANGUAGES CXX)
# ID do app (AppStream, .desktop, ícone e app_id do Wayland). O executável e as
# pastas de dados continuam "brstream".
set(BRS_APP_ID io.github.amarqsouza.BrStream)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Tipo de build" FORCE)
endif()

include(GNUInstallDirs)

# Em Debug, o operator new global aborta se for chamado no callback de áudio (seção 17).
option(BRSTREAM_RT_ALLOC_CHECK "Verificar alocações na thread de áudio (Debug)" ON)
if(BRSTREAM_RT_ALLOC_CHECK)
  add_compile_definitions($<$<CONFIG:Debug>:BRSTREAM_RT_ALLOC_CHECK>)
endif()

add_compile_options(-Wall -Wextra -Wno-unused-parameter)
# Desenvolvimento: lê também as traduções direto da pasta do código. O build
# do deploy.sh desliga, para o binário instalado não apontar para esta máquina.
option(BRS_DEV_LOCALES "Ler as traduções também da pasta do código-fonte" ON)
add_compile_definitions(
  BRSTREAM_VERSION="${PROJECT_VERSION}"
  BRSTREAM_APP_ID="${BRS_APP_ID}"
  BRSTREAM_PREFIX="${CMAKE_INSTALL_PREFIX}"
  QT_NO_KEYWORDS
)
if(BRS_DEV_LOCALES)
  add_compile_definitions(BRSTREAM_SOURCE_LOCALES="${CMAKE_CURRENT_SOURCE_DIR}/locales")
endif()

find_package(Threads REQUIRED)
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Sql Concurrent Test)
find_package(Qt6 6.4 QUIET COMPONENTS Svg)

# Dependências de mídia (FFmpeg, LAME, libshout, TagLib, JACK).
find_package(PkgConfig REQUIRED)
pkg_check_modules(JACK IMPORTED_TARGET jack)
pkg_check_modules(FFMPEG IMPORTED_TARGET libavformat libavcodec libavutil libswresample)
pkg_check_modules(SHOUT IMPORTED_TARGET shout)
pkg_check_modules(TAGLIB IMPORTED_TARGET taglib)
find_path(LAME_INCLUDE_DIR lame/lame.h)
find_library(LAME_LIBRARY mp3lame)

if(JACK_FOUND AND FFMPEG_FOUND AND SHOUT_FOUND AND TAGLIB_FOUND AND LAME_INCLUDE_DIR AND LAME_LIBRARY)
  set(BRS_HAVE_MEDIA ON)
else()
  set(BRS_HAVE_MEDIA OFF)
  message(WARNING "Dependências de mídia ausentes: só o núcleo e os seus testes serão compilados. "
                  "Rode tools/dev-setup.sh como root.")
endif()

enable_testing()
add_subdirectory(src)
add_subdirectory(tests)

# ---- Arquivos instalados (seção 18.1): o deploy.sh build junta tudo em dist/ ----
set(BRS_SHARE ${CMAKE_INSTALL_DATADIR}/brstream)
file(GLOB BRS_LOCALES ${CMAKE_CURRENT_SOURCE_DIR}/locales/brstream_*.ts)
install(FILES ${BRS_LOCALES} DESTINATION ${BRS_SHARE}/locales)
file(GLOB BRS_EXAMPLES ${CMAKE_CURRENT_SOURCE_DIR}/scripts/examples/*.pal)
install(FILES ${BRS_EXAMPLES} DESTINATION ${BRS_SHARE}/scripts/examples)
file(GLOB BRS_DOCS ${CMAKE_CURRENT_SOURCE_DIR}/docs/*.md)
install(FILES ${BRS_DOCS} DESTINATION ${BRS_SHARE}/manual)
install(FILES data/${BRS_APP_ID}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/${BRS_APP_ID}.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
string(TIMESTAMP BRS_RELEASE_DATE "%Y-%m-%d" UTC)
set(BRS_VERSION_STR ${PROJECT_VERSION})
file(READ data/${BRS_APP_ID}.metainfo.xml.in BRS_METAINFO)
string(REPLACE "@BRS_VERSION@" "${PROJECT_VERSION}" BRS_METAINFO "${BRS_METAINFO}")
string(REPLACE "@BRS_RELEASE_DATE@" "${BRS_RELEASE_DATE}" BRS_METAINFO "${BRS_METAINFO}")
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/${BRS_APP_ID}.metainfo.xml "${BRS_METAINFO}")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${BRS_APP_ID}.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
# PNGs de 16 a 512 px gerados do SVG (Qt SVG).
set(BRS_ICON_SIZES 16 22 24 32 48 64 128 256 512)
if(TARGET Qt6::Svg)
  add_executable(brs_render_icon tools/render_icon.cpp)
  target_link_libraries(brs_render_icon PRIVATE Qt6::Gui Qt6::Svg)
  set(BRS_ICON_PNGS)
  foreach(s ${BRS_ICON_SIZES})
    list(APPEND BRS_ICON_PNGS ${CMAKE_CURRENT_BINARY_DIR}/hicolor/${s}x${s}/apps/${BRS_APP_ID}.png)
  endforeach()
  add_custom_command(OUTPUT ${BRS_ICON_PNGS}
    COMMAND brs_render_icon ${CMAKE_CURRENT_SOURCE_DIR}/data/${BRS_APP_ID}.svg ${CMAKE_CURRENT_BINARY_DIR}/hicolor ${BRS_ICON_SIZES}
    DEPENDS brs_render_icon data/${BRS_APP_ID}.svg
    COMMENT "Gerando os PNGs do ícone")
  add_custom_target(brs_icons ALL DEPENDS ${BRS_ICON_PNGS})
  # Só os PNGs gerados agora: a pasta de build pode ter sobras de nomes antigos.
  foreach(s ${BRS_ICON_SIZES})
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/hicolor/${s}x${s}/apps/${BRS_APP_ID}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${s}x${s}/apps)
  endforeach()
else()
  message(WARNING "Qt6 Svg não encontrado: os PNGs do ícone não serão gerados")
endif()
