# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
#
# ESP-IDF project file, read by PlatformIO and by idf.py. The node's code
# and its settings are in src/.

cmake_minimum_required(VERSION 3.16)

# The firmware version, printed at boot. ESP-IDF would otherwise take it
# from git describe.
set(PROJECT_VER "0.1.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(t1s_node)
