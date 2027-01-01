## wynpix_tests (Qt Test)

set(WYNPIX_APP_SOURCE_DIR "${PROJECT_SOURCE_DIR}/src")

qt_add_executable(wynpix_tests
    main.cpp
    tst_animationplayer.cpp
    tst_colortransform.cpp
    tst_wynpix.cpp
    testanimations.h
    tst_imagefilter.cpp
    tst_imageviewportcontroller.cpp
    tst_tilegrid.cpp
    tst_viewportinteraction.cpp
    tst_viewtransform.cpp
    tst_decodedpixels.cpp
    tst_decodebudget.cpp
    tst_quickshell.cpp
    tst_singleinstance.cpp
    tst_windowstate.cpp
    tst_upscaledecision.cpp
    tst_devicelosspolicy.cpp
    tst_windowtitle.cpp
    tst_uimetrics.cpp
    tst_overlays.cpp
    tst_thumbnailstrip.cpp
    tst_stripmasonry.cpp
    tst_thumbnailcache.cpp
    tst_thumbnailgeometry.cpp
    tst_thumbnailtaskregistry.cpp
    tst_folderview.cpp
    tst_contextmenu.cpp
    tst_crop.cpp
    tst_svgrasterizer.cpp
    tst_dialogs.cpp
    tst_settingseditor.cpp
    tst_batchprint.cpp
    tst_viewertoggles.cpp
    tst_navigationthrottle.cpp
    tst_rendererrorchannel.cpp
    tst_hdrsource.cpp
    tst_settingsvaluemapping.cpp
    tst_imagelib.cpp
    tst_apng.cpp
    tst_coldstartwindow.cpp
    tst_comfyjsonsanitizer.cpp
    tst_fileoperations.cpp
    tst_trashundo.cpp
    tst_clipboard.cpp
    tst_foldertabs.cpp
    tst_pageoverview.cpp
    tst_apptranslator.cpp
    ../fakes/fakebatchconversionservice.h
    ../fakes/fakesettingsstores.h
    "${WYNPIX_APP_SOURCE_DIR}/components/viewmode/viewmodecontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/shellinfo/windowtitle.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/singleinstance/singleinstancechannel.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/upscaler/upscaledecision.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/upscaler/devicelosspolicy.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/windowstate/windowstatecontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/decodedpixels.cpp"
    # HdrToneMapper::toSdr, the SDR conversion DecodedPixels is given.
    "${WYNPIX_APP_SOURCE_DIR}/utils/hdrtonemapper.cpp"
    # ImageLib scalers and colour adjustments (tst_imagelib.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/utils/imagelib.cpp"
    # The auto white balance of ImageLib and ImageRenderItem.
    "${WYNPIX_APP_SOURCE_DIR}/utils/autocoloradjustments.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/thumbnail.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/decodedthumbnailcache.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/thumbnailcache.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/thumbnailcachemaintenance.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/cache/thumbnailcachewriter.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/thumbnailer/thumbnailgeometry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/thumbnailer/thumbnailtaskregistry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/quick/adapters/directoryviewadapter.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/quick/adapters/themesnapshotbuilder.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/themestore.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/actions.cpp"
    # The shortcut table rules (tst_wynpix.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/actionmanager/shortcutmap.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/inputmap.cpp"
    # The keyboard repeat interval (tst_navigationthrottle.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/utils/keyboardrepeat.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/shortcutbuilder.cpp"
    # The application's Settings under SettingsValueMapping (golden-ini test).
    "${WYNPIX_APP_SOURCE_DIR}/gui/settingseditor/settingsvaluemapping.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/settings.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/apptranslator.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/formatregistry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/stuff.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/videolauncher.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/winvideothumbnail.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/fsentry.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/directorymanager.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/watchers/directorywatcher.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/watchers/watcherevent.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/watchers/watcherworker.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/watchers/windows/windowswatcher.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/directorymanager/watchers/windows/windowsworker.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/script.cpp"
    # The cold-start reveal (tst_coldstartwindow.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/gui/controllers/coldstartwindowcontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/gui/ports/uievents.h"
    "${WYNPIX_APP_SOURCE_DIR}/utils/startuptiming.cpp"
    # The ComfyUI JSON sanitizer (tst_comfyjsonsanitizer.cpp). The parser
    # itself is not linked: it shares a translation unit with the PNG chunk
    # reader, which needs zlib-ng.
    "${WYNPIX_APP_SOURCE_DIR}/components/comfymetadata/comfyjsonsanitizer.cpp"
    # FileOperations and batch conflict resolution (tst_fileoperations.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/utils/fileoperations.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/fileoptask/fileopresolution.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/fileoptask/fileoptaskrunnable.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/foldercoverresolver.cpp"
    # TrashUndoController and RecycleBinStaThread (tst_trashundo.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/trashundo/trashundocontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/winrecyclebin.cpp"
    # ClipboardController (tst_clipboard.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/clipboard/clipboardcontroller.cpp"
    # ImageSizeProvider and DocumentInfo format/header sizing (tst_folderview.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/imagesizeprovider.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/sourcecontainers/documentinfo.cpp"
    # Page Overview cache, provider and controller (tst_pageoverview.cpp).
    "${WYNPIX_APP_SOURCE_DIR}/components/pageoverview/pagethumbnailcache.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/pageoverview/pagethumbnailimageprovider.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/components/pageoverview/pagethumbnailcontroller.cpp"
    "${WYNPIX_APP_SOURCE_DIR}/utils/djvureader.cpp"
)

