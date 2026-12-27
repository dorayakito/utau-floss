# SPDX-License-Identifier: GPL-3.0-or-later
# Install rules and packages (cpack). Included from the root CMakeLists.txt, so paths are the root's.

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
# On macOS the app is a bundle (UTAU FLOSS.app); elsewhere it is a plain executable.
if(APPLE)
    set_target_properties(utau-rt PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "UTAU FLOSS"
        MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.dorayakito.utau-floss"
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        # The installed bundle finds the Qt frameworks macdeployqt copies into Contents/Frameworks.
        INSTALL_RPATH "@executable_path/../Frameworks"
    )
    install(TARGETS utau-rt BUNDLE DESTINATION .)
elseif(NOT ANDROID)
    # Android builds are packaged by androiddeployqt, not by install().
    install(TARGETS utau-rt RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
if(MSVC)
    # Ship the Visual C++ runtime next to the .exe, so users need no separate installer.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/LICENSE
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt)
install(FILES ${yaml-cpp_SOURCE_DIR}/LICENSE
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/yaml-cpp)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah/LICENSE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/tainah/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/tainah)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/classic/LICENSE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engines/classic/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/classic)
foreach(lib libpyin libgvps onnxruntime r8brain rtmidi utauv)
    install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/${lib}/LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/${lib})
endforeach()
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/world/LICENSE.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/world)
install(FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wavtool-yawu/COPYING
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/wavtool-yawu/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/wavtool-yawu)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vst3sdk/LICENSE.txt
    DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/utau-rt/vst3sdk)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)

# ---------------------------------------------------------------------------
# Self-contained desktop packages (Windows and macOS): Qt and its plugins are
# copied into the install tree, so users install nothing else. Linux packages
# get their Qt from the distribution (deb, rpm) or bundle it (AppImage, Flatpak).
# ---------------------------------------------------------------------------
if(WIN32 OR APPLE)
    # Leave out what the app never loads, to keep the package small:
    # - Qt's own translations (qt_*.qm): the app has its own table translator (src/ui/app/Translator.cpp);
    # - vc_redist.x64.exe: InstallRequiredSystemLibraries above already ships the runtime DLLs;
    # - the Direct3D shader compilers: the UI is Qt Widgets plus OpenGL, and Windows 10+ has
    #   d3dcompiler_47.dll in System32 anyway.
    # opengl32sw.dll stays: it is the software OpenGL fallback for the piano roll on machines
    # without a GPU driver (virtual machines, remote desktop).
    set(utau_deploy_tool_options "")
    if(WIN32)
        set(utau_deploy_tool_options DEPLOY_TOOL_OPTIONS --no-system-d3d-compiler --no-system-dxc-compiler)
    endif()
    qt_generate_deploy_app_script(
        TARGET utau-rt
        OUTPUT_SCRIPT utau_deploy_script
        NO_UNSUPPORTED_PLATFORM_ERROR
        NO_TRANSLATIONS
        NO_COMPILER_RUNTIME
        ${utau_deploy_tool_options}
    )
    install(SCRIPT ${utau_deploy_script})
    if(APPLE)
        # After Qt is copied in: one processor per file, unused plugins and frameworks out, signed
        # again (packaging/macos/slim-bundle.sh). A universal build keeps both processors.
        list(LENGTH CMAKE_OSX_ARCHITECTURES utau_arch_count)
        if(utau_arch_count EQUAL 1)
            set(utau_bundle_arch ${CMAKE_OSX_ARCHITECTURES})
        elseif(utau_arch_count EQUAL 0)
            set(utau_bundle_arch ${CMAKE_HOST_SYSTEM_PROCESSOR})
        else()
            set(utau_bundle_arch universal)
        endif()
        install(CODE "execute_process(COMMAND \"${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/slim-bundle.sh\"
                          \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/utau-rt.app\" \"${utau_bundle_arch}\"
                          COMMAND_ERROR_IS_FATAL ANY)")
    endif()
