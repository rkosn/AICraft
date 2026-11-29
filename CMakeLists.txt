cmake_minimum_required(VERSION 3.21)
project(AICraft VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network Test Concurrent)
qt_add_executable(AICraft WIN32 src/main.cpp src/mainwindow.cpp src/mainwindow.h src/repository_resolver.h src/repository_resolver.cpp src/download_completion_processor.h src/download_completion_processor.cpp src/download_response.h src/download_file_writer.h src/download_transfer_session.h src/download_transfer_session.cpp src/comfy_dependency_installer.h src/comfy_dependency_installer.cpp src/comfy_plugin_utils.h src/comfy_plugin_utils.cpp src/comfy_plugin_page.h src/comfy_plugin_page.cpp src/download_job.h src/download_task_controller.h src/download_task_controller.cpp src/download_task_history.h src/download_task_history.cpp src/download_task_page.h src/download_task_page.cpp src/download_task_widgets.h src/download_task_widgets.cpp src/range_downloader.h src/range_downloader.cpp src/range_transfer_session.h src/range_transfer_session.cpp src/sparse_file.h src/model_link.h src/model_link.cpp src/hf_tree.h src/hf_tree.cpp src/modelscope_tree.h src/modelscope_tree.cpp src/civitai.h src/civitai.cpp src/network_error.h src/file_integrity.h src/file_io.h resources/aiji.qrc)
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
qt_add_executable(model_link_test tests/model_link_test.cpp tests/model_link_test_support.h tests/model_link_test_downloads.cpp tests/model_link_test_parsing.cpp tests/model_link_test_ui.cpp tests/model_link_test_plugins.cpp src/model_link.cpp src/model_link.h src/hf_tree.h src/hf_tree.cpp src/modelscope_tree.h src/modelscope_tree.cpp src/civitai.h src/civitai.cpp src/network_error.h src/range_downloader.cpp src/range_downloader.h src/range_transfer_session.cpp src/range_transfer_session.h src/repository_resolver.h src/repository_resolver.cpp src/download_completion_processor.h src/download_completion_processor.cpp src/sparse_file.h src/mainwindow.cpp src/mainwindow.h src/download_response.h src/download_file_writer.h src/download_transfer_session.h src/download_transfer_session.cpp src/comfy_dependency_installer.h src/comfy_dependency_installer.cpp src/comfy_plugin_utils.h src/comfy_plugin_utils.cpp src/comfy_plugin_page.h src/comfy_plugin_page.cpp src/download_job.h src/download_task_controller.h src/download_task_controller.cpp src/download_task_history.h src/download_task_history.cpp src/download_task_page.h src/download_task_page.cpp src/download_task_widgets.h src/download_task_widgets.cpp src/file_integrity.h src/file_io.h resources/aiji.qrc)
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



