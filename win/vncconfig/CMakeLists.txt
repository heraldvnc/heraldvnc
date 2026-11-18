if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

add_executable(vncconfig WIN32
  ../winvnc/Policy.cxx
  Legacy.cxx
  PasswordDialog.cxx
  ProfileDialog.cxx
  vncconfig.cxx
  vncconfig.rc)

target_include_directories(vncconfig PUBLIC ${CMAKE_BINARY_DIR}/win)
target_link_libraries(vncconfig PRIVATE hvsetup herald rfb_win32 rfbserver rfb network rdr)
target_link_libraries(vncconfig PRIVATE ws2_32)
set_target_properties(vncconfig PROPERTIES OUTPUT_NAME heraldvnc-config)

install(TARGETS vncconfig
  RUNTIME DESTINATION ${CMAKE_INSTALL_FULL_BINDIR}
)
