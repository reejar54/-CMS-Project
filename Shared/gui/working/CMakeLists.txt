cmake_minimum_required(VERSION 3.19)
project(working LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets SerialPort)
qt_standard_project_setup()

qt_add_executable(working
    WIN32 MACOSX_BUNDLE
    main.cpp
    CmsProtocol.h
    RoleLauncherDialog.h
    RoleLauncherDialog.cpp
    ManagerWindow.h
    ManagerWindow.cpp
    ReceiverWindow.h
    ReceiverWindow.cpp
    Phonebook.h
    Phonebook.cpp
    sound.h
    sound.cpp
    message.h
    message.c
    queue.h
    queue.c
    Codec.h
    Codec.cpp
)

target_link_libraries(working
    PRIVATE
        Qt::Core
        Qt::Widgets
        Qt::SerialPort
)

if(WIN32)
    target_link_libraries(working PRIVATE winmm)
endif()