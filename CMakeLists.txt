cmake_minimum_required(VERSION 3.21)
project(mousedpi LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # pour l'IntelliSense de VS Code

if(NOT WIN32)
    message(FATAL_ERROR "mousedpi utilise l'API HID de Windows : compile-le sous Windows.")
endif()

# --- Bibliothèque commune : HID + backends + mesure ----------------------------
add_library(mousedpi_core STATIC
    src/hid/HidDevice.cpp
    src/core/BackendRegistry.cpp
    src/backends/logitech/Hidpp20.cpp
    src/backends/logitech/LogitechBackend.cpp
    src/backends/pulsar/PulsarFlashBackend.cpp
    src/backends/pulsar/PulsarXs1Backend.cpp
    src/measure/RawInputMeter.cpp
)
target_compile_definitions(mousedpi_core PUBLIC UNICODE _UNICODE NOMINMAX)
# hid -> HidD_* / HidP_*   setupapi -> énumération   user32 -> Raw Input, fenêtres
target_link_libraries(mousedpi_core PUBLIC hid setupapi user32)

# --- Ligne de commande --------------------------------------------------------
add_executable(mousedpi src/main.cpp)
target_link_libraries(mousedpi PRIVATE mousedpi_core)

# --- Interface graphique (WIN32 = pas de console) -----------------------------
add_executable(mousedpi_gui WIN32 src/gui/GuiMain.cpp src/gui/app.rc)
target_link_libraries(mousedpi_gui PRIVATE mousedpi_core comctl32 gdi32)

foreach(t mousedpi_core mousedpi mousedpi_gui)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(${t} PRIVATE -Wall -Wextra)
    endif()
endforeach()

if(MSVC)
    # Le manifeste vient de app.rc : on évite celui que l'éditeur de liens ajoute.
    target_link_options(mousedpi_gui PRIVATE /MANIFEST:NO)
else()
    target_link_options(mousedpi PRIVATE -static)
    target_link_options(mousedpi_gui PRIVATE -static)
endif()
