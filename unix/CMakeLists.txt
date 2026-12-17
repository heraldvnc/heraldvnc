if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

add_subdirectory(tx)
add_subdirectory(common)
add_subdirectory(heraldaccess)
add_subdirectory(vncconfig)
add_subdirectory(vncpasswd)
# Only with Nettle: the hash and the logins that use it need it
if(NETTLE_FOUND)
  add_subdirectory(heraldvnc-passwd)
endif()
add_subdirectory(heraldsettings)
add_subdirectory(x0vncserver)
add_subdirectory(heraldvnc-agent)

if(PAM_FOUND)
  add_subdirectory(vncserver)
endif()

if (ENABLE_WAYLAND)
  add_subdirectory(w0vncserver)
endif()
