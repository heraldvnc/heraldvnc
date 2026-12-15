if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

# What the installer and the settings tool use to set HeraldVNC up (D74):
# applying a plan to the registry, and the -apply, -export and -hash commands
add_library(hvsetup STATIC
  ApplyPlan.cxx
  ../winvnc/InstallCheck.cxx
  SetupCli.cxx
  WinSetup.cxx)
target_include_directories(hvsetup PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
                           ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_include_directories(hvsetup SYSTEM PRIVATE ${NETTLE_INCLUDE_DIRS})
target_link_libraries(hvsetup PUBLIC herald rfbserver rfb rdr core
                      ws2_32 iphlpapi advapi32 shell32 ole32)

# The same commands as a console program, for IT and scripts
add_executable(heraldvnc-setup heraldvnc-setup.cxx heraldvnc-setup.rc)
target_link_libraries(heraldvnc-setup PRIVATE hvsetup)
# Version information (heraldvnc-setup.rc includes resdefs.h)
target_include_directories(heraldvnc-setup PRIVATE ${CMAKE_BINARY_DIR}/win)
