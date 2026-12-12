if(ANDROID)
    set(MI_QT6 ON)
else()
    option(MI_QT6 "Build moneu-mi with Qt 6" OFF)
endif()
if(MI_QT6)
    set(MI_QT Qt6)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets)
else()
    set(MI_QT Qt5)
    find_package(Qt5 5.11 REQUIRED COMPONENTS Core Gui Widgets)
endif()

set(MI_SOURCES
    moneu-mi.cpp
    mainwindow.cpp
    nodehost.cpp
    rpcclient.cpp
    rpcworker.cpp
    historyscanner.cpp
    noisejob.cpp
    backupjob.cpp
    widgets.cpp
    dialogs.cpp
    miutil.cpp
    milang.cpp
    milang_text.cpp
    miningservice.cpp
    mi.qrc
    ${CMAKE_SOURCE_DIR}/src/main.cpp
    ${CMAKE_SOURCE_DIR}/src/miner.cpp
    ${CMAKE_SOURCE_DIR}/src/node/gpu_miner.cpp
)

if(WIN32)
    enable_language(RC)
    set(MI_ICON "${CMAKE_SOURCE_DIR}/src/app/moneu.ico")
    configure_file(res/moneu-mi-res.rc.in
                   ${CMAKE_CURRENT_BINARY_DIR}/moneu-mi-res.rc @ONLY)
    list(APPEND MI_SOURCES ${CMAKE_CURRENT_BINARY_DIR}/moneu-mi-res.rc)
endif()

if(ANDROID)
    option(MI_PHONE_ENTROPY "Make the noise file the phone way: timing, kernel generator and motion sensors" ON)
else()
    option(MI_PHONE_ENTROPY "Make the noise file the phone way: timing, kernel generator and motion sensors" OFF)
endif()
if(MI_PHONE_ENTROPY)
    find_package(${MI_QT} REQUIRED COMPONENTS Sensors)
    list(APPEND MI_SOURCES phoneentropy.cpp)
endif()

if(MI_QT6)
    qt_add_executable(moneu-mi WIN32 MANUAL_FINALIZATION ${MI_SOURCES})
    set_target_properties(moneu-mi PROPERTIES CXX_STANDARD 17)
else()
    add_executable(moneu-mi WIN32 ${MI_SOURCES})
endif()

set_target_properties(moneu-mi PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

target_compile_definitions(moneu-mi PRIVATE
    MONEU_MI
    QT_NO_KEYWORDS
    MI_VERSION="${PROJECT_VERSION}"
)

target_include_directories(moneu-mi PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/crypto
    ${CMAKE_SOURCE_DIR}/src/app
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(moneu-mi PRIVATE
    -Wl,--start-group
    moneu_rpc
    moneu_node
    moneu_net
    moneu_validation
    moneu_storage
    moneu_consensus
    moneu_primitives
    moneu_wallet
    moneu_crypto
    moneu_chainparams
    ${LEVELDB_LIBRARY}
    -Wl,--end-group
    ${MI_QT}::Widgets
    ${MI_QT}::Gui
    ${MI_QT}::Core
    ${Boost_LIBRARIES}
    ${OPENSSL_LIBRARIES}
    ${PLATFORM_LIBRARIES}
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

if(MI_PHONE_ENTROPY)
    target_compile_definitions(moneu-mi PRIVATE MI_PHONE_ENTROPY)
    target_link_libraries(moneu-mi PRIVATE ${MI_QT}::Sensors)
endif()

if(ANDROID)
    math(EXPR MI_VERSION_CODE
         "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    set_target_properties(moneu-mi PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android"
        QT_ANDROID_PACKAGE_NAME "cc.moneu.wallet"
        QT_ANDROID_APP_NAME "MONEU Wallet"
        QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 35
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE ${MI_VERSION_CODE}
    )
    if(NOT COMMAND qt_add_android_permission)
        message(FATAL_ERROR "The Android app needs Qt 6.8 or later")
    endif()
    qt_add_android_permission(moneu-mi NAME android.permission.INTERNET)
    # Mining keeps running with the screen off. The first three are granted
    # by the system at install time without asking. Only the notification is
    # put to the user, and mining works either way.
    qt_add_android_permission(moneu-mi NAME android.permission.FOREGROUND_SERVICE)
    qt_add_android_permission(moneu-mi NAME android.permission.FOREGROUND_SERVICE_SPECIAL_USE)
    qt_add_android_permission(moneu-mi NAME android.permission.WAKE_LOCK)
    qt_add_android_permission(moneu-mi NAME android.permission.POST_NOTIFICATIONS)
    target_link_options(moneu-mi PRIVATE -Wl,-z,max-page-size=16384)
endif()

if(MI_QT6)
    qt_finalize_target(moneu-mi)
endif()