# Components under test are compiled from the application sources and use
# the application's include root.
target_include_directories(wynpix_tests PRIVATE
    "${WYNPIX_APP_SOURCE_DIR}"
    # In-memory stores of the settings editor (also used by wynpix_qml_tests).
    "${CMAKE_CURRENT_SOURCE_DIR}/../fakes"
)

target_link_libraries(wynpix_tests PRIVATE
    Qt6::Core
    Qt6::Gui
    # SingleInstanceChannel (QLocalServer / QLocalSocket).
    Qt6::Network
    Qt6::Sql
    Qt6::Pdf
    Qt6::Test
    Qt6::Quick
    djvudec
    wynpix_miniz
    wynpix_7z_reader
    wynpix_unrar_reader
    # TileGrid, ImageFilterMode (moc data of RenderEnums), colour transform
    # plans and ColorLutBuilder.
    wynpix_render
    # ImageViewportController and FramePresentationTracker; the view
    # components (ViewTransform, ViewportInteraction, AnimationPlayer, ...)
    # come with it.
    wynpix_ui
    # DwmSetWindowAttribute (WindowStateController suppresses DWM transitions
    # while switching to and from fullscreen).
    dwmapi
    # Win32 Shell / COM APIs (RecycleBinStaThread / WinRecycleBin / WinVideoThumbnail).
    shell32
    ole32
    propsys
)

# The APNG tests load the PNG image plugin itself (tst_apng.cpp); it is not
# built without libspng.
if(TARGET kimg_png)
    add_dependencies(wynpix_tests kimg_png)
    target_compile_definitions(wynpix_tests PRIVATE
        WYNPIX_TEST_PNG_PLUGIN="$<TARGET_FILE:kimg_png>")
endif()

if(TARGET kimg_jxl)
    add_dependencies(wynpix_tests kimg_jxl)
    target_compile_definitions(wynpix_tests PRIVATE
        WYNPIX_TEST_JXL_PLUGIN="$<TARGET_FILE:kimg_jxl>")
endif()

if(TARGET kimg_cbz AND TARGET kimg_7z AND TARGET kimg_rar)
    add_dependencies(wynpix_tests kimg_cbz kimg_7z kimg_rar)
    target_compile_definitions(wynpix_tests PRIVATE
        WYNPIX_TEST_CBZ_PLUGIN="$<TARGET_FILE:kimg_cbz>"
        WYNPIX_TEST_7Z_PLUGIN="$<TARGET_FILE:kimg_7z>"
        WYNPIX_TEST_RAR_PLUGIN="$<TARGET_FILE:kimg_rar>")
endif()

wynpix_configure_test(wynpix_tests)

# wynpix_core_tests links the application sources (except main.cpp/.rc/.qm)
# to test Core, DirectoryPresenter, and ThumbnailerRunnable directly without
# stubs for internal components.
get_target_property(WYNPIX_APP_SOURCES wynpix SOURCES)
get_target_property(WYNPIX_APP_SOURCE_DIR_PROP wynpix SOURCE_DIR)
set(WYNPIX_CORE_TEST_SOURCES "")
foreach(_src IN LISTS WYNPIX_APP_SOURCES)
    if(IS_ABSOLUTE "${_src}")
        set(_abs "${_src}")
    else()
        set(_abs "${WYNPIX_APP_SOURCE_DIR_PROP}/${_src}")
    endif()
    if(_abs MATCHES "(^|/)main\\.cpp$" OR _abs MATCHES "\\.rc$" OR _abs MATCHES "\\.qm$")
        continue()
    endif()
    list(APPEND WYNPIX_CORE_TEST_SOURCES "${_abs}")
endforeach()

qt_add_executable(wynpix_core_tests
    tst_core_video.cpp
    ${WYNPIX_CORE_TEST_SOURCES}
)
get_target_property(WYNPIX_APP_INCLUDES wynpix INCLUDE_DIRECTORIES)
if(WYNPIX_APP_INCLUDES)
    target_include_directories(wynpix_core_tests PRIVATE ${WYNPIX_APP_INCLUDES})
endif()
get_target_property(WYNPIX_APP_DEFS wynpix COMPILE_DEFINITIONS)
if(WYNPIX_APP_DEFS)
    target_compile_definitions(wynpix_core_tests PRIVATE ${WYNPIX_APP_DEFS})
endif()
get_target_property(WYNPIX_APP_LIBS wynpix LINK_LIBRARIES)
if(WYNPIX_APP_LIBS)
    if(EXIV2 AND NOT TARGET Exiv2::exiv2lib)
        set(ZLIB_ROOT "${PROJECT_SOURCE_DIR}/formats/zlib-ng/${WYNPIX_DEPS_INSTALL_NAME}")
        find_package(exiv2 REQUIRED CONFIG
            HINTS "${PROJECT_SOURCE_DIR}/formats/exiv2/${WYNPIX_DEPS_INSTALL_NAME}")
    endif()
    target_link_libraries(wynpix_core_tests PRIVATE ${WYNPIX_APP_LIBS})
endif()
target_link_libraries(wynpix_core_tests PRIVATE Qt6::Test)
wynpix_configure_test(wynpix_core_tests)
set_property(TEST wynpix_core_tests APPEND PROPERTY
    ENVIRONMENT_MODIFICATION "PATH=path_list_append:$<TARGET_FILE_DIR:wynpix>")
