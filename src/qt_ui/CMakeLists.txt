# MSentara — cross-platform 2D/3D animation studio
# Copyright (C) 2026 The MSentara Authors
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.

# Qt 6 desktop frontend (MSentaraQt).
#
# Links only the GPU-free libraries (core + formats) plus Qt, so the Qt app and
# the sokol/ImGui app build side by side from one tree. Image decoding
# (stb_image/gif-h) and audio playback (miniaudio) are reused by compiling the
# platform layer's two GPU-free translation units into this target directly;
# linking msentara_platform would drag sokol in.
add_executable(MSentaraQt
    main.cpp
    MainWindow.cpp
    ModelDocument.cpp
    Scene2DDocument.cpp
    ViewportWidget.cpp
    Widgets.cpp
    MainWindow.hpp
    ModelDocument.hpp
    Scene2DDocument.hpp
    ViewportWidget.hpp
    Widgets.hpp
    ../platform/ImageIO.cpp
    ../platform/AudioEngine.cpp
)
target_include_directories(MSentaraQt PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_include_directories(MSentaraQt SYSTEM PRIVATE
    "${STB_INCLUDE_DIR}"
    "${GIFH_INCLUDE_DIR}"
)
target_link_libraries(MSentaraQt PRIVATE
    msentara_core
    msentara_formats
    # The single miniaudio implementation translation unit (shared with the
    # sokol app) so this target does not compile it a second time.
    miniaudio
    Qt6::Widgets
    Qt6::OpenGLWidgets
)

# Q_OBJECT lives in the headers, so moc has to run over them.
set_target_properties(MSentaraQt PROPERTIES AUTOMOC ON)

# The stylesheet is compiled into the binary, so the app works from any working
# directory (and from an installed prefix) with no data-file lookup.
qt_add_resources(MSentaraQt "msentara_theme"
    PREFIX "/"
    FILES DarkTheme.qss
)

msentara_set_warnings(MSentaraQt)
