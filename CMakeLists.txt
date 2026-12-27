cmake_minimum_required(VERSION 3.14...3.25)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

file(READ "src/okjversion.h" vercontents)
string(REGEX MATCH "OKJ_VERSION_MAJOR ([0-9]*)" _ ${vercontents})
set(ver_major ${CMAKE_MATCH_1})
string(REGEX MATCH "OKJ_VERSION_MINOR ([0-9]*)" _ ${vercontents})
set(ver_minor ${CMAKE_MATCH_1})
string(REGEX MATCH "OKJ_VERSION_BUILD ([0-9]*)" _ ${vercontents})
set(ver_build ${CMAKE_MATCH_1})
set(sem_ver "${ver_major}.${ver_minor}.${ver_build}")

message(STATUS "Building OpenKJ ${sem_ver}")

project(openkj
        VERSION ${sem_ver}
        LANGUAGES CXX C
        )

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Qt6 Configuration
find_package(Qt6 6.8 COMPONENTS Core Gui Sql Network NetworkAuth Widgets Concurrent Svg PrintSupport Multimedia WebSockets REQUIRED)

include_directories(
        src/
)

# CPM (CMake Package Manager) Setup
include(cmake/CPM.cmake)

# CPM Packages
CPMAddPackage("gh:gabime/spdlog@1.17.0")

# libzip static build via CPM
set(OPENKJ_LIBZIP_VERSION 1.10.1)
if(WIN32)
    # Corrected Windows callback types are required by current MinGW compilers.
    set(OPENKJ_LIBZIP_VERSION 1.11.4)
endif()
CPMAddPackage(
    NAME libzip
    GITHUB_REPOSITORY nih-at/libzip
    VERSION ${OPENKJ_LIBZIP_VERSION}
    OPTIONS
      "ENABLE_COMMONCRYPTO OFF"
      "ENABLE_GNUTLS OFF"
      "ENABLE_MBEDTLS OFF"
      "ENABLE_OPENSSL OFF"
      "ENABLE_BZIP2 OFF"
      "ENABLE_LZMA OFF"
      "ENABLE_ZSTD OFF"
      "BUILD_TOOLS OFF"
      "BUILD_REGRESS OFF"
      "BUILD_EXAMPLES OFF"
      "BUILD_DOC OFF"
      "BUILD_SHARED_LIBS OFF"
)

# taglib static build via CPM
CPMAddPackage(
    NAME taglib
    GITHUB_REPOSITORY taglib/taglib
    VERSION 1.13.1
    OPTIONS
      "BUILD_SHARED_LIBS OFF"
      "WITH_ASF ON"
      "WITH_MP4 ON"
)
if(taglib_ADDED)
    # TagLib 1.x sets this only while compiling itself; static consumers need it
    # too, otherwise Windows expects DLL import symbols from the static archive.
    target_compile_definitions(tag INTERFACE TAGLIB_STATIC)
    target_include_directories(tag INTERFACE
        ${taglib_SOURCE_DIR}
        ${taglib_SOURCE_DIR}/taglib
        ${taglib_SOURCE_DIR}/taglib/toolkit
        ${taglib_BINARY_DIR}
    )
endif()



# GStreamer Configuration
find_package(PkgConfig REQUIRED)
pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0 gstreamer-video-1.0 gstreamer-audio-1.0 gstreamer-app-1.0)
include_directories(${GSTREAMER_INCLUDE_DIRS})
link_directories(${GSTREAMER_LIBRARY_DIRS})
set(GSTREAMER_LIBRARIES ${GSTREAMER_LIBRARIES})

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    pkg_check_modules(KEYFINDER REQUIRED IMPORTED_TARGET libkeyfinder>=2.2.8)
    set(TRACK_KEY_SOURCES
        src/trackkeyanalysis.cpp src/trackkeyanalysis.h
        src/trackkeyestimator.cpp src/trackkeyestimator.h)
endif()

add_library(openkj-analytics-data STATIC src/analytics.cpp)
target_link_libraries(openkj-analytics-data PUBLIC Qt6::Sql PRIVATE Qt6::Widgets spdlog::spdlog)

