# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Rótulos: unit (rápidos), integration (motor offline, envio local),
#          media (precisam de FFmpeg/LAME/Icecast), soak (longa duração).

function(brs_test name)
  cmake_parse_arguments(T "" "TIMEOUT" "SOURCES;LIBS;LABELS" ${ARGN})
  add_executable(${name} ${T_SOURCES})
  target_link_libraries(${name} PRIVATE Qt6::Test ${T_LIBS})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  add_test(NAME ${name} COMMAND ${name})
  if(NOT T_TIMEOUT)
    set(T_TIMEOUT 300)
  endif()
  set_tests_properties(${name} PROPERTIES
    LABELS "${T_LABELS}"
    TIMEOUT ${T_TIMEOUT}
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;BRS_TEST_DATA=${CMAKE_BINARY_DIR}/testdata;BRS_SOURCE_DIR=${CMAKE_SOURCE_DIR};QTEST_FUNCTION_TIMEOUT=90000000")
endfunction()

brs_test(tst_ringbuffer SOURCES tst_ringbuffer.cpp LIBS brs_core LABELS unit)
brs_test(tst_curves SOURCES tst_curves.cpp LIBS brs_core LABELS unit)
brs_test(tst_silence SOURCES tst_silence.cpp LIBS brs_core LABELS unit)
brs_test(tst_playlist SOURCES tst_playlist.cpp LIBS brs_core LABELS unit)
brs_test(tst_playlistio SOURCES tst_playlistio.cpp LIBS brs_core LABELS unit)
brs_test(tst_devices SOURCES tst_devices.cpp LIBS brs_core LABELS unit)
brs_test(tst_instance SOURCES tst_instance.cpp LIBS brs_core LABELS unit)
brs_test(tst_languages SOURCES tst_languages.cpp LIBS brs_core LABELS unit)
brs_test(tst_library SOURCES tst_library.cpp LIBS brs_core LABELS unit)
brs_test(tst_importer SOURCES tst_importer.cpp LIBS brs_core LABELS integration)
brs_test(tst_autodj SOURCES tst_autodj.cpp LIBS brs_core LABELS integration)
brs_test(tst_scheduler SOURCES tst_scheduler.cpp LIBS brs_core LABELS unit)
brs_test(tst_pal_lang SOURCES tst_pal_lang.cpp LIBS brs_core LABELS unit)
brs_test(tst_pal_runtime SOURCES tst_pal_runtime.cpp LIBS brs_core LABELS integration)
brs_test(tst_dsp SOURCES tst_dsp.cpp LIBS brs_core LABELS unit)
brs_test(tst_engine SOURCES tst_engine.cpp LIBS brs_core LABELS integration)
brs_test(tst_queue SOURCES tst_queue.cpp LIBS brs_core LABELS integration)
brs_test(tst_queueops SOURCES tst_queueops.cpp LIBS brs_core LABELS integration)
brs_test(tst_voicefx SOURCES tst_voicefx.cpp LIBS brs_core LABELS integration)
brs_test(tst_streamoutput SOURCES tst_streamoutput.cpp LIBS brs_core LABELS integration)
brs_test(tst_icyhttp SOURCES tst_icyhttp.cpp LIBS brs_core LABELS unit)
brs_test(tst_soak_offline SOURCES tst_soak_offline.cpp LIBS brs_core LABELS soak TIMEOUT 3600)

if(BRS_HAVE_MEDIA)
  brs_test(tst_media SOURCES tst_media.cpp LIBS brs_media LABELS media)
  brs_test(tst_icecast SOURCES tst_icecast.cpp LIBS brs_media Qt6::Network LABELS media TIMEOUT 600)
  brs_test(tst_heaac SOURCES tst_heaac.cpp LIBS brs_media LABELS media TIMEOUT 300)
  brs_test(tst_encoders SOURCES tst_encoders.cpp IcecastFixture.h LIBS brs_media Qt6::Network LABELS media TIMEOUT 600)
  # JACK de verdade, pelo PipeWire: o ctest roda o teste por baixo do pw-jack.
  add_executable(tst_jack tst_jack.cpp)
  target_link_libraries(tst_jack PRIVATE Qt6::Test brs_media)
  target_include_directories(tst_jack PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  find_program(PW_JACK pw-jack)
  if(PW_JACK)
    add_test(NAME tst_jack COMMAND ${PW_JACK} $<TARGET_FILE:tst_jack>)
  else()
    add_test(NAME tst_jack COMMAND tst_jack)
  endif()
  set_tests_properties(tst_jack PROPERTIES LABELS media TIMEOUT 120)
  # Placas que somem, voltam ou têm o mesmo nome, num PipeWire só do teste.
  add_executable(tst_jackcards tst_jackcards.cpp)
  target_link_libraries(tst_jackcards PRIVATE Qt6::Test brs_media jack)
  if(PW_JACK)
    add_test(NAME tst_jackcards COMMAND ${PW_JACK} $<TARGET_FILE:tst_jackcards>)
  else()
    add_test(NAME tst_jackcards COMMAND tst_jackcards)
  endif()
  set_tests_properties(tst_jackcards PROPERTIES LABELS media TIMEOUT 120)
  # Aceite do fluxo contínuo (2 h por padrão; BRS_FLOW_MINUTES muda).
  add_executable(tst_flow tst_flow.cpp IcecastFixture.h)
  target_link_libraries(tst_flow PRIVATE Qt6::Test Qt6::Network brs_media)
  target_include_directories(tst_flow PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  if(PW_JACK)
    add_test(NAME tst_flow COMMAND ${PW_JACK} $<TARGET_FILE:tst_flow>)
  else()
    add_test(NAME tst_flow COMMAND tst_flow)
  endif()
  set_tests_properties(tst_flow PROPERTIES LABELS soak TIMEOUT 9000
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;BRS_TEST_DATA=${CMAKE_BINARY_DIR}/testdata;QTEST_FUNCTION_TIMEOUT=90000000")
  # Aceite da Fase 2: locutor ao vivo (2 h por padrão; BRS_LIVE_MINUTES muda) e o Auto DJ retomando.
  add_executable(tst_live tst_live.cpp IcecastFixture.h)
  target_link_libraries(tst_live PRIVATE Qt6::Test Qt6::Network brs_media)
  target_include_directories(tst_live PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  if(PW_JACK)
    add_test(NAME tst_live COMMAND ${PW_JACK} $<TARGET_FILE:tst_live>)
  else()
    add_test(NAME tst_live COMMAND tst_live)
  endif()
  set_tests_properties(tst_live PROPERTIES LABELS soak TIMEOUT 9000
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;BRS_TEST_DATA=${CMAKE_BINARY_DIR}/testdata;QTEST_FUNCTION_TIMEOUT=90000000")
endif()

brs_test(tst_pal_station SOURCES tst_pal_station.cpp UiRig.h LIBS brs_ui LABELS integration TIMEOUT 300)

brs_test(tst_pal_examples SOURCES tst_pal_examples.cpp UiRig.h LIBS brs_ui LABELS integration TIMEOUT 300)

# Interface (offscreen): aceite da Fase 1 com a janela principal.
brs_test(tst_ui_acceptance SOURCES tst_ui_acceptance.cpp UiRig.h LIBS brs_ui LABELS ui TIMEOUT 600)

# Aceite do deploy.sh (Fase 4): precisa da dist/ (./deploy.sh build). Sem root:
# roda num user namespace. 77 = pulado (sem unshare).
add_test(NAME tst_deploy COMMAND bash ${CMAKE_SOURCE_DIR}/tests/deploy_test.sh)
set_tests_properties(tst_deploy PROPERTIES LABELS deploy TIMEOUT 300 SKIP_RETURN_CODE 77)
