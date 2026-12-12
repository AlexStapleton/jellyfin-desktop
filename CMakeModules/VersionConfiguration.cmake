# Get the current date.
string(TIMESTAMP CURRENT_DATE "%Y-%m-%d")

option(UPGRADE_DEBUG "" OFF)

# Read version from VERSION file
file(READ "${CMAKE_SOURCE_DIR}/VERSION" VERSION_STRING)
# Configure again when VERSION changes, so an existing build directory does not
# keep reporting the old version.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/VERSION")
string(STRIP "${VERSION_STRING}" VERSION_STRING)

# Optional suffix for builds that must be told apart from upstream ones with the
# same VERSION, e.g. the fork's release workflow passes -fork.3 for tag
# v2.1.0-pre2-fork.3. It reaches the app's reported version, the installer's
# AppVersion and the package file names. Ordinary builds leave it empty.
set(VERSION_SUFFIX "" CACHE STRING "Appended to the version from the VERSION file, e.g. -fork.3")
if(VERSION_SUFFIX)
  if(NOT VERSION_SUFFIX MATCHES "^[-.][0-9A-Za-z._-]+$")
    message(FATAL_ERROR "VERSION_SUFFIX must start with - or . and use only letters, digits, dot, dash or underscore: '${VERSION_SUFFIX}'")
  endif()
  string(APPEND VERSION_STRING "${VERSION_SUFFIX}")
endif()
message(STATUS "Version: ${VERSION_STRING}")

# Extract major.minor.patch for places that need it
string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" VERSION_BASE "${VERSION_STRING}")
if(NOT VERSION_BASE)
  set(VERSION_BASE "0.0.0")
endif()

set(VERSION_STRING_SHORT "${VERSION_BASE}")
set(CANONICAL_VERSION_STRING "${VERSION_BASE}")

configure_file(src/core/Version.cpp.in src/core/Version.cpp)
