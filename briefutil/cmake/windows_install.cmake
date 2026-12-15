set(packaging_dir "${PROJECT_SOURCE_DIR}/packaging/windows")
set(notices_dir "${packaging_dir}/licenses")
configure_file("${notices_dir}/runtime.txt.in" runtime.txt @ONLY)
install(FILES
    "${PROJECT_BINARY_DIR}/runtime.txt"
    "${notices_dir}/third-party.txt"
    "${notices_dir}/GPL-3.0.txt"
    "${notices_dir}/LGPL-3.0.txt"
    DESTINATION licenses
)

if(QT6_IS_SHARED_LIBS_BUILD)
    configure_file(cmake/deploy_windows.cmake.in deploy_windows.cmake @ONLY)
    install(SCRIPT "${PROJECT_BINARY_DIR}/deploy_windows.cmake")
    install(FILES "${packaging_dir}/qt.conf" DESTINATION bin)
endif()

if(MSVC)
    # Per-user installations need the redistributable DLLs beside both
    # executables. windeployqt would stage a separate machine-wide installer.
    if(DEFINED ENV{VCToolsRedistDir} AND MSVC_CXX_ARCHITECTURE_ID STREQUAL "x64")
        file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" redist)
        install(DIRECTORY "${redist}/x64/Microsoft.VC${MSVC_TOOLSET_VERSION}.CRT/"
            DESTINATION bin FILES_MATCHING
            PATTERN "msvcp*.dll" PATTERN "vcruntime*.dll" PATTERN "concrt*.dll")
    else()
        include(InstallRequiredSystemLibraries)
    endif()
endif()

if(MSVC AND MSVC_CXX_ARCHITECTURE_ID STREQUAL "x64")
    configure_file(cmake/package_windows.cmake.in package_windows.cmake @ONLY)
endif()
