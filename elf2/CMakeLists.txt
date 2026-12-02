cmake_minimum_required(VERSION 3.5)

project(smart_clock VERSION 0.1 LANGUAGES CXX)

set(CMAKE_INCLUDE_CURRENT_DIR ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenSSL REQUIRED)
find_package(OpenCV REQUIRED COMPONENTS core imgproc objdetect)

find_package(QT NAMES Qt6 Qt5 COMPONENTS Widgets Network REQUIRED)
find_package(Qt${QT_VERSION_MAJOR} COMPONENTS Widgets Network REQUIRED)

set(PROJECT_SOURCES
        main.cpp
        mainwindow.cpp
        camerapreview.cpp
        camerapreview.h
        faceengine.cpp
        backend/facestore.cpp
        faceengine.h
        resources.qrc
        mainwindow.h
        mainwindow.ui
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(smart_clock
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
    )
# Define target properties for Android with Qt 6 as:
#    set_property(TARGET smart_clock APPEND PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
#                 ${CMAKE_CURRENT_SOURCE_DIR}/android)
# For more information, see https://doc.qt.io/qt-6/qt-add-executable.html#target-creation
else()
    if(ANDROID)
        add_library(smart_clock SHARED
            ${PROJECT_SOURCES}
        )
# Define properties for Android with Qt 5 after find_package() calls as:
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
    else()
        add_executable(smart_clock
            ${PROJECT_SOURCES}
        )
    endif()
endif()

target_include_directories(smart_clock PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(smart_clock PRIVATE Qt${QT_VERSION_MAJOR}::Widgets OpenSSL::Crypto ${OpenCV_LIBS})

set(INSPIREFACE_ROOT "" CACHE PATH "InspireFace SDK directory")
if(INSPIREFACE_ROOT)
    target_include_directories(smart_clock PRIVATE "${INSPIREFACE_ROOT}/include")
    target_link_libraries(smart_clock PRIVATE "${INSPIREFACE_ROOT}/lib/libInspireFace.so")
    target_compile_definitions(smart_clock PRIVATE HAVE_INSPIREFACE)
endif()

set_target_properties(smart_clock PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER my.example.com
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(smart_clock)
endif()

add_executable(smart_lock_backend backend/server.cpp backend/auth.cpp backend/capture.cpp backend/inference.cpp backend/facestore.cpp backend/doorlink.cpp faceengine.cpp)
target_include_directories(smart_lock_backend PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(smart_lock_backend PRIVATE Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Gui Qt${QT_VERSION_MAJOR}::Network OpenSSL::Crypto)
if(INSPIREFACE_ROOT)
    target_include_directories(smart_lock_backend PRIVATE "${INSPIREFACE_ROOT}/include")
    target_link_libraries(smart_lock_backend PRIVATE "${INSPIREFACE_ROOT}/lib/libInspireFace.so")
    target_compile_definitions(smart_lock_backend PRIVATE HAVE_INSPIREFACE)
endif()
if(UNIX AND NOT APPLE)
    add_library(rknn_core_mask SHARED backend/rknn_core_mask.cpp)
    target_link_libraries(rknn_core_mask PRIVATE dl)
endif()
add_executable(smart_lock_remote remote_main.cpp remotewindow.cpp remotewindow.h namedialog.cpp namedialog.h mainwindow.ui)
target_link_libraries(smart_lock_remote PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
if(INSPIREFACE_ROOT)
    add_executable(face_validation tests/face_validation.cpp)
    target_include_directories(face_validation PRIVATE "${INSPIREFACE_ROOT}/include")
    target_link_libraries(face_validation PRIVATE "${INSPIREFACE_ROOT}/lib/libInspireFace.so")
endif()
option(SMART_LOCK_BUILD_TESTS "Build preview FPS verification tool" OFF)
if(SMART_LOCK_BUILD_TESTS)
    find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Test)
    add_executable(preview_fps tests/preview_fps.cpp remotewindow.cpp remotewindow.h namedialog.cpp namedialog.h mainwindow.ui)
    target_include_directories(preview_fps PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(preview_fps PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
endif()
if(SMART_LOCK_BUILD_TESTS)
    add_executable(facestore_test tests/facestore_test.cpp backend/facestore.cpp)
    target_include_directories(facestore_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(facestore_test PRIVATE Qt${QT_VERSION_MAJOR}::Core)
endif()
if(SMART_LOCK_BUILD_TESTS)
    add_executable(namedialog_test tests/namedialog_test.cpp namedialog.cpp namedialog.h)
    target_include_directories(namedialog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(namedialog_test PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Test)
endif()
if(SMART_LOCK_BUILD_TESTS)
    add_executable(overlay_test tests/overlay_test.cpp remotewindow.cpp remotewindow.h namedialog.cpp namedialog.h mainwindow.ui)
    target_include_directories(overlay_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(overlay_test PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
endif()
if(SMART_LOCK_BUILD_TESTS)
    add_executable(admin_dialog_test tests/admin_dialog_test.cpp remotewindow.cpp remotewindow.h namedialog.cpp namedialog.h mainwindow.ui)
    target_include_directories(admin_dialog_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(admin_dialog_test PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
endif()