set(SOURCE_FILES
        src/main.cpp
        src/mediainitialization.cpp
        src/mediainitialization.h
        src/startupsplash.cpp
        src/startupsplash.h
        src/logging.h
        src/startuplogging.cpp
        src/startuplogging.h
        src/tablelayout.h
        src/bundledruntime.h
        src/dlgaddsong.cpp
        src/mediabackend.cpp
        src/mediaoutput.cpp
        src/audiooutputguard.cpp
        src/audiooutputguard.h
        src/audionormalization.cpp
        src/librarynormalizationscan.cpp
        src/librarycatalog.cpp
        src/librarycompanypriority.h
        src/librarytab.cpp
        src/librarytab.h
        src/analyticstab.cpp
        src/analyticstab.h
        src/librarytabdata.cpp
        src/librarytrackhealth.cpp
        src/trackgaincache.cpp
        src/mzarchive.cpp
        src/mediapreparation.cpp
        src/breakplaylistimporter.cpp
        src/breakplaylistimporter.h
        src/okjutil.h
        src/okjtypes.cpp
        src/dlgvideopreview.cpp
        src/mainwindow.cpp
        src/nightendtimecontrol.cpp
        src/nightendtimecontrol.h
        src/overflowlabel.cpp
        src/overflowlabel.h
        src/dbupdater.cpp
        src/directorymonitor.cpp
        src/directorylisting.h
        src/dlgkeychange.cpp
        src/dlgdatabase.cpp
        src/dlgrequests.cpp
        src/dlgregularexport.cpp
        src/dlgregularhistory.cpp
        src/dlgregularimport.cpp
        src/regularsimport.cpp
        src/dlgregularsingers.cpp
        src/dlgsettings.cpp
        src/dlgcdg.cpp
        src/backgroundvideo.cpp
        src/backgroundvideo.h
        src/rotationdisplay.cpp
        src/rotationdisplay.h
        src/models/tablemodelbreaksongs.cpp
        src/models/tablemodelcustomnamingpatterns.cpp
        src/models/tablemodelhistorysingers.cpp
        src/models/tablemodelhistorysongs.cpp
        src/models/tablemodelkaraokesongs.cpp
        src/models/tablemodelkaraokesourcedirs.cpp
        src/models/tablemodelplaylistsongs.cpp
        src/models/tablemodelqueuesongs.cpp
        src/models/tablemodelrequests.cpp
        src/models/tablemodelrotation.cpp
        src/models/tablemodelsongshopsongs.cpp
        src/tagreader.cpp
        src/bmdbupdatethread.cpp
        src/settings.cpp
        src/bmdbdialog.cpp
        src/dlgcustompatterns.cpp
        src/audiorecorder.cpp
        src/recordingmix.cpp
        src/okjsongbookapi.cpp
        src/songbookupload.cpp
        src/dlgdbupdate.cpp
        src/dlgbookcreator.cpp
        src/dlgeq.cpp
        src/audiofader.cpp
        src/customlineedit.cpp
        src/tickernew.cpp
        src/updatechecker.cpp
        src/videodisplay.cpp
        src/xbrz.cpp
        src/xbrz.h
        src/volslider.cpp
        src/dlgaddsinger.cpp
        src/songshop.cpp
        src/dlgsongshop.cpp
        src/simplecrypt.cpp
        src/dlgsongshoppurchase.cpp
        src/dlgsetpassword.cpp
        src/dlgpassword.cpp
        src/dlgpurchaseprogress.cpp
        src/karaokefileinfo.cpp
        src/karaokefilepatternresolver.cpp
        src/custompattern.cpp
        src/dlgeditsong.cpp
        src/soundsgrid.cpp
        src/runguard/runguard.cpp
        src/durationlazyupdater.cpp
        src/idledetect.cpp
        src/databaseworker.cpp
        src/databaseschema.cpp
        src/databasecleanup.cpp
        src/songedit.cpp
        src/mainwindow.h
        src/dlgaddsong.h
        src/dlgvideopreview.h
        src/mediabackend.h
        src/localmediauri.h
        src/mzarchive.h
        src/mediapreparation.h
        src/okjutil.h
        src/okjtypes.h
        src/dbupdater.h
        src/directorymonitor.h
        src/dlgkeychange.h
        src/dlgdatabase.h
        src/dlgrequests.h
        src/dlgregularexport.h
        src/dlgregularhistory.h
        src/dlgregularimport.h
        src/historyview.h
        src/regularpathmapping.h
        src/regularsimport.h
        src/dlgregularsingers.h
        src/dlgsettings.h
        src/dlgcdg.h
        src/models/tablemodelbreaksongs.h
        src/models/tablemodelcustomnamingpatterns.h
        src/models/tablemodelhistorysingers.h
        src/models/tablemodelhistorysongs.h
        src/models/tablemodelkaraokesongs.h
        src/models/tablemodelkaraokesourcedirs.h
        src/models/tablemodelplaylistsongs.h
        src/models/tablemodelqueuesongs.h
        src/models/tablemodelrequests.h
        src/models/tablemodelrotation.h
        src/models/tablemodelsongshopsongs.h
        src/tagreader.h
        src/bmdbupdatethread.h
        src/settings.h
        src/bmdbdialog.h
        src/dlgcustompatterns.h
        src/audiorecorder.h
        src/recordingmix.h
        src/okjsongbookapi.h
        src/songbookupload.h
        src/dlgdbupdate.h
        src/dlgbookcreator.h
        src/dlgeq.h
        src/audiofader.h
        src/customlineedit.h
        src/tickernew.h
        src/updatechecker.h
        src/videodisplay.h
        src/volslider.h
        src/okjversion.h
        src/dlgaddsinger.h
        src/songshop.h
        src/dlgsongshop.h
        src/simplecrypt.h
        src/dlgsongshoppurchase.h
        src/dlgsetpassword.h
        src/dlgpassword.h
        src/dlgpurchaseprogress.h
        src/karaokefileinfo.h
        src/karaokefilepatternresolver.h
        src/custompattern.h
        src/dlgeditsong.h
        src/soundsgrid.h
        src/runguard/runguard.h
        src/models/tableviewtooltipfilter.h
        src/durationlazyupdater.h
        src/idledetect.h
        src/databaseworker.h
        src/databaseschema.h
        src/songedit.h
        src/mainwindow.ui
        src/dlgaddsong.ui
        src/dlgkeychange.ui
        src/dlgdatabase.ui
        src/dlgrequests.ui
        src/dlgregularexport.ui
        src/dlgregularimport.ui
        src/dlgregularsingers.ui
        src/dlgsettings.ui
        src/dlgcdg.ui
        src/bmdbdialog.ui
        src/dlgcustompatterns.ui
        src/dlgdbupdate.ui
        src/dlgbookcreator.ui
        src/dlgeq.ui
        src/dlgaddsinger.ui
        src/dlgsongshop.ui
        src/dlgsongshoppurchase.ui
        src/dlgsetpassword.ui
        src/dlgpassword.ui
        src/dlgpurchaseprogress.ui
        src/dlgeditsong.ui
        src/dlgvideopreview.ui
        src/resources.qrc
)

