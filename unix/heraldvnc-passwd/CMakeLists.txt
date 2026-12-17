if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

# The HeraldVNC password's hash (HV-SEC-9) for the Linux servers; it
# replaces vncpasswd, whose file holds the reversible 8-character password
add_executable(heraldvnc-passwd heraldvnc-passwd.cxx)
target_link_libraries(heraldvnc-passwd PRIVATE rfbserver rfb core)

install(TARGETS heraldvnc-passwd DESTINATION ${CMAKE_INSTALL_FULL_BINDIR})
install(FILES heraldvnc-passwd.man
        DESTINATION ${CMAKE_INSTALL_FULL_MANDIR}/man1 RENAME heraldvnc-passwd.1)
