# cpack_config.cmake
# Configure and generate packages for distribution

###
# Configure package
###

set(CPACK_PACKAGE_NAME ${PROJECT_NAME})
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION "Open source STM32 MCU programming toolset")
set(CPACK_PACKAGE_VENDOR "stlink-org")
set(CMAKE_PROJECT_HOMEPAGE_URL "https://github.com/stlink-org/stlink")

set(CPACK_SET_DESTDIR "ON")
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/dist)
set(CPACK_OUTPUT_FILE_PREFIX "${CMAKE_BINARY_DIR}/dist")

if (WIN32 AND (NOT EXISTS "/etc/debian_version"))                           # Windows
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-win32")
    set(CPACK_INSTALL_PREFIX "")

elseif (WIN32)                                                              # Windows cross-build on Debian/Ubuntu
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_PACKAGE_FILE_NAME "${PROJECT_NAME}-${PROJECT_VERSION}-${TOOLCHAIN_PREFIX}")
    set(CPACK_INSTALL_PREFIX "")

elseif (EXISTS "/etc/debian_version" AND (NOT EXISTS WIN32))                # Package-build on Debian/Ubuntu
    message(STATUS "Debian-based Linux OS detected")

    set(CPACK_GENERATOR "DEB;RPM") # RPM requires package `rpm`

    # A pre-release (v1.2.3-rc1) has to sort before its release: only a version part after '~' does
    # so in both formats, with '-' or '_' the release would be a downgrade. Not for the versions of
    # development builds (1.2.3-45-gabcdef0, 1.2.3-dirty), which are newer than the release.
    string(REGEX REPLACE "^([0-9.]+)-(alpha|beta|rc)" "\\1~\\2" PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_DEBIAN_PACKAGE_VERSION ${PACKAGE_VERSION})
    set(CPACK_RPM_PACKAGE_VERSION ${PACKAGE_VERSION})

    ###
    # Package changelogs
    ###

    # Derived from CHANGELOG.md: one entry for each release with a date (YYYY-MM-DD), back to
    # v1.6.1 as the first one packaged with CPack. DEB and RPM need the date in different formats.
    set(PACKAGE_MAINTAINER "Nightwalker-87 <stlink-org>")
    set(PACKAGE_CHANGELOG_DEB "")
    set(PACKAGE_CHANGELOG_RPM "")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/CHANGELOG.md")
    file(STRINGS "${CMAKE_SOURCE_DIR}/CHANGELOG.md" CHANGELOG_LINES REGEX "^(# v|Release date: )[0-9]")

    foreach (CHANGELOG_LINE IN LISTS CHANGELOG_LINES)
        if (CHANGELOG_LINE MATCHES "^# v([0-9.]+)")
            set(RELEASE ${CMAKE_MATCH_1})
        elseif (CHANGELOG_LINE MATCHES "([0-9]+-[0-9]+-[0-9]+)" AND RELEASE VERSION_GREATER_EQUAL 1.6.1)
            execute_process(
                COMMAND ${CMAKE_COMMAND} -E env LC_ALL=C
                        date -u -d ${CMAKE_MATCH_1} "+%a, %d %b %Y %T %z;%a %b %d %Y"
                OUTPUT_VARIABLE RELEASE_DATES
                OUTPUT_STRIP_TRAILING_WHITESPACE
                COMMAND_ERROR_IS_FATAL ANY
                )
            list(GET RELEASE_DATES 0 RELEASE_DATE_DEB)
            list(GET RELEASE_DATES 1 RELEASE_DATE_RPM)
            string(APPEND PACKAGE_CHANGELOG_DEB
                "stlink (${RELEASE}) unstable; urgency=medium\n\n  * Release v${RELEASE}\n\n"
                " -- ${PACKAGE_MAINTAINER}  ${RELEASE_DATE_DEB}\n\n")
            string(APPEND PACKAGE_CHANGELOG_RPM
                "* ${RELEASE_DATE_RPM} ${PACKAGE_MAINTAINER} - ${RELEASE}\n- Release v${RELEASE}\n\n")
        endif()
    endforeach()

    file(WRITE "${CMAKE_BINARY_DIR}/packaging/deb/changelog" "${PACKAGE_CHANGELOG_DEB}")
    file(WRITE "${CMAKE_BINARY_DIR}/packaging/rpm/changelog" "${PACKAGE_CHANGELOG_RPM}")

    ###
    # Debian (DEB)
    ###

    # CPACK_DEB_PACKAGE_NAME             --> Default: CPACK_PACKAGE_NAME

    ## DEB package file name
    # CPack DEB generator generates package file name in deb format:
    # <PackageName>_<VersionNumber>-<DebianRevisionNumber>_<DebianArchitecture>.deb
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)

    # CPACK_DEBIAN_PACKAGE_VERSION       --> see PACKAGE_VERSION above

    ## Set debian_revision number
    # Convention: Restart the debian_revision at 1 each time the upstream_version is increased.
    set(CPACK_DEBIAN_PACKAGE_RELEASE "1")

    # CPACK_DEBIAN_PACKAGE_ARCHITECTURE  --> Default: Output of dpkg --print-architecture
    # Run-time dependencies: the packages of the shared libraries the binaries are linked to (dpkg-shlibdeps)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${PACKAGE_MAINTAINER}")
    # CPACK_DEBIAN_PACKAGE_DESCRIPTION   --> Default: CPACK_DEBIAN_PACKAGE_DESCRIPTION (as it is set)
    # CPACK_DEBIAN_PACKAGE_SECTION       --> Default: “devel”
    # CPACK_DEBIAN_ARCHIVE_TYPE          --> Default: “gnutar”
    # CPACK_DEBIAN_COMPRESSION_TYPE      --> Default: “gzip”
    # CPACK_DEBIAN_PACKAGE_PRIORITY      --> Default: “optional”
    # CPACK_DEBIAN_PACKAGE_HOMEPAGE      --> Default: CMAKE_PROJECT_HOMEPAGE_URL

    ## Additional package files in Debian-specific format:
    # * changelog (package changelog, see above)
    # * copyright (license file)
    # * rules
    set(CPACK_DEBIAN_PACKAGE_CONTROL_EXTRA
        "${CMAKE_BINARY_DIR}/packaging/deb/changelog"
        "${CMAKE_SOURCE_DIR}/cmake/packaging/deb/copyright"
        "${CMAKE_SOURCE_DIR}/cmake/packaging/deb/rules"
        )

    ###
    # Slackware & Redhat (RPM)
    ###

    set(CPACK_SET_DESTDIR "OFF") # Required for relocatable package

    # CPACK_RPM_PACKAGE_SUMMARY          --> Default: CPACK_PACKAGE_DESCRIPTION_SUMMARY
    # CPACK_RPM_PACKAGE_NAME             --> Default: CPACK_PACKAGE_NAME

    ## RPM package file name
    # Allow rpmbuild to generate package file name
    set(CPACK_RPM_FILE_NAME RPM-DEFAULT)

    # CPACK_RPM_PACKAGE_VERSION          --> see PACKAGE_VERSION above
    # CPACK_RPM_PACKAGE_ARCHITECTURE     --> Default: Native architecture output by uname -m

    ## Set rpm revision number
    # Convention: Restart the debian_revision at 1 each time the upstream_version is increased.
    set(CPACK_RPM_PACKAGE_RELEASE "1")

    set(CPACK_RPM_PACKAGE_LICENSE "BSD-3")
    # CPACK_RPM_PACKAGE_GROUP            --> Default: “unknown” (RPM Groups are deprecated on Fedora)
    # CPACK_RPM_PACKAGE_VENDOR           --> Default: CPACK_PACKAGE_VENDOR (as it is set)
    # CPACK_RPM_PACKAGE_URL              --> Default: CMAKE_PROJECT_HOMEPAGE_URL
    set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")

    ## Add package changelog in rpm-specific format (see above)
    set(CPACK_RPM_CHANGELOG_FILE "${CMAKE_BINARY_DIR}/packaging/rpm/changelog")

    ## Exclude system directories from the package file list
    # The udev rules are installed to /lib/udev/rules.d. Without this exclusion CPack lists
    # the parent directories as owned by this package. Where the distribution ships /lib as
    # a symlink to usr/lib (e.g. AlmaLinux), the installation then fails with a file conflict.
    set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        "/lib"
        "/lib/udev"
        "/lib/udev/rules.d"
        )

else ()
    # No package configuration on other platforms ...
endif()


###
# Build packages
###

include(CPack)
