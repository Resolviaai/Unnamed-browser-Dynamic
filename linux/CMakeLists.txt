cmake_minimum_required(VERSION 3.20)
project(dynamic_browser VERSION 1.0.32 LANGUAGES CXX)
include(GNUInstallDirs)

option(BUILD_TESTING "Build isolated policy and GTK smoke tests" OFF)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GTK REQUIRED IMPORTED_TARGET gtk4>=4.8)
pkg_check_modules(WEBKIT REQUIRED IMPORTED_TARGET webkitgtk-6.0>=2.40)

function(browser_target target source)
    add_executable(${target} ${source})
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/..")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -fstack-protector-strong)
        target_link_options(${target} PRIVATE -Wl,-z,relro,-z,now,-z,noexecstack)
    endif()
endfunction()

browser_target(dynamic-browser main.cpp)
target_link_libraries(dynamic-browser PRIVATE PkgConfig::GTK PkgConfig::WEBKIT)
install(TARGETS dynamic-browser RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES org.dynamicbrowser.Browser.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES ../windows/resources/search-logo.png
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/1024x1024/apps"
    RENAME dynamic-browser.png)

if(BUILD_TESTING)
    enable_testing()
    browser_target(policy-test tests/policy_test.cpp)
    add_test(NAME navigation-policy COMMAND policy-test)

    # No self-test entry point in the installed binary.
    browser_target(browser-smoke main.cpp)
    target_compile_definitions(browser-smoke PRIVATE DYNAMIC_BROWSER_SELF_TEST=1)
    target_link_libraries(browser-smoke PRIVATE PkgConfig::GTK PkgConfig::WEBKIT)
    find_package(Python3 3.8 REQUIRED COMPONENTS Interpreter)
    find_program(XVFB_RUN xvfb-run REQUIRED)
    find_program(XVFB_SERVER Xvfb REQUIRED)
    find_program(DBUS_RUN dbus-run-session REQUIRED)
    find_program(XAUTH xauth REQUIRED)
    add_test(NAME isolated-browser
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/isolated.py"
        "${DBUS_RUN}" "${XVFB_RUN}" "$<TARGET_FILE:browser-smoke>")
    set_tests_properties(isolated-browser PROPERTIES TIMEOUT 70)
endif()

# Package the production executable only. The OS supplies GTK and WebKit.
install(FILES ../LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/sappion" RENAME copyright)
install(FILES README.md ../THIRD_PARTY_NOTICES.md DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/sappion")
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGE_NAME "sappion")
set(CPACK_PACKAGE_CONTACT "SAPPION maintainers <Resolviaai@users.noreply.github.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Resolviaai/Unnamed-browser-Dynamic")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Experimental GTK4 browser with ephemeral WebKit sessions")
set(CPACK_DEBIAN_PACKAGE_SECTION "web")
set(CPACK_DEBIAN_PACKAGE_VERSION "${PROJECT_VERSION}~linux1")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libwebkitgtk-6.0-4 (>= 2.40), bubblewrap, xdg-dbus-proxy")
set(CPACK_DEBIAN_FILE_NAME "sappion-${PROJECT_VERSION}-linux.1-${CMAKE_SYSTEM_PROCESSOR}.deb")
set(CPACK_PACKAGE_CHECKSUM SHA256)
include(CPack)
