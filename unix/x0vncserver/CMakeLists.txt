if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

add_executable(x0vncserver
  Geometry.cxx
  Image.cxx
  PollingManager.cxx
  PollingScheduler.cxx
  TimeMillis.cxx
  qnum_to_xorgevdev.c
  qnum_to_xorgkbd.c
  x0vncserver.cxx
  XPixelBuffer.cxx
  XDesktop.cxx
  RandrGlue.c
  XSelection.cxx
  ../vncconfig/QueryConnectDialog.cxx
)

# HeraldVNC's name for it (D103), so it installs next to TigerVNC's own
# x0vncserver; the target and the sources keep upstream's names
set_target_properties(x0vncserver PROPERTIES OUTPUT_NAME heraldvnc-x0)

target_include_directories(x0vncserver SYSTEM PUBLIC ${X11_INCLUDE_DIR})
target_link_libraries(x0vncserver PRIVATE tx rfbserver rfb network rdr unixcommon core heraldaccess heraldsettings herald)

# systemd support (socket activation)
if (SYSTEMD_FOUND)
  target_include_directories(x0vncserver SYSTEM PRIVATE ${SYSTEMD_INCLUDE_DIRS})
  target_link_libraries(x0vncserver PRIVATE ${SYSTEMD_LIBRARIES})
endif()

if(X11_XTest_LIB)
  target_link_libraries(x0vncserver PRIVATE ${X11_XTest_LIB})
else()
  message(WARNING "No XTest extension.  x0vncserver will be view-only.")
endif()

if(X11_Xdamage_LIB)
  target_link_libraries(x0vncserver PRIVATE ${X11_Xdamage_LIB})
else()
  message(WARNING "No DAMAGE extension.  x0vncserver will have to use the slower polling method.")
endif()

if(X11_Xfixes_LIB)
  target_link_libraries(x0vncserver PRIVATE ${X11_Xfixes_LIB})
else()
  message(WARNING "No XFIXES extension.  x0vncserver will not be able to show cursors.")
endif()

if(X11_Xrandr_LIB)
  target_link_libraries(x0vncserver PRIVATE ${X11_Xrandr_LIB})
else()
  message(WARNING "No Xrandr extension.  x0vncserver will not be able to resize session.")
endif()

target_link_libraries(x0vncserver PRIVATE ${X11_LIBRARIES})

install(TARGETS x0vncserver DESTINATION ${CMAKE_INSTALL_FULL_BINDIR})
install(FILES x0vncserver.man DESTINATION ${CMAKE_INSTALL_FULL_MANDIR}/man1 RENAME heraldvnc-x0.1)

# Started with the graphical session (D84)
if(HERALDVNC_XDG_AUTOSTART)
  configure_file(heraldvnc.autostart.in heraldvnc.desktop @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/heraldvnc.desktop
          DESTINATION ${CMAKE_INSTALL_FULL_SYSCONFDIR}/xdg/autostart)
elseif(INSTALL_SYSTEMD_UNITS)
  configure_file(heraldvnc-x0.service.in heraldvnc-x0.service @ONLY)
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/heraldvnc-x0.service
          DESTINATION ${CMAKE_INSTALL_FULL_USERUNITDIR})
endif()
