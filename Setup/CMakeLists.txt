if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.23)
    project(ArgusSetup VERSION 1.6.10 LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

add_executable(ArgusSetup Private/Main.cpp)
target_include_directories(ArgusSetup PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(ArgusSetup PRIVATE Advapi32 Shell32 Ole32 Newdev Netapi32)
target_link_options(ArgusSetup PRIVATE "/MANIFESTUAC:level='requireAdministrator' uiAccess='false'")

if(TARGET ArgusAgent AND TARGET ArgusKernelPackage)
    set(ARGUS_BUNDLE_DIR "${CMAKE_BINARY_DIR}/Bundle/$<CONFIG>")
    add_custom_target(ArgusBundleFiles
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${ARGUS_BUNDLE_DIR}/Driver"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:ArgusSetup>" "${ARGUS_BUNDLE_DIR}/ArgusSetup.exe"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:ArgusAgent>" "${ARGUS_BUNDLE_DIR}/ArgusAgent.exe"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/.build/signing/ArgusTest.cer" "${ARGUS_BUNDLE_DIR}/ArgusTest.cer"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_BINARY_DIR}/Kernel/$<CONFIG>/ArgusKernelPackage" "${ARGUS_BUNDLE_DIR}/Driver"
        DEPENDS ArgusSetup ArgusAgent ArgusKernelPackage
        VERBATIM
    )
    add_custom_target(ArgusBundle)
    set_target_properties(ArgusBundle ArgusBundleFiles PROPERTIES FOLDER "Packaging")

    find_program(ARGUS_WIX_EXECUTABLE NAMES wix wix.exe
        HINTS "${PROJECT_SOURCE_DIR}/.build/wix4-tools")
    if(ARGUS_WIX_EXECUTABLE)
        set(ARGUS_MSI_NAME "Argus-${PROJECT_VERSION}-x64.msi")
        set(ARGUS_MSI_PATH "${CMAKE_BINARY_DIR}/Msi/$<CONFIG>/${ARGUS_MSI_NAME}")
        add_custom_target(ArgusMsi ALL
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/Msi/$<CONFIG>"
            COMMAND "${ARGUS_WIX_EXECUTABLE}" build -arch x64
                -d "ArgusVersion=${PROJECT_VERSION}"
                -d "BundleDir=${ARGUS_BUNDLE_DIR}"
                -out "${ARGUS_MSI_PATH}"
                "${CMAKE_CURRENT_SOURCE_DIR}/Wix/Argus.wxs"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${ARGUS_MSI_PATH}" "${ARGUS_BUNDLE_DIR}/${ARGUS_MSI_NAME}"
            DEPENDS ArgusBundleFiles
            VERBATIM
        )
        add_dependencies(ArgusBundle ArgusMsi)
        set_target_properties(ArgusMsi PROPERTIES FOLDER "Packaging")
    else()
        add_dependencies(ArgusBundle ArgusBundleFiles)
        message(WARNING "ArgusBundle will lack the MSI. Install wix.exe and reconfigure to enable ArgusMsi.")
    endif()
endif()
