# SPDX-FileCopyrightText: Copyright (C) 2026 lo3612 (Qbitra additions and modifications)
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 lo3612 (Qbitra additions and modifications)

add_library(qbt_remote STATIC
    addtorrentresult.h
    apiprofile.cpp
    apiprofile.h
    credentialstore.cpp
    credentialstore.h
    connection.cpp
    connectionresources.cpp
    connection.h
    resourceoperations.cpp
    resourceoperations.h
    torrentmetadata.cpp
    torrentmetadata.h
    preaddrenamejob.cpp preaddrenamejob.h
    rssdata.cpp
    rssdata.h
    connectionpreferences.cpp
    connectionpreferences.h
    requestbuilder.cpp
    requestbuilder.h
    queuepreferences.cpp
    queuepreferences.h
    sharingpreferences.cpp
    sharingpreferences.h
    syncstore.cpp
    syncstore.h
    sensitiveinfo.cpp
    sensitiveinfo.h
    serverpreferences.cpp serverpreferences.h
    speedhistory.cpp
    speedhistory.h
    serverprofiles.cpp
    serverprofiles.h
)

target_include_directories(qbt_remote PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(qbt_remote PUBLIC qbt_common_cfg Qt::Core Qt::Network)
if (WIN32)
    target_link_libraries(qbt_remote PRIVATE Advapi32)
endif()


if (REMOTE_CONNECTION_UI)
    configure_file("../base/version.h.in" "base/version.h" @ONLY)
    find_package(Qt6 ${minQt6Version} REQUIRED COMPONENTS Widgets)
    find_package(Qt6Svg ${minQt6Version} REQUIRED)
    find_program(QBITRA_LRELEASE_EXECUTABLE NAMES lrelease lrelease-qt6
        HINTS "${QT_HOST_PATH}/bin" "${Qt6_DIR}/../../../bin"
        DOC "Qt Linguist lrelease executable for the remote GUI translations")
    if (NOT QBITRA_LRELEASE_EXECUTABLE)
        message(FATAL_ERROR "Qt lrelease is required for the remote GUI. Set QBITRA_LRELEASE_EXECUTABLE to its path.")
    endif()
    set(QBITRA_TRANSLATIONS_DIR "${CMAKE_CURRENT_BINARY_DIR}/translations")
    file(MAKE_DIRECTORY "${QBITRA_TRANSLATIONS_DIR}")
    set(QBITRA_TRANSLATION_OUTPUTS)
    foreach(catalog qbitra_zh_CN qtbase_zh_CN)
        set(qm_file "${QBITRA_TRANSLATIONS_DIR}/${catalog}.qm")
        add_custom_command(OUTPUT "${qm_file}"
            COMMAND "${QBITRA_LRELEASE_EXECUTABLE}" -nounfinished
                "${CMAKE_CURRENT_SOURCE_DIR}/translations/${catalog}.ts" -qm "${qm_file}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/translations/${catalog}.ts"
            VERBATIM)
        list(APPEND QBITRA_TRANSLATION_OUTPUTS "${qm_file}")
    endforeach()
    add_custom_target(qbitra_translations DEPENDS ${QBITRA_TRANSLATION_OUTPUTS})
    include("${PROJECT_SOURCE_DIR}/cmake/check-release-sbom.cmake")
    configure_file(translations/qbitra_translations.qrc.in qbitra_translations.qrc @ONLY)
    qt_wrap_ui(REMOTE_UI_HEADERS
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/aboutdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/addtorrentdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/executionlogwidget.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/statsdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/torrentsharelimitswidget.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/rss/rsswidget.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/rss/rssfeeddialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/torrentcreatordialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/mainwindow.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/optionsdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/properties/peersadditiondialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/speedlimitdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/trackersadditiondialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/torrenttagsdialog.ui"
        "${CMAKE_CURRENT_SOURCE_DIR}/../gui/properties/propertieswidget.ui")
    add_library(qbt_remote_widgets STATIC
        aboutdialog.cpp aboutdialog.h
        licensepage.cpp licensepage.h
        legalcontent.cpp legalcontent.h
        releasesbom.cpp releasesbom.h
        apicompatibilitycatalog.cpp apicompatibilitycatalog.h
        webapisupportwidget.cpp webapisupportwidget.h
        addtorrentdialog.cpp addtorrentdialog.h
        tagselector.cpp tagselector.h
        torrentoptionlabels.cpp torrentoptionlabels.h
        branding.cpp branding.h
        appearance.cpp appearance.h
        defaultthemestore.cpp defaultthemestore.h
        uitememanager.cpp uitememanager.h
        uithemedialog.cpp uithemedialog.h
        localization.cpp localization.h
        qbitra_branding.qrc
        qbitra_legal.qrc
        "${CMAKE_CURRENT_BINARY_DIR}/qbitra_translations.qrc"
        connectionbar.cpp connectionbar.h
        connectionpanel.cpp connectionpanel.h
        connectionmanagerdialog.cpp connectionmanagerdialog.h
        serverprofiledelegate.cpp serverprofiledelegate.h
        labeldialog.cpp labeldialog.h
        mainwindow.cpp mainwindow.h
        executionlogwidget.cpp executionlogwidget.h
        statsdialog.cpp statsdialog.h
        torrentsharelimitsdialog.cpp torrentsharelimitsdialog.h
        remotepathdialog.cpp remotepathdialog.h
        torrentexportdialog.cpp torrentexportdialog.h
        rsswidget.cpp rsswidget.h
        searchwidget.cpp searchwidget.h
        servercookiesdialog.cpp servercookiesdialog.h
        servercapabilitiesdialog.cpp servercapabilitiesdialog.h
        rssrulesdialog.cpp rssrulesdialog.h
        rssformwidgets.h
        torrentcreatordialog.cpp torrentcreatordialog.h
        statusbar.cpp statusbar.h
        speedlimitdialog.cpp speedlimitdialog.h
        trackersadditiondialog.cpp trackersadditiondialog.h
        propertieswidget.cpp propertieswidget.h
        optionsdialog.cpp optionsdialog.h
        serverpreferenceseditor.cpp serverpreferenceseditor.h
        optionspathplaceholder.h
        sharingpreferenceswidget.cpp sharingpreferenceswidget.h
        peerlistmodel.cpp peerlistmodel.h
        peerlistwidget.cpp peerlistwidget.h
        peersadditiondialog.cpp peersadditiondialog.h
        contentmodel.cpp contentmodel.h
        contentwidget.cpp contentwidget.h
        transferlistmodel.cpp transferlistmodel.h
        transferlistproxy.cpp transferlistproxy.h
        ../gui/transferlistcolumns.h
        ../gui/statusbarview.cpp ../gui/statusbarview.h
        ../gui/properties/proptabbar.cpp ../gui/properties/proptabbar.h
        ../gui/properties/speedwidget.cpp ../gui/properties/speedwidget.h
        ../gui/properties/speedplotview.cpp ../gui/properties/speedplotview.h
        ../gui/properties/piecesbar.cpp ../gui/properties/piecesbar.h
        ../gui/properties/piecesbarinfo.cpp ../gui/properties/piecesbarinfo.h
        ../gui/properties/downloadedpiecesbar.cpp ../gui/properties/downloadedpiecesbar.h
        ../gui/properties/pieceavailabilitybar.cpp ../gui/properties/pieceavailabilitybar.h
        ../gui/properties/peerlistcolumns.h
        ../gui/torrentcontentcolumns.h
        ../gui/torrentcontentitemdelegate.cpp ../gui/torrentcontentitemdelegate.h
        ../gui/filterpatternformat.h
        ../gui/filterpatternformatmenu.cpp ../gui/filterpatternformatmenu.h
        ../gui/trackerlist/trackerlistcolumns.h
        ../gui/transferlistdelegate.cpp ../gui/transferlistdelegate.h
        ../gui/progressbarpainter.cpp ../gui/progressbarpainter.h
        ../gui/hidabletabwidget.cpp ../gui/hidabletabwidget.h
        ../gui/lineedit.cpp ../gui/lineedit.h
        ../gui/transferlistfilterswidgetitem.cpp ../gui/transferlistfilterswidgetitem.h
        ${REMOTE_UI_HEADERS}
    )
    target_include_directories(qbt_remote_widgets PRIVATE
        "${CMAKE_CURRENT_BINARY_DIR}" "${PROJECT_BINARY_DIR}/generated")
    add_dependencies(qbt_remote_widgets qbitra_translations)
    target_compile_definitions(qbt_remote_widgets PRIVATE
        "QBITRA_VERSION=\"${QBITRA_VERSION}\"" "QBITRA_BUILD_TYPE=\"$<CONFIG>\""
        "QBITRA_SOURCE_REVISION=\"${QBITRA_SOURCE_REVISION}\""
        "QBITRA_SOURCE_DIRTY=\"${QBITRA_SOURCE_DIRTY}\"")
    target_link_libraries(qbt_remote_widgets PUBLIC qbt_remote Qt::Widgets Qt6::Svg)
    if (WIN32)
        target_link_libraries(qbt_remote_widgets PRIVATE Shell32)
    endif()
    add_executable(qbt_remote_gui
        main.cpp
        ../icons/icons.qrc
    )
    target_link_libraries(qbt_remote_gui PRIVATE qbt_remote_widgets)
    set_target_properties(qbt_remote_gui PROPERTIES OUTPUT_NAME Qbitra)
    if (WIN32)
        set_target_properties(qbt_remote_gui PROPERTIES WIN32_EXECUTABLE ON)
        set(QBITRA_VERSION_COMMA
            "${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0")
        set(QBITRA_VERSION_FLAGS 0)
        if (QBITRA_VERSION_SUFFIX)
            set(QBITRA_VERSION_FLAGS VS_FF_PRERELEASE)
        endif()
        configure_file(qbitra-version.rc.in qbitra-version.rc @ONLY)
        target_sources(qbt_remote_gui PRIVATE qbitra.rc
            "${CMAKE_CURRENT_BINARY_DIR}/qbitra-version.rc")
        target_include_directories(qbt_remote_gui PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()
