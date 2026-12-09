cmake_minimum_required(VERSION 3.21)
project(KvkSensRandomizer LANGUAGES C CXX RC)

# Runtime C++ lié statiquement (MSVC) : les exe et la DLL marchent sans installer
# le "Visual C++ Redistributable" (pratique pour partager l'appli).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # pour l'IntelliSense de VS Code

if(NOT WIN32)
    message(FATAL_ERROR "KvkSensRandomizer utilise l'API HID de Windows : compile-le sous Windows.")
endif()

# --- Bibliothèque commune : HID + backends + mesure ----------------------------
add_library(kvksens_core STATIC
    src/hid/HidDevice.cpp
    src/core/BackendRegistry.cpp
    src/backends/logitech/Hidpp20.cpp
    src/backends/logitech/LogitechBackend.cpp
    src/backends/pulsar/PulsarFlashBackend.cpp
    src/backends/pulsar/PulsarXs1Backend.cpp
    src/backends/gwolves/GWolvesBackend.cpp
    src/measure/RawInputMeter.cpp
    src/kovaaks/KovaaksConfig.cpp
)
target_compile_definitions(kvksens_core PUBLIC UNICODE _UNICODE NOMINMAX)
# hid -> HidD_* / HidP_*   setupapi -> énumération   user32 -> Raw Input, fenêtres
target_link_libraries(kvksens_core PUBLIC hid setupapi user32 advapi32)

# --- Ligne de commande (outil de test du DPI : kvksens.exe) -----------------
add_executable(kvksens src/main.cpp)
target_link_libraries(kvksens PRIVATE kvksens_core)

# --- Application : KvkSensRandomizer.exe (WIN32 = pas de console) ------------
add_executable(KvkSensRandomizer WIN32 src/gui/GuiMain.cpp src/overlay/Injector.cpp src/gui/app.rc)
target_link_libraries(KvkSensRandomizer PRIVATE kvksens_core comctl32 gdi32 comdlg32 shell32 ole32)

foreach(t kvksens_core kvksens KvkSensRandomizer)
    if(MSVC)
        target_compile_options(${t} PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(${t} PRIVATE -Wall -Wextra)
    endif()
endforeach()

if(MSVC)
    # Le manifeste vient de app.rc : on évite celui que l'éditeur de liens ajoute.
    target_link_options(KvkSensRandomizer PRIVATE /MANIFEST:NO)
else()
    target_link_options(kvksens PRIVATE -static)
    target_link_options(KvkSensRandomizer PRIVATE -static)
endif()

# --- Overlay dans KovaaK's : DLL injectée (MinHook + Dear ImGui, D3D11) ---------
# Les deux bibliothèques sont téléchargées automatiquement à la configuration.
include(FetchContent)
# SOURCE_SUBDIR inexistant : on télécharge seulement les sources de MinHook et on les
# compile nous-mêmes (mêmes options que le reste, runtime statique compris).
FetchContent_Declare(minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG v1.3.4
    SOURCE_SUBDIR do-not-add-subdirectory)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b)
FetchContent_MakeAvailable(minhook imgui)

add_library(KvkSensRandomizer_overlay SHARED
    src/overlay/OverlayDll.cpp
    src/overlay/overlay.rc
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
    ${minhook_SOURCE_DIR}/src/buffer.c
    ${minhook_SOURCE_DIR}/src/hook.c
    ${minhook_SOURCE_DIR}/src/trampoline.c
    ${minhook_SOURCE_DIR}/src/hde/hde32.c
    ${minhook_SOURCE_DIR}/src/hde/hde64.c
)
target_include_directories(KvkSensRandomizer_overlay PRIVATE ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends
                           ${minhook_SOURCE_DIR}/include)
target_compile_definitions(KvkSensRandomizer_overlay PRIVATE UNICODE _UNICODE NOMINMAX)
target_link_libraries(KvkSensRandomizer_overlay PRIVATE d3d11 dxgi d3dcompiler dwmapi)
set_target_properties(KvkSensRandomizer_overlay PROPERTIES PREFIX "")  # KvkSensRandomizer_overlay.dll (sans "lib" avec MinGW)
if(MSVC)
    target_compile_options(KvkSensRandomizer_overlay PRIVATE /utf-8)
else()
    target_link_options(KvkSensRandomizer_overlay PRIVATE -static)
endif()

# L'appli a besoin de la DLL à côté d'elle : on la compile avec.
add_dependencies(KvkSensRandomizer KvkSensRandomizer_overlay)
