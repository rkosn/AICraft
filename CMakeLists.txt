cmake_minimum_required(VERSION 3.21)
project(AICraft VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network Test Concurrent)
qt_add_executable(AICraft WIN32 src/main.cpp src/ui/mainwindow.cpp src/ui/mainwindow_comfyui.cpp src/ui/mainwindow_task_view.cpp src/ui/mainwindow_settings_page.cpp src/ui/mainwindow.h src/ui/app_navigation_sidebar.h src/ui/app_navigation_sidebar.cpp src/ui/repository_file_page.h src/ui/repository_file_page.cpp src/comfyui/comfy_plugin_search_coordinator.h src/comfyui/comfy_plugin_search_coordinator.cpp src/comfyui/comfy_plugin_repository_coordinator.h src/comfyui/comfy_plugin_repository_coordinator.cpp src/comfyui/comfy_plugin_dependency_coordinator.h src/comfyui/comfy_plugin_dependency_coordinator.cpp src/repository/repository_resolver.h src/repository/repository_resolver.cpp src/repository/download_link_refresher.h src/repository/download_link_refresher.cpp src/download/download_host_profile.h src/download/download_host_profile.cpp src/download/download_progress_presenter.h src/download/download_progress_presenter.cpp src/download/download_completion_processor.h src/download/download_completion_processor.cpp src/download/download_start_planner.h src/download/download_start_planner.cpp src/download/download_response.h src/download/download_file_writer.h src/download/download_transfer_session.h src/download/download_transfer_session.cpp src/comfyui/comfy_dependency_installer.h src/comfyui/comfy_dependency_installer.cpp src/comfyui/comfy_plugin_utils.h src/comfyui/comfy_plugin_utils.cpp src/comfyui/comfy_plugin_page.h src/comfyui/comfy_plugin_page.cpp src/download/download_job.h src/download/download_task_controller.h src/download/download_task_controller.cpp src/download/download_task_history.h src/download/download_task_history.cpp src/ui/download_task_page.h src/ui/download_task_page.cpp src/ui/download_task_widgets.h src/ui/download_task_widgets.cpp src/download/range_downloader.h src/download/range_downloader.cpp src/download/range_transfer_session.h src/download/range_transfer_session.cpp src/download/sparse_file.h src/repository/model_link.h src/repository/model_link.cpp src/repository/hf_tree.h src/repository/hf_tree.cpp src/repository/modelscope_tree.h src/repository/modelscope_tree.cpp src/repository/civitai.h src/repository/civitai.cpp src/common/network_error.h src/common/file_integrity.h src/common/file_io.h resources/aiji.qrc)
target_include_directories(AICraft PRIVATE src/ui src/download src/repository src/comfyui src/common)
target_sources(AICraft PRIVATE
    src/download/single_transfer_coordinator.h
    src/download/single_transfer_coordinator.cpp
    src/download/range_transfer_coordinator.h
    src/download/range_transfer_coordinator.cpp
    src/download/download_verification_coordinator.h
    src/download/download_verification_coordinator.cpp
)
target_link_libraries(AICraft PRIVATE Qt6::Widgets Qt6::Network Qt6::Concurrent)
if(WIN32)
    enable_language(RC)
    target_sources(AICraft PRIVATE resources/aiji.rc)
    target_link_libraries(AICraft PRIVATE shell32 ole32)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt
        HINTS "$ENV{QTDIR}/bin" "${Qt6_DIR}/../../../bin"
        REQUIRED)
    add_custom_command(TARGET AICraft POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-translations --compiler-runtime
            --dir "$<TARGET_FILE_DIR:AICraft>" "$<TARGET_FILE:AICraft>"
        COMMENT "Deploying the matching Qt runtime beside AICraft")