set(LIBRARIES
        spdlog::spdlog
        zip
        tag
        ${GSTREAMER_LIBRARIES}
        Qt6::Widgets
        Qt6::Core
        Qt6::Gui
        Qt6::Sql
        Qt6::Network
        Qt6::NetworkAuth
        Qt6::Svg
        Qt6::PrintSupport
        Qt6::Concurrent
        Qt6::Multimedia
        Qt6::WebSockets
)

option(OPENKJ_BUILD_SMOKE_TESTS "Build isolated Qt/SQLite/GStreamer runtime checks" OFF)
if(OPENKJ_BUILD_SMOKE_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_executable(openkj-logging-test packaging/logging_test.cpp src/startuplogging.cpp)
    target_link_libraries(openkj-logging-test PRIVATE Qt6::Core spdlog::spdlog)
    add_test(NAME logging COMMAND openkj-logging-test)
    set_tests_properties(logging PROPERTIES TIMEOUT 10)
    add_executable(openkj-database-schema-test
        packaging/database_schema_test.cpp src/databaseschema.cpp src/databasecleanup.cpp src/trackgaincache.cpp)
    target_link_libraries(openkj-database-schema-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Sql)
    add_test(NAME database-schema COMMAND openkj-database-schema-test)
    set_tests_properties(database-schema PROPERTIES TIMEOUT 15)
    add_executable(openkj-analytics-test
        packaging/analytics_test.cpp src/databaseschema.cpp src/databasecleanup.cpp src/trackgaincache.cpp
        src/databaseworker.cpp src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp src/analyticstab.cpp)
    target_link_libraries(openkj-analytics-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Widgets
        Qt6::Sql spdlog::spdlog)
    add_test(NAME analytics COMMAND openkj-analytics-test)
    set_tests_properties(analytics PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-regulars-import-test
        packaging/regulars_import_test.cpp src/databaseschema.cpp src/regularsimport.cpp)
    target_link_libraries(openkj-regulars-import-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Sql)
    add_test(NAME regulars-import COMMAND openkj-regulars-import-test)
    set_tests_properties(regulars-import PROPERTIES TIMEOUT 15)
    add_executable(openkj-regular-history-edit-test
        packaging/regular_history_edit_test.cpp src/databaseschema.cpp src/dlgregularsingers.cpp
        src/dlgregularsingers.ui src/dlgregularhistory.cpp src/customlineedit.cpp
        src/models/tablemodelhistorysingers.cpp src/models/tablemodelhistorysongs.cpp src/models/tablemodelkaraokesongs.cpp
        src/models/tablemodelrotation.cpp src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp src/resources.qrc)
    target_link_libraries(openkj-regular-history-edit-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg Qt6::Concurrent spdlog::spdlog)
    add_test(NAME regular-history-edit COMMAND openkj-regular-history-edit-test)
    set_tests_properties(regular-history-edit PROPERTIES TIMEOUT 20 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-song-edit-test packaging/song_edit_test.cpp src/songedit.cpp src/databaseschema.cpp)
    target_link_libraries(openkj-song-edit-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Sql)
    add_test(NAME song-edit COMMAND openkj-song-edit-test
        -o -,txt -o song-edit-results.txt,txt)
    set_tests_properties(song-edit PROPERTIES TIMEOUT 15)
    add_executable(openkj-run-guard-test packaging/run_guard_test.cpp src/runguard/runguard.cpp)
    target_link_libraries(openkj-run-guard-test PRIVATE Qt6::Core)
    add_test(NAME run-guard COMMAND openkj-run-guard-test)
    set_tests_properties(run-guard PROPERTIES TIMEOUT 20)
    add_executable(openkj-library-sort-test
        packaging/library_sort_test.cpp src/models/tablemodelkaraokesongs.cpp
        src/models/tablemodelhistorysongs.cpp
        src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp src/resources.qrc)
    target_link_libraries(openkj-library-sort-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg Qt6::Concurrent spdlog::spdlog)
    add_test(NAME library-sort COMMAND openkj-library-sort-test)
    set_tests_properties(library-sort PROPERTIES TIMEOUT 60 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-library-catalog-test packaging/library_catalog_test.cpp src/librarycatalog.cpp)
    target_link_libraries(openkj-library-catalog-test PRIVATE Qt6::Core Qt6::Sql)
    add_test(NAME library-catalog COMMAND openkj-library-catalog-test)
    set_tests_properties(library-catalog PROPERTIES TIMEOUT 20)
    add_executable(openkj-library-tab-data-test packaging/library_tab_data_test.cpp
        src/librarytabdata.cpp src/librarytrackhealth.cpp src/databaseschema.cpp src/mzarchive.cpp)
    target_link_libraries(openkj-library-tab-data-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Sql spdlog::spdlog zip)
    add_test(NAME library-tab-data COMMAND openkj-library-tab-data-test)
    set_tests_properties(library-tab-data PROPERTIES TIMEOUT 25)
    add_executable(openkj-library-tab-test packaging/library_tab_test.cpp
        src/librarytab.cpp src/librarytabdata.cpp src/librarycatalog.cpp src/librarytrackhealth.cpp
        src/databaseschema.cpp src/mzarchive.cpp src/settings.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-library-tab-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Concurrent spdlog::spdlog zip)
    add_test(NAME library-tab COMMAND openkj-library-tab-test)
    set_tests_properties(library-tab PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-break-song-lookups-test
        packaging/break_song_lookups_test.cpp src/models/tablemodelbreaksongs.cpp
        src/models/tablemodelplaylistsongs.cpp src/settings.cpp src/simplecrypt.cpp src/resources.qrc)
    target_link_libraries(openkj-break-song-lookups-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg spdlog::spdlog)
    add_test(NAME break-song-lookups COMMAND openkj-break-song-lookups-test)
    set_tests_properties(break-song-lookups PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-playlist-import-test
        packaging/playlist_import_test.cpp src/breakplaylistimporter.cpp src/tagreader.cpp)
    target_link_libraries(openkj-playlist-import-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Concurrent spdlog::spdlog tag)
    add_test(NAME playlist-import COMMAND openkj-playlist-import-test)
    set_tests_properties(playlist-import PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-break-music-scan-test
        packaging/break_music_scan_test.cpp src/bmdbupdatethread.cpp src/tagreader.cpp
        src/bmdbdialog.cpp src/bmdbdialog.ui src/dlgdbupdate.cpp src/dlgdbupdate.ui)
    target_link_libraries(openkj-break-music-scan-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Concurrent spdlog::spdlog tag)
    add_test(NAME break-music-scan COMMAND openkj-break-music-scan-test)
    set_tests_properties(break-music-scan PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-table-layout-test packaging/table_layout_test.cpp)
    target_link_libraries(openkj-table-layout-test PRIVATE Qt6::Test Qt6::Widgets)
    add_test(NAME table-layout COMMAND openkj-table-layout-test)
    set_tests_properties(table-layout PROPERTIES TIMEOUT 15 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-source-folder-scan-test
        packaging/source_folder_scan_test.cpp src/dbupdater.cpp
        src/karaokefileinfo.cpp src/karaokefilepatternresolver.cpp src/custompattern.cpp src/tagreader.cpp
        src/mzarchive.cpp src/settings.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-source-folder-scan-test PRIVATE ${LIBRARIES} Qt6::Test)
    add_test(NAME source-folder-scan COMMAND openkj-source-folder-scan-test)
    # This suite creates 14,000 files, which can take longer on hosted macOS runners.
    set_tests_properties(source-folder-scan PROPERTIES TIMEOUT 90 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(openkj-directory-listing-test packaging/directory_listing_test.cpp)
    target_link_libraries(openkj-directory-listing-test PRIVATE Qt6::Core)
    add_test(NAME directory-listing COMMAND openkj-directory-listing-test)
    set_tests_properties(directory-listing PROPERTIES TIMEOUT 15)
    add_executable(openkj-simplecrypt-compat-test packaging/simplecrypt_compat_test.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-simplecrypt-compat-test PRIVATE Qt6::Core)
    add_test(NAME simplecrypt-compat COMMAND openkj-simplecrypt-compat-test)
    set_tests_properties(simplecrypt-compat PROPERTIES TIMEOUT 10)
    add_executable(openkj-runtime-smoke packaging/runtime_smoke.cpp src/mediainitialization.cpp src/audionormalization.cpp src/trackgaincache.cpp src/mzarchive.cpp)
    target_link_libraries(openkj-runtime-smoke PRIVATE Qt6::Widgets Qt6::Sql Qt6::Concurrent
        zip spdlog::spdlog ${GSTREAMER_LIBRARIES})
    add_test(NAME runtime-smoke COMMAND openkj-runtime-smoke)
    set_tests_properties(runtime-smoke PROPERTIES TIMEOUT 45 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    if(TARGET PkgConfig::KEYFINDER)
        add_executable(openkj-track-key-test packaging/track_key_test.cpp src/mzarchive.cpp ${TRACK_KEY_SOURCES})
        target_link_libraries(openkj-track-key-test PRIVATE Qt6::Core Qt6::Sql Qt6::Test
            zip spdlog::spdlog ${GSTREAMER_LIBRARIES} PkgConfig::KEYFINDER)
        add_test(NAME track-key COMMAND openkj-track-key-test)
        set_tests_properties(track-key PROPERTIES TIMEOUT 45)
    endif()

    add_executable(openkj-queue-append-test
        tests/queue_append.cpp
        src/databaseworker.cpp
        src/okjtypes.cpp
        src/settings.cpp
        src/simplecrypt.cpp)
    target_link_libraries(openkj-queue-append-test PRIVATE openkj-analytics-data Qt6::Widgets Qt6::Sql spdlog::spdlog)
    add_test(NAME queue-append COMMAND openkj-queue-append-test)
    set_tests_properties(queue-append PROPERTIES TIMEOUT 15 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-queue-loading-test
        packaging/queue_loading_test.cpp src/databaseworker.cpp src/models/tablemodelrotation.cpp
        src/models/tablemodelqueuesongs.cpp src/models/tablemodelkaraokesongs.cpp
        src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp src/resources.qrc)
    target_link_libraries(openkj-queue-loading-test PRIVATE openkj-analytics-data Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg Qt6::Concurrent spdlog::spdlog)
    add_test(NAME queue-loading COMMAND openkj-queue-loading-test)
    set_tests_properties(queue-loading PROPERTIES TIMEOUT 30 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(openkj-audio-outputs-test
        packaging/audio_outputs_test.cpp
        src/mediaoutput.cpp src/audiooutputguard.cpp
        src/mediabackend.cpp src/audionormalization.cpp src/trackgaincache.cpp
        src/librarynormalizationscan.cpp
        src/mzarchive.cpp src/audiofader.cpp src/recordingmix.cpp
        src/dlgvideopreview.cpp src/dlgvideopreview.ui src/mediapreparation.cpp
        src/videodisplay.cpp src/volslider.cpp src/xbrz.cpp src/settings.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-audio-outputs-test PRIVATE ${LIBRARIES} Qt6::Test)
    add_test(NAME audio-outputs COMMAND openkj-audio-outputs-test)
    set_tests_properties(audio-outputs PROPERTIES TIMEOUT 75 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-audio-recorder-test
        packaging/audio_recorder_test.cpp src/audiorecorder.cpp src/recordingmix.cpp src/settings.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-audio-recorder-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Multimedia spdlog::spdlog ${GSTREAMER_LIBRARIES})
    add_test(NAME audio-recorder COMMAND openkj-audio-recorder-test)
    set_tests_properties(audio-recorder PROPERTIES TIMEOUT 15)
    add_executable(openkj-network-handling-test
        packaging/network_handling_test.cpp src/songshop.cpp src/updatechecker.cpp
        src/songbookupload.cpp src/okjsongbookapi.cpp src/idledetect.cpp
        src/mzarchive.cpp src/settings.cpp src/simplecrypt.cpp)
    target_link_libraries(openkj-network-handling-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Network
        Qt6::Concurrent Qt6::Sql spdlog::spdlog zip tag)
    add_test(NAME network-handling COMMAND openkj-network-handling-test)
    set_tests_properties(network-handling PROPERTIES TIMEOUT 20)
    add_executable(openkj-add-song-dialog-test
        packaging/add_song_dialog_test.cpp src/dlgaddsong.cpp src/dlgaddsong.ui
        src/models/tablemodelrotation.cpp src/models/tablemodelqueuesongs.cpp
        src/models/tablemodelkaraokesongs.cpp src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp
        src/resources.qrc)
    target_link_libraries(openkj-add-song-dialog-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg Qt6::Concurrent spdlog::spdlog)
    add_test(NAME add-song-dialog COMMAND openkj-add-song-dialog-test)
    set_tests_properties(add-song-dialog PROPERTIES TIMEOUT 20 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_executable(openkj-rotation-display-test
        packaging/rotation_display_test.cpp src/rotationdisplay.cpp src/backgroundvideo.cpp
        src/nightendtimecontrol.cpp
        src/videodisplay.cpp src/xbrz.cpp
        src/models/tablemodelrotation.cpp src/okjtypes.cpp src/settings.cpp src/simplecrypt.cpp
        src/resources.qrc)
    target_link_libraries(openkj-rotation-display-test PRIVATE Qt6::Test Qt6::Widgets Qt6::Sql
        Qt6::Svg Qt6::Multimedia Qt6::Concurrent spdlog::spdlog)
    add_test(NAME rotation-display COMMAND openkj-rotation-display-test)
    set_tests_properties(rotation-display PROPERTIES TIMEOUT 20 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

if (${CMAKE_SYSTEM_NAME} MATCHES "Linux" OR ${CMAKE_SYSTEM_NAME} MATCHES "FreeBSD")
    add_executable(openkj
            ${SOURCE_FILES}
            )
    target_link_libraries(openkj PRIVATE openkj-analytics-data ${LIBRARIES})

    install(
            TARGETS openkj
            DESTINATION bin
            COMPONENT OpenKJRuntime
    )
    install(
            FILES src/Icons/org.openkj.OpenKJ.svg
            DESTINATION share/icons/hicolor/scalable/apps
            COMPONENT OpenKJRuntime
    )
    install(
            FILES src/org.openkj.OpenKJ.desktop
            DESTINATION share/applications
            COMPONENT OpenKJRuntime
    )
    install(
            FILES src/org.openkj.OpenKJ.metainfo.xml
            DESTINATION share/metainfo
            COMPONENT OpenKJRuntime
    )
    if(OPENKJ_BUILD_SMOKE_TESTS)
        install(TARGETS openkj-runtime-smoke DESTINATION libexec COMPONENT OpenKJRuntime)
    endif()

    # ---------------------------------------------------------------------------
    # Optional AppImage — produces a single self-contained executable.
    # Enable with:  cmake -DBUILD_APPIMAGE=ON ...
    # Requires linuxdeploy and linuxdeploy-plugin-qt on PATH or in the build dir.
    # ---------------------------------------------------------------------------
    option(BUILD_APPIMAGE "Build a self-contained AppImage (Linux only)" OFF)
    if (BUILD_APPIMAGE)
        find_program(LINUXDEPLOY linuxdeploy linuxdeploy-x86_64.AppImage
            HINTS ${CMAKE_BINARY_DIR} ENV PATH)
        find_program(LINUXDEPLOY_PLUGIN_QT linuxdeploy-plugin-qt linuxdeploy-plugin-qt-x86_64.AppImage
            HINTS ${CMAKE_BINARY_DIR} ENV PATH)

        if (LINUXDEPLOY AND LINUXDEPLOY_PLUGIN_QT)
            # Build the AppDir from the cmake install tree, then package it.
            add_custom_command(TARGET openkj POST_BUILD
                COMMAND ${CMAKE_COMMAND} --install ${CMAKE_BINARY_DIR}
                        --prefix ${CMAKE_BINARY_DIR}/AppDir/usr
                COMMAND ${CMAKE_COMMAND} -E env
                        QMAKE=${Qt6_DIR}/../../../bin/qmake
                        OUTPUT=${CMAKE_BINARY_DIR}/OpenKJ-${sem_ver}-x86_64.AppImage
                    "${LINUXDEPLOY}"
                        --appdir ${CMAKE_BINARY_DIR}/AppDir
                        --plugin qt
                        --output appimage
                COMMENT "Building AppImage..."
            )
            message(STATUS "AppImage build enabled: linuxdeploy found at ${LINUXDEPLOY}")
        else()
            message(WARNING "BUILD_APPIMAGE=ON but linuxdeploy or linuxdeploy-plugin-qt not found.\n"
                "Download from https://github.com/linuxdeploy/linuxdeploy/releases and place in the build directory.")
        endif()
    endif()
endif ()

option(OPENKJ_MACOS_DEPLOY "Bundle dependencies into the macOS application" ON)
if (${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
    set(openkj_ICON ${CMAKE_CURRENT_SOURCE_DIR}/src/Icons/OpenKJ.icns)

    set_source_files_properties(${openkj_ICON} PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources"
            )
    qt_add_executable(openkj
            MACOSX_BUNDLE
            ${openkj_ICON}
            ${SOURCE_FILES}
            ${TRACK_KEY_SOURCES}
            src/dlgtrackkey.cpp src/dlgtrackkey.h
            )
    set_target_properties(openkj PROPERTIES
            BUNDLE True
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/src/Info.plist.in
            MACOSX_BUNDLE_GUI_IDENTIFIER org.openkj.openkj
            MACOSX_BUNDLE_BUNDLE_NAME OpenKJ
            MACOSX_BUNDLE_BUNDLE_VERSION ${sem_ver}
            MACOSX_BUNDLE_SHORT_VERSION_STRING ${sem_ver}
            MACOSX_BUNDLE_ICON_FILE OpenKJ.icns
            # Ensure rpath inside the bundle is set so the linker embeds it
            MACOSX_RPATH TRUE
            BUILD_WITH_INSTALL_RPATH TRUE
            INSTALL_RPATH "@executable_path/../Frameworks"
            )
    target_compile_definitions(openkj PRIVATE OPENKJ_HAVE_TRACK_KEY)
    target_link_libraries(openkj PRIVATE openkj-analytics-data ${LIBRARIES} PkgConfig::KEYFINDER
        "-framework CoreAudio" "-framework CoreFoundation")
    if(TARGET openkj-audio-outputs-test)
        target_link_libraries(openkj-audio-outputs-test PRIVATE "-framework CoreAudio" "-framework CoreFoundation")
    endif()
    target_include_directories(openkj PRIVATE
            src
            ${taglib_SOURCE_DIR}/taglib/toolkit
            ${taglib_SOURCE_DIR}/taglib
    )

    qt_import_plugins(openkj
        INCLUDE_BY_TYPE permissions
    )

    # Development builds use Homebrew's runtime plus the locally built
    # SoundTouch plugin. Packaging relocates this plugin's dependencies later.
    set(_openkj_soundtouch_default
        "${CMAKE_CURRENT_SOURCE_DIR}/build-macos-deps/soundtouch-1.28.8/ext/soundtouch/libgstsoundtouch.dylib")
    if(NOT EXISTS "${_openkj_soundtouch_default}")
        set(_openkj_soundtouch_default
            "${CMAKE_CURRENT_SOURCE_DIR}/../gstreamer-build/gstreamer/build-soundtouch-standalone/ext/soundtouch/libgstsoundtouch.dylib")
    endif()
    if(DEFINED ENV{SOUNDTOUCH_PLUGIN})
        set(_openkj_soundtouch_default "$ENV{SOUNDTOUCH_PLUGIN}")
    endif()
    set(OPENKJ_SOUNDTOUCH_PLUGIN
        "${_openkj_soundtouch_default}"
        CACHE FILEPATH "Custom GStreamer SoundTouch plugin for macOS")
    if(EXISTS "${OPENKJ_SOUNDTOUCH_PLUGIN}")
        if(OPENKJ_BUILD_SMOKE_TESTS)
            get_filename_component(_openkj_soundtouch_dir "${OPENKJ_SOUNDTOUCH_PLUGIN}" DIRECTORY)
            set_property(TEST audio-outputs APPEND PROPERTY ENVIRONMENT
                "GST_PLUGIN_PATH_1_0=${_openkj_soundtouch_dir}")
        endif()
        add_custom_command(TARGET openkj POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory
                    "$<TARGET_BUNDLE_DIR:openkj>/Contents/PlugIns"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${OPENKJ_SOUNDTOUCH_PLUGIN}"
                    "$<TARGET_BUNDLE_DIR:openkj>/Contents/PlugIns/libgstsoundtouch.dylib"
            COMMENT "Including custom GStreamer SoundTouch plugin"
            VERBATIM)
        set_property(TARGET openkj APPEND PROPERTY LINK_DEPENDS "${OPENKJ_SOUNDTOUCH_PLUGIN}")
    endif()

    # -------------------------------------------------------------------------
    # Step 1: Run macdeployqt to bundle Qt frameworks into the .app.
    # This always runs (no BUILDONLY guard) so every build is self-contained.
    # -------------------------------------------------------------------------
    get_target_property(_qt6_qmake_location Qt6::qmake IMPORTED_LOCATION)
    execute_process(
            COMMAND "${_qt6_qmake_location}" -query QT_INSTALL_PREFIX
            RESULT_VARIABLE _qt6_qmake_rc
            OUTPUT_VARIABLE qt6_install_prefix
            OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if (qt6_install_prefix)
        find_program(MACDEPLOYQT macdeployqt
            HINTS "${qt6_install_prefix}"
            PATH_SUFFIXES bin)
        if (MACDEPLOYQT AND OPENKJ_MACOS_DEPLOY)
            add_custom_command(TARGET openkj POST_BUILD
                COMMAND "${MACDEPLOYQT}"
                        "$<TARGET_BUNDLE_DIR:openkj>"
                        -verbose=1
                COMMENT "Running macdeployqt to bundle Qt frameworks..."
            )
        else ()
            message(WARNING "macdeployqt not found — Qt frameworks will NOT be bundled.")
        endif ()
    else ()
        message(WARNING "QT_INSTALL_PREFIX not found — Qt frameworks will NOT be bundled.")
    endif ()

endif ()

if (${CMAKE_SYSTEM_NAME} MATCHES "Windows")
    set(WINDOWS_ICON_RC "src/appicon.rc")
    add_executable(openkj
            ${SOURCE_FILES}
            ${WINDOWS_ICON_RC}
            )
    target_link_libraries(openkj PRIVATE openkj-analytics-data ${LIBRARIES})
    target_include_directories(openkj PRIVATE
            src
            ${taglib_SOURCE_DIR}/taglib/toolkit
            ${taglib_SOURCE_DIR}/taglib
    )
    set_property(
            TARGET openkj
            PROPERTY WIN32_EXECUTABLE true
    )

    # -------------------------------------------------------------------------
    # Step 1: Run windeployqt to copy Qt DLLs and plugins next to the .exe.
    # GStreamer and its dependencies are staged separately by package_windows.py.
    # -------------------------------------------------------------------------
    get_target_property(_qt6_qmake_location Qt6::qmake IMPORTED_LOCATION)
    execute_process(
            COMMAND "${_qt6_qmake_location}" -query QT_INSTALL_PREFIX
            RESULT_VARIABLE _qt6_qmake_rc
            OUTPUT_VARIABLE qt6_install_prefix
            OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if (qt6_install_prefix)
        find_program(WINDEPLOYQT windeployqt
            HINTS "${qt6_install_prefix}"
            PATH_SUFFIXES bin)
        if (WINDEPLOYQT)
            add_custom_command(TARGET openkj POST_BUILD
                COMMAND "${WINDEPLOYQT}"
                        --release
                        --compiler-runtime
                        --no-translations
                        "$<TARGET_FILE:openkj>"
                COMMENT "Running windeployqt to bundle Qt DLLs..."
            )
        else ()
            message(WARNING "windeployqt not found — Qt DLLs will NOT be bundled.")
        endif ()
    else ()
        message(WARNING "QT_INSTALL_PREFIX not found — Qt DLLs will NOT be bundled.")
    endif ()
endif ()


