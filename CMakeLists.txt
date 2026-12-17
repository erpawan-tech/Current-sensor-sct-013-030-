cmake_minimum_required(VERSION 3.16.0)

# Fixed version string (keep identical to APP_VERSION in src/app_config.h). Without it ESP-IDF runs `git describe`.
set(PROJECT_VER "1.0.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(sct013_current_monitor)
