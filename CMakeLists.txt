cmake_minimum_required(VERSION 3.21)
project(AICraft VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network Test Concurrent)
qt_add_executable(AICraft WIN32 src/main.cpp src/ui/mainwindow.cpp src/ui/mainwindow.h src/ui/repository_file_page.h src/ui/repository_file_page.cpp src/comfyui/comfy_plugin_search_coordinator.h src/comfyui/comfy_plugin_search_coordinator.cpp src/comfyui/comfy_plugin_repository_coordinator.h src/comfyui/comfy_plugin_repository_coordinator.cpp src/comfyui/comfy_plugin_dependency_coordinator.h src/comfyui/comfy_plugin_dependency_coordinator.cpp src/repository/repository_resolver.h src/repository/repository_resolver.cpp src/download/download_completion_processor.h src/download/download_completion_processor.cpp src/download/download_response.h src/download/download_file_writer.h src/download/download_transfer_session.h src/download/download_transfer_session.cpp src/comfyui/comfy_dependency_installer.h src/comfyui/comfy_dependency_installer.cpp src/comfyui/comfy_plugin_utils.h src/comfyui/comfy_plugin_utils.cpp src/comfyui/comfy_plugin_page.h src/comfyui/comfy_plugin_page.cpp src/download/download_job.h src/download/download_task_controller.h src/download/download_task_controller.cpp src/download/download_task_history.h src/download/download_task_history.cpp src/ui/download_task_page.h src/ui/download_task_page.cpp src/ui/download_task_widgets.h src/ui/download_task_widgets.cpp src/download/range_downloader.h src/download/range_downloader.cpp src/download/range_transfer_session.h src/download/range_transfer_session.cpp src/download/sparse_file.h src/repository/model_link.h src/repository/model_link.cpp src/repository/hf_tree.h src/repository/hf_tree.cpp src/repository/modelscope_tree.h src/repository/modelscope_tree.cpp src/repository/civitai.h src/repository/civitai.cpp src/common/network_error.h src/common/file_integrity.h src/common/file_io.h resources/aiji.qrc)
target_include_directories(AICraft PRIVATE src/ui src/download src/repository src/comfyui src/common)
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
qt_add_executable(model_link_test tests/model_link_test.cpp tests/model_link_test_support.h tests/model_link_test_downloads.cpp tests/model_link_test_parsing.cpp tests/model_link_test_ui.cpp tests/model_link_test_plugins.cpp src/comfyui/comfy_plugin_search_coordinator.h src/comfyui/comfy_plugin_search_coordinator.cpp src/comfyui/comfy_plugin_repository_coordinator.h src/comfyui/comfy_plugin_repository_coordinator.cpp src/comfyui/comfy_plugin_dependency_coordinator.h src/comfyui/comfy_plugin_dependency_coordinator.cpp src/repository/model_link.cpp src/repository/model_link.h src/repository/hf_tree.h src/repository/hf_tree.cpp src/repository/modelscope_tree.h src/repository/modelscope_tree.cpp src/repository/civitai.h src/repository/civitai.cpp src/common/network_error.h src/download/range_downloader.cpp src/download/range_downloader.h src/download/range_transfer_session.cpp src/download/range_transfer_session.h src/repository/repository_resolver.h src/repository/repository_resolver.cpp src/download/download_completion_processor.h src/download/download_completion_processor.cpp src/download/sparse_file.h src/ui/mainwindow.cpp src/ui/mainwindow.h src/ui/repository_file_page.h src/ui/repository_file_page.cpp src/download/download_response.h src/download/download_file_writer.h src/download/download_transfer_session.h src/download/download_transfer_session.cpp src/comfyui/comfy_dependency_installer.h src/comfyui/comfy_dependency_installer.cpp src/comfyui/comfy_plugin_utils.h src/comfyui/comfy_plugin_utils.cpp src/comfyui/comfy_plugin_page.h src/comfyui/comfy_plugin_page.cpp src/download/download_job.h src/download/download_task_controller.h src/download/download_task_controller.cpp src/download/download_task_history.h src/download/download_task_history.cpp src/ui/download_task_page.h src/ui/download_task_page.cpp src/ui/download_task_widgets.h src/ui/download_task_widgets.cpp src/common/file_integrity.h src/common/file_io.h resources/aiji.qrc)
target_include_directories(model_link_test PRIVATE src/ui src/download src/repository src/comfyui src/common)
target_link_libraries(model_link_test PRIVATE Qt6::Widgets Qt6::Network Qt6::Test Qt6::Concurrent)
if(WIN32)
    target_link_libraries(model_link_test PRIVATE shell32 ole32)
    add_custom_command(TARGET model_link_test POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}" --no-translations --compiler-runtime
            --dir "$<TARGET_FILE_DIR:model_link_test>" "$<TARGET_FILE:model_link_test>"
        COMMENT "Deploying the matching Qt runtime beside model_link_test")
endif()
add_test(NAME model_link_test COMMAND model_link_test -o "${CMAKE_CURRENT_BINARY_DIR}/model_link_test_ctest.txt,txt")
get_filename_component(_aicraft_qt_install_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
set_tests_properties(model_link_test PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORM_PLUGIN_PATH=${_aicraft_qt_install_prefix}/plugins/platforms")



