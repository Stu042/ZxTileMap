cmake_minimum_required(VERSION 3.21)
project(ZxTileMap LANGUAGES CXX)

set(qt_version 6.8.3)
set(qt_download_dir "${CMAKE_BINARY_DIR}/_deps/qt")
set(qt_library_dir "${qt_download_dir}/${qt_version}/gcc_64/lib")
set(qt_config_dir "${qt_library_dir}/cmake/Qt6")

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" OR
   CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "The automatic Qt download requires a native Linux x86-64 build.")
endif()

if(NOT EXISTS "${qt_config_dir}/Qt6Config.cmake" OR
   NOT EXISTS "${qt_library_dir}/libicui18n.so.73" OR
   NOT EXISTS "${qt_library_dir}/libicuuc.so.73" OR
   NOT EXISTS "${qt_library_dir}/libicudata.so.73" OR
   NOT EXISTS "${qt_download_dir}/${qt_version}.installed")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(aqt_venv "${qt_download_dir}/aqt-venv")
    message(STATUS "Downloading Qt ${qt_version} for Linux x86-64")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -m venv "${aqt_venv}"
        COMMAND_ERROR_IS_FATAL ANY
    )
    execute_process(
        COMMAND "${aqt_venv}/bin/python" -m pip install aqtinstall==3.3.0
        COMMAND_ERROR_IS_FATAL ANY
    )
    file(REMOVE_RECURSE "${qt_download_dir}/${qt_version}")
    execute_process(
        COMMAND "${aqt_venv}/bin/python" -m aqt install-qt
                linux desktop "${qt_version}" linux_gcc_64
                --outputdir "${qt_download_dir}" --archives qtbase icu
        COMMAND_ERROR_IS_FATAL ANY
    )
    if(NOT EXISTS "${qt_config_dir}/Qt6Config.cmake")
        message(FATAL_ERROR "The Qt download did not provide ${qt_config_dir}/Qt6Config.cmake.")
    endif()
    if(NOT EXISTS "${qt_library_dir}/libicui18n.so.73" OR
       NOT EXISTS "${qt_library_dir}/libicuuc.so.73" OR
       NOT EXISTS "${qt_library_dir}/libicudata.so.73")
        message(FATAL_ERROR "The Qt download did not provide its ICU 73 libraries.")
    endif()
    file(TOUCH "${qt_download_dir}/${qt_version}.installed")
endif()

# Qt's component packages have independent cache entries from earlier configures.
get_filename_component(qt_packages_dir "${qt_config_dir}" DIRECTORY)
file(GLOB qt_package_configs "${qt_packages_dir}/Qt6*/Qt6*Config.cmake")
foreach(qt_package_config IN LISTS qt_package_configs)
    get_filename_component(qt_package_dir "${qt_package_config}" DIRECTORY)
    get_filename_component(qt_package_name "${qt_package_dir}" NAME)
    if(qt_package_config STREQUAL "${qt_package_dir}/${qt_package_name}Config.cmake")
        set(${qt_package_name}_DIR "${qt_package_dir}" CACHE PATH "Downloaded Qt package directory" FORCE)
    endif()
endforeach()
find_package(Qt6 ${qt_version} EXACT REQUIRED COMPONENTS Widgets
             PATHS "${qt_config_dir}" NO_DEFAULT_PATH)
add_executable(ZxTileMap
    main.cpp
    projectfile.cpp
    mapcanvas.h
    editorwindow.cpp
    editorwindow.h
    palettedelegate.h
    tile.h
    tilecanvas.h
    tilelibrary.h
    tileplacement.h
)
target_compile_features(ZxTileMap PRIVATE cxx_std_17)
target_link_libraries(ZxTileMap PRIVATE Qt6::Widgets)
