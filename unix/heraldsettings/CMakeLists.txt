# The Linux servers' settings files (HeraldSettings.h)
add_library(heraldsettings STATIC HeraldSettings.cxx)
target_include_directories(heraldsettings PUBLIC ${CMAKE_SOURCE_DIR}/unix/heraldsettings)
target_compile_definitions(heraldsettings PRIVATE
  HERALD_SYSCONFDIR="${CMAKE_INSTALL_FULL_SYSCONFDIR}")
target_link_libraries(heraldsettings PUBLIC core)

# The administrator's settings file, all comments (nothing enforced)
install(FILES server.conf DESTINATION ${CMAKE_INSTALL_FULL_SYSCONFDIR}/heraldvnc
        RENAME server)

# The PAM service (D115): Red Hat-style (el7, el9, Arch) or Debian-style
if(HAVE_PAM)
  if(EXISTS /etc/pam.d/common-auth)
    set(_herald_pam debian)
  else()
    set(_herald_pam redhat)
  endif()
  set(HERALDVNC_PAM_STYLE "${_herald_pam}" CACHE STRING "PAM file for heraldvnc: redhat, debian or none")
  if(NOT HERALDVNC_PAM_STYLE STREQUAL "none")
    install(FILES heraldvnc.pam.${HERALDVNC_PAM_STYLE}
            DESTINATION ${CMAKE_INSTALL_FULL_SYSCONFDIR}/pam.d RENAME heraldvnc)
  endif()
endif()
