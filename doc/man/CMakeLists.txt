###
# Generate manpages
###

set(MANPAGES st-info st-flash st-util st-trace st-server)

# Generate the manpages with pandoc (STLINK_GENERATE_MANPAGES) into this directory of the build tree;
# no copy is exported elsewhere (NO_EXPORT_PRODUCT)
if (${STLINK_GENERATE_MANPAGES})
    include(pandocology)
    foreach (manpage ${MANPAGES})
        add_document(
            ${manpage}.1
            SOURCES ${manpage}.md
            PANDOC_DIRECTIVES -s -t man
            NO_EXPORT_PRODUCT
            )
    endforeach ()
else ()
    message(STATUS "Manpage generation disabled")
endif()

# Install the generated manpages, otherwise the ones of this folder
foreach (manpage ${MANPAGES})
    if (STLINK_GENERATE_MANPAGES AND PANDOC_EXECUTABLE)
        set(f "${CMAKE_CURRENT_BINARY_DIR}/${manpage}.1")
    elseif (EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${manpage}.1)
        set(f "${CMAKE_CURRENT_SOURCE_DIR}/${manpage}.1")
    else ()
        message(AUTHOR_WARNING "Manpage ${manpage} not generated")
    endif()

    if (f AND NOT WIN32)
        install(FILES ${f} DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
        unset(f)
    endif()
endforeach ()
