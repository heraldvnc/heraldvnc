if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

add_executable(winvnc4 WIN32
  AccessController.cxx
  Agent.cxx
  AgentPipe.cxx
  AgentProtocol.cxx
  AgentSecurity.cxx
  ControlPanel.cxx
  InstallCheck.cxx
  ManagedListener.cxx
  Notification.cxx
  Notifier.cxx
  UiHelpers.cxx
  Policy.cxx
  PromptWindow.cxx
  SettingsKey.cxx
  STrayIcon.cxx
  TrayVisibility.cxx
  VNCServerService.cxx
  VNCServerWin32.cxx
  winvnc.cxx
  winvnc.rc)

target_include_directories(winvnc4 PUBLIC ${CMAKE_BINARY_DIR}/win)
target_include_directories(winvnc4 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(winvnc4 PRIVATE rfbserver rfb rfb_win32 network rdr)
target_link_libraries(winvnc4 PRIVATE ws2_32 shell32 ole32 bcrypt dwmapi netapi32)
set_target_properties(winvnc4 PROPERTIES OUTPUT_NAME heraldvnc-server)

install(TARGETS winvnc4
  RUNTIME DESTINATION ${CMAKE_INSTALL_FULL_BINDIR}
)