endif()
if(WIN32)
    # zlib and iconv are DLLs from vcpkg; the installer must carry them.
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        file(GLOB utau_vcpkg_dlls
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/libz*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/zlib*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/iconv*.dll"
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin/libiconv*.dll")
    endif()
    if(utau_vcpkg_dlls)
        install(FILES ${utau_vcpkg_dlls} DESTINATION ${CMAKE_INSTALL_BINDIR})
    else()
        message(WARNING "zlib/iconv DLLs not found: the Windows package would miss them. Build with vcpkg.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Packaging (cpack). The generators depend on the platform.
# ---------------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "utau-floss")
set(CPACK_PACKAGE_VENDOR "UTAU FLOSS")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Free and open source UTAU-style vocal synthesizer")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/dorayakito/utau-floss")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_FILE_NAME "utau-floss-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "UTAU FLOSS")

if(WIN32)
    set(CPACK_GENERATOR "NSIS64")
    set(CPACK_NSIS_PACKAGE_NAME "UTAU FLOSS")
    set(CPACK_NSIS_DISPLAY_NAME "UTAU FLOSS")
    set(CPACK_NSIS_INSTALLED_ICON_NAME "bin\\\\utau-rt.exe")
    # The Start menu shortcut is made by CPack: the exe name plus the folder it lives in (bin).
    set(CPACK_PACKAGE_EXECUTABLES "utau-rt" "UTAU FLOSS")
    set(CPACK_NSIS_EXECUTABLES_DIRECTORY "bin")
    # Look: the app icon on the installer and uninstaller, and dark side and header images.
    set(CPACK_NSIS_MUI_ICON "${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.ico")
    set(CPACK_NSIS_MUI_UNIICON "${CMAKE_CURRENT_SOURCE_DIR}/data/utau-rt.ico")
    set(CPACK_NSIS_BRANDING_TEXT "UTAU FLOSS")
    # The installer's own version block (Explorer > Properties > Details). SmartScreen and code
    # signing (SignPath, packaging/windows/signpath-artifact-configuration.xml) read ProductName and
    # ProductVersion from it. NSIS takes single-quoted strings: double quotes would need escaping
    # through CPackConfig.cmake (likely what broke the earlier bitmap defines, which escaped them).
    set(CPACK_NSIS_DEFINES "VIProductVersion ${PROJECT_VERSION}.0
VIFileVersion ${PROJECT_VERSION}.0
VIAddVersionKey /LANG=1033 ProductName 'UTAU FLOSS'
VIAddVersionKey /LANG=1033 ProductVersion '${UTAU_VERSION_STRING}'
VIAddVersionKey /LANG=1033 FileVersion '${UTAU_VERSION_STRING}'
VIAddVersionKey /LANG=1033 FileDescription 'UTAU FLOSS Setup'
VIAddVersionKey /LANG=1033 CompanyName 'UTAU FLOSS'
VIAddVersionKey /LANG=1033 LegalCopyright 'UTAU FLOSS contributors, GPL-3.0-or-later'")
    # The header and sidebar bitmaps (packaging/windows/*.bmp) are not used yet: their NSIS defines
    # broke the installer build ("Problem running NSIS command"). Re-enable them once the build passes.
elseif(APPLE)
    set(CPACK_GENERATOR "DragNDrop")
    set(CPACK_DMG_VOLUME_NAME "UTAU FLOSS")
    # LZMA (macOS 10.15+; the app needs 14): a smaller download than zlib, same contents.
    set(CPACK_DMG_FORMAT "ULMO")
else()
    set(CPACK_GENERATOR "DEB;RPM;TGZ")
    set(CPACK_PACKAGE_CONTACT "UTAU FLOSS <https://github.com/dorayakito/utau-floss>")
    set(CPACK_DEBIAN_PACKAGE_SECTION "sound")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    # The xcb/wayland platform plugins are loaded at run time, so shlibdeps does not see them.
    set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
    set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
    set(CPACK_RPM_PACKAGE_AUTOREQ ON)
endif()

include(CPack)
