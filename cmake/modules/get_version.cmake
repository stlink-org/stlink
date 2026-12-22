# get_version.cmake
# Determine the project version: from Git in a checkout with tags (tag, commits since the tag,
# local changes), otherwise from the .version file (source package, clone without tags)

set(STLINK_VERSION_REGEX
    "^(0|[1-9][0-9]*)[.](0|[1-9][0-9]*)[.](0|[1-9][0-9]*)(-[.0-9A-Za-z-]+)?([+][.0-9A-Za-z-]+)?$")

find_package(Git)
if (GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND             "${GIT_EXECUTABLE}" describe --tags
        WORKING_DIRECTORY   "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE     PROJECT_VERSION
        ERROR_VARIABLE      GIT_DESCRIBE_ERROR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_STRIP_TRAILING_WHITESPACE
        )
    # If the sources have been changed locally, add -dirty to the version.
    execute_process(
        COMMAND             "${GIT_EXECUTABLE}" diff --quiet
        WORKING_DIRECTORY   "${PROJECT_SOURCE_DIR}"
        RESULT_VARIABLE     GIT_DIFF_RESULT
        )
    if (GIT_DIFF_RESULT EQUAL 1)
        string(APPEND PROJECT_VERSION "-dirty")
    endif()
    string(REGEX REPLACE "^v" "" PROJECT_VERSION "${PROJECT_VERSION}") # the tags are named v1.2.3
endif()

if (NOT PROJECT_VERSION MATCHES "${STLINK_VERSION_REGEX}" AND EXISTS "${PROJECT_SOURCE_DIR}/.version")
    message(STATUS "No version from Git, reading \"${PROJECT_SOURCE_DIR}/.version\" ${GIT_DESCRIBE_ERROR}")
    file(STRINGS "${PROJECT_SOURCE_DIR}/.version" PROJECT_VERSION)
endif()

if (NOT PROJECT_VERSION MATCHES "${STLINK_VERSION_REGEX}")
    message(FATAL_ERROR "Unable to determine project version")
endif()
set(PROJECT_VERSION_MAJOR ${CMAKE_MATCH_1})
set(PROJECT_VERSION_MINOR ${CMAKE_MATCH_2})
set(PROJECT_VERSION_PATCH ${CMAKE_MATCH_3})
message(STATUS "stlink version: ${PROJECT_VERSION}")

if (NOT EXISTS "${PROJECT_SOURCE_DIR}/.version") # the version is from Git: create the file from it
    file(WRITE "${PROJECT_SOURCE_DIR}/.version"
         "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}")
endif()
