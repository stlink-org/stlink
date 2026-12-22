###
# Manpages
###

set(MANPAGES st-info st-flash st-util st-trace st-server)

# The manpages of this folder are installed, unless they are generated from the Markdown sources
# with pandoc (STLINK_GENERATE_MANPAGES) into the subdirectory man1 of the build tree
set(MANPAGE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
if (NOT STLINK_GENERATE_MANPAGES)
    message(STATUS "Manpage generation disabled")
else ()
    find_program(PANDOC_EXECUTABLE pandoc)
    mark_as_advanced(PANDOC_EXECUTABLE)
    if (PANDOC_EXECUTABLE)
        # Targets: manpages, st-info.1 etc. for a single one. The files are in a subdirectory, as Ninja
        # does not accept a target of the same name and directory as a file.
        set(MANPAGE_DIR ${CMAKE_CURRENT_BINARY_DIR}/man1)
        file(MAKE_DIRECTORY ${MANPAGE_DIR})
        add_custom_target(manpages)
        foreach (manpage ${MANPAGES})
            add_custom_command(
                OUTPUT ${MANPAGE_DIR}/${manpage}.1
                COMMAND ${PANDOC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/${manpage}.md -s -t man
                        -o ${MANPAGE_DIR}/${manpage}.1
                DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${manpage}.md
                )
            add_custom_target(${manpage}.1 ALL DEPENDS ${MANPAGE_DIR}/${manpage}.1)
            add_dependencies(manpages ${manpage}.1)
        endforeach ()
    else ()
        message(WARNING "Pandoc not found, the manpages are not generated. "
                        "Install Pandoc or set the cache variable PANDOC_EXECUTABLE.")
    endif()
endif()

if (NOT WIN32)
    foreach (manpage ${MANPAGES})
        install(FILES ${MANPAGE_DIR}/${manpage}.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
    endforeach ()
endif()