endif()
enable_testing()
set(AICRAFT_TEST_RUNTIME_SOURCES
    src/comfyui/comfy_plugin_search_coordinator.h
    src/comfyui/comfy_plugin_search_coordinator.cpp
    src/comfyui/comfy_plugin_repository_coordinator.h
    src/comfyui/comfy_plugin_repository_coordinator.cpp
    src/comfyui/comfy_plugin_dependency_coordinator.h
    src/comfyui/comfy_plugin_dependency_coordinator.cpp
    src/repository/model_link.cpp
    src/repository/model_link.h
    src/repository/hf_tree.h
    src/repository/hf_tree.cpp
    src/repository/modelscope_tree.h
    src/repository/modelscope_tree.cpp
    src/repository/civitai.h
    src/repository/civitai.cpp
    src/common/network_error.h
    src/download/range_downloader.cpp
    src/download/range_downloader.h
    src/download/download_host_profile.h
    src/download/download_host_profile.cpp
    src/download/download_progress_presenter.h
    src/download/download_progress_presenter.cpp
    src/download/range_transfer_session.cpp
    src/download/range_transfer_session.h
    src/repository/repository_resolver.h
    src/repository/repository_resolver.cpp
    src/repository/download_link_refresher.h
    src/repository/download_link_refresher.cpp
    src/download/download_completion_processor.h
    src/download/download_completion_processor.cpp
    src/download/download_start_planner.h
    src/download/download_start_planner.cpp
    src/download/sparse_file.h
    src/ui/mainwindow.cpp
    src/ui/mainwindow_comfyui.cpp
    src/ui/mainwindow_task_view.cpp
    src/ui/mainwindow_settings_page.cpp
    src/ui/mainwindow.h
    src/ui/app_navigation_sidebar.h
    src/ui/app_navigation_sidebar.cpp
    src/ui/repository_file_page.h
    src/ui/repository_file_page.cpp
    src/download/download_response.h
    src/download/download_file_writer.h
    src/download/download_transfer_session.h
    src/download/download_transfer_session.cpp
    src/download/single_transfer_coordinator.h
    src/download/single_transfer_coordinator.cpp
    src/download/range_transfer_coordinator.h
    src/download/range_transfer_coordinator.cpp
    src/download/download_verification_coordinator.h
    src/download/download_verification_coordinator.cpp
    src/comfyui/comfy_dependency_installer.h
    src/comfyui/comfy_dependency_installer.cpp
    src/comfyui/comfy_plugin_utils.h
    src/comfyui/comfy_plugin_utils.cpp
    src/comfyui/comfy_plugin_page.h
    src/comfyui/comfy_plugin_page.cpp
    src/download/download_job.h
    src/download/download_task_controller.h
    src/download/download_task_controller.cpp
    src/download/download_task_history.h
    src/download/download_task_history.cpp
    src/ui/download_task_page.h
    src/ui/download_task_page.cpp
    src/ui/download_task_widgets.h
    src/ui/download_task_widgets.cpp
    src/common/file_integrity.h
    src/common/file_io.h
    resources/aiji.qrc
)
add_library(aicraft_test_runtime OBJECT ${AICRAFT_TEST_RUNTIME_SOURCES})
target_include_directories(aicraft_test_runtime PRIVATE src/ui src/download src/repository src/comfyui src/common)
target_link_libraries(aicraft_test_runtime PRIVATE Qt6::Widgets Qt6::Network Qt6::Concurrent)

function(add_aicraft_test_target target group source)
    qt_add_executable(${target}
        tests/model_link_test.cpp
        tests/model_link_test_support.h
        ${source}
        $<TARGET_OBJECTS:aicraft_test_runtime>
    )
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${target}")
    target_compile_definitions(${target} PRIVATE MODEL_LINK_TEST_${group})
    target_include_directories(${target} PRIVATE src/ui src/download src/repository src/comfyui src/common)
    target_link_libraries(${target} PRIVATE Qt6::Widgets Qt6::Network Qt6::Test Qt6::Concurrent)
    if(WIN32)
        target_link_libraries(${target} PRIVATE shell32 ole32)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-translations --compiler-runtime
                --dir "$<TARGET_FILE_DIR:${target}>" "$<TARGET_FILE:${target}>"
            COMMENT "Deploying the matching Qt runtime beside ${target}")
    endif()
    add_test(NAME ${target} COMMAND ${target} -o "${CMAKE_CURRENT_BINARY_DIR}/${target}_results.txt,txt")
    set_tests_properties(${target} PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${_aicraft_qt_install_prefix}/plugins/platforms")
endfunction()

get_filename_component(_aicraft_qt_install_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
add_aicraft_test_target(aicraft_download_tests DOWNLOADS tests/model_link_test_downloads.cpp)
add_aicraft_test_target(aicraft_parsing_tests PARSING tests/model_link_test_parsing.cpp)
add_aicraft_test_target(aicraft_ui_tests UI tests/model_link_test_ui.cpp)
add_aicraft_test_target(aicraft_plugin_tests PLUGINS tests/model_link_test_plugins.cpp)



