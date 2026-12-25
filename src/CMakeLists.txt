# SPDX-FileCopyrightText: 2026 Anderson Marques <amarqsouza@hotmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

# Núcleo: motor, DSP, fluxo de faixas e filas. Só depende do Qt Core.
add_library(brs_core STATIC
  engine/RingBuffer.h
  engine/RtGuard.h engine/RtGuard.cpp
  engine/EngineTypes.h
  engine/AudioEngine.h engine/AudioEngine.cpp
  engine/AudioBackend.h engine/NullBackend.cpp
  engine/DeviceNamer.h engine/DeviceNamer.cpp
  dsp/Curves.h
  dsp/SilenceDetector.h dsp/SilenceDetector.cpp
  dsp/LoudnessAnalyzer.h dsp/LoudnessAnalyzer.cpp
  dsp/Biquad.h
  dsp/DspChain.h dsp/DspChain.cpp
  decode/WavDecoder.h decode/WavDecoder.cpp
  decode/AudioDecoder.h decode/ToneDecoder.cpp
  decode/TrackStream.h decode/TrackStream.cpp
  automation/QueueManager.h automation/QueueManager.cpp
  automation/Playout.h automation/Playout.cpp
  automation/Schedule.h automation/Schedule.cpp
  automation/Rotation.h automation/Rotation.cpp
  automation/EventScheduler.h automation/EventScheduler.cpp
  encode/Encoder.h
  stream/StreamSink.h
  stream/ServerConfig.h stream/ServerConfig.cpp
  stream/FileSink.h stream/FileSink.cpp
  stream/IcyHttpSink.h stream/IcyHttpSink.cpp
  stream/StatsRelay.h stream/StatsRelay.cpp
  pal/PalValue.h pal/PalValue.cpp
  pal/PalAst.h pal/PalParser.cpp
  pal/PalInterpreter.h pal/PalInterpreter.cpp
  pal/PalRuntime.h pal/PalRuntime.cpp
  encode/Adts.h
  encode/FdkaacProcessEncoder.h encode/FdkaacProcessEncoder.cpp
  stream/StreamOutput.h stream/StreamOutput.cpp
  encode/WavWriter.h encode/WavWriter.cpp
  library/Playlist.h library/Playlist.cpp
  library/Database.h library/Database.cpp
  library/Library.h library/Library.cpp
  library/Importer.h library/Importer.cpp
  automation/QueueEntryJson.h automation/QueueEntryJson.cpp
  automation/PlaylistIO.h automation/PlaylistIO.cpp
  app/MediaProvider.h app/BasicMediaProvider.cpp
  app/Languages.h app/Languages.cpp
  app/SingleInstance.h app/SingleInstance.cpp
  app/SfxBoard.h app/SfxBoard.cpp
  app/Station.h app/Station.cpp
  app/ScriptHost.h app/ScriptHost.cpp
  app/Logger.h app/Logger.cpp
)
target_include_directories(brs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(brs_core PUBLIC Qt6::Core Qt6::Sql Qt6::Network Threads::Threads)

# Interface (Qt Widgets). Não depende das bibliotecas de mídia: os testes de
# interface rodam com o provedor básico (WAV + backend nulo).
add_library(brs_ui STATIC
  ui/MimeTypes.h
  ui/IconGallery.h ui/IconGallery.cpp
  ui/VuMeter.h ui/VuMeter.cpp
  ui/WaveformView.h ui/WaveformView.cpp
  ui/OutputSelector.h ui/OutputSelector.cpp
  ui/InputSelector.h ui/InputSelector.cpp
  ui/StandardButtons.h ui/StandardButtons.cpp
  ui/QueueModel.h ui/QueueModel.cpp
  ui/QueueView.h ui/QueueView.cpp
  ui/PlayerPanel.h ui/PlayerPanel.cpp
  ui/MixerPanel.h ui/MixerPanel.cpp
  ui/VoiceFxPanel.h ui/VoiceFxPanel.cpp
  ui/SfxButtonEditor.h ui/SfxButtonEditor.cpp
  ui/SfxPanel.h ui/SfxPanel.cpp
  ui/TrackEditor.h ui/TrackEditor.cpp
  ui/LibraryPanel.h ui/LibraryPanel.cpp
  ui/PlaylistsPanel.h ui/PlaylistsPanel.cpp
  ui/HistoryPanel.h ui/HistoryPanel.cpp
  ui/LogPanel.h ui/LogPanel.cpp
  ui/HeaderBar.h ui/HeaderBar.cpp
  ui/DspPanel.h ui/DspPanel.cpp
  ui/EncodersPanel.h ui/EncodersPanel.cpp
  ui/AgendaPanel.h ui/AgendaPanel.cpp
  ui/ClockwheelPanel.h ui/ClockwheelPanel.cpp
  ui/CodeEditor.h ui/CodeEditor.cpp
  ui/DuotoneIcon.h ui/DuotoneIcon.cpp
  ui/ElidedLabel.h ui/ElidedLabel.cpp
  ui/FlowLayout.h ui/FlowLayout.cpp
  ui/PanelScroll.h ui/PanelScroll.cpp
  ui/ScriptsPanel.h ui/ScriptsPanel.cpp
  ui/StreamDialog.h ui/StreamDialog.cpp
  ui/SettingsDialog.h ui/SettingsDialog.cpp
  app/MainWindow.h app/MainWindow.cpp
)
target_include_directories(brs_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(brs_ui PUBLIC brs_core Qt6::Widgets)

if(BRS_HAVE_MEDIA)
  # Mídia: decodificação FFmpeg, JACK, LAME, libshout, TagLib.
  add_library(brs_media STATIC
    decode/FfmpegDecoder.h decode/FfmpegDecoder.cpp
    engine/JackBackend.h engine/JackBackend.cpp
    encode/LameEncoder.h encode/LameEncoder.cpp
    encode/FfmpegAacEncoder.h encode/FfmpegAacEncoder.cpp
    stream/ShoutSink.h stream/ShoutSink.cpp
    library/TagReader.h library/TagReader.cpp
    media/DefaultMedia.h media/DefaultMedia.cpp
  )
  target_include_directories(brs_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${LAME_INCLUDE_DIR})
  target_link_libraries(brs_media PUBLIC brs_core
    PkgConfig::JACK PkgConfig::FFMPEG PkgConfig::SHOUT PkgConfig::TAGLIB ${LAME_LIBRARY})
endif()

# O executável: completo com as bibliotecas de mídia; sem elas, modo básico
# (só WAV, sem placa de som) para já dar para ver e testar a interface.
add_executable(brstream app/main.cpp app/Headless.h app/Headless.cpp)
target_link_libraries(brstream PRIVATE brs_ui Qt6::Widgets Qt6::Network)
if(BRS_HAVE_MEDIA)
  target_link_libraries(brstream PRIVATE brs_media)
  target_compile_definitions(brstream PRIVATE BRS_WITH_MEDIA)
endif()
set_target_properties(brstream PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
install(TARGETS brstream RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
