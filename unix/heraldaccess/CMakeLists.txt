if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

# The access modes and the agent channel, shared by the X11 and Wayland
# servers

add_library(heraldaccess STATIC
  HeraldAccess.cxx)

target_include_directories(heraldaccess PUBLIC ${CMAKE_SOURCE_DIR}/unix/heraldaccess)
target_link_libraries(heraldaccess PUBLIC herald rfb core)
