if(NOT BENGINE_STREAMLINE)
    return()
endif()

set(sl_version 2.14.16)
set(sl_archive "${PROJECT_SOURCE_DIR}/out/downloads/streamline-sdk-v${sl_version}.zip")
set(sl_root "${PROJECT_BINARY_DIR}/_deps/streamline-${sl_version}")
file(DOWNLOAD "https://github.com/NVIDIA-RTX/Streamline/releases/download/v${sl_version}/streamline-sdk-v${sl_version}.zip"
    "${sl_archive}" EXPECTED_HASH SHA256=32041e51db0cab709a271b72a352281b690c2abbd669a827809401a5dd23956b
    TLS_VERIFY ON TIMEOUT 600)
if(NOT EXISTS "${sl_root}/.complete")
    file(ARCHIVE_EXTRACT INPUT "${sl_archive}" DESTINATION "${sl_root}"
         PATTERNS "include/*" "bin/x64/*" "license.txt" "3rd-party-licenses.md")
    file(TOUCH "${sl_root}/.complete")
endif()
target_include_directories(bEngine SYSTEM PRIVATE "${sl_root}/include")
target_compile_definitions(bEngine PRIVATE BE_STREAMLINE=1 PUBLIC BE_HAS_STREAMLINE_RUNTIME=1)
target_sources(bEngine PRIVATE RHI/Presentation/Windows/DxPresenter.cpp)
include("${PROJECT_SOURCE_DIR}/cmake/FidelityFX.cmake")
target_link_libraries(bEngine PRIVATE wintrust crypt32 version d3d12 dxgi dxguid)
# Explicit allowlist: no developer tools, debug plug-ins or global DLL search path.
foreach(lib IN ITEMS sl.interposer sl.common sl.dlss sl.dlss_g sl.dlss_d sl.reflex sl.pcl
                     nvngx_dlss nvngx_dlssg nvngx_dlssd NvLowLatencyVk)
    set(path "${sl_root}/bin/x64/${lib}.dll")
    configure_file("${path}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/Streamline/${lib}.dll" COPYONLY)
    install(FILES "${path}" DESTINATION Streamline)
endforeach()
install(FILES "${sl_root}/license.txt" "${sl_root}/3rd-party-licenses.md"
    "${sl_root}/bin/x64/nvngx_dlss.license.txt" "${sl_root}/bin/x64/reflex.license.txt"
    DESTINATION Licenses/Streamline)
