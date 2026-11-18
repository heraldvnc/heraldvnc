if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

# HeraldVNC's platform-neutral pieces: the access modes, the notification
# text and the server-agent messages, shared by the Windows and Linux
# servers and their agents
add_library(herald STATIC
  AccessController.cxx
  AgentProtocol.cxx
  Notification.cxx
  Setup.cxx)

target_include_directories(herald PUBLIC ${CMAKE_SOURCE_DIR}/common)
