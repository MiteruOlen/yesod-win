# SPDX-FileCopyrightText: 2026 Miteru
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.20)
project(yesod-win VERSION 0.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(yesod WIN32 main.cpp resources.rc)

target_link_libraries(yesod PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dcomp
    user32
    gdi32
)

# Static-link the runtime so the exe needs no MinGW DLLs on the target.
target_link_options(yesod PRIVATE -static -static-libgcc -static-libstdc++)
