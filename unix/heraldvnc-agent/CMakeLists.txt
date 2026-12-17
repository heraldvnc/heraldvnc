if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

# heraldvnc-agent: the local user's side of heraldvnc-x0 and heraldvnc-w0
# (the prompt, and whether the screen is locked). One source for Qt 4.8
# (CentOS 7's KDE 4), Qt 5 and Qt 6; the newest found is used, or set
# HERALD_QT to 4, 5 or 6. Without Qt the agent isn't built and the servers
# report the notifications as down (or use -Agent none).
set(HERALD_QT "" CACHE STRING "Qt major version for heraldvnc-agent: 6, 5 or 4 (default: newest found)")

set(HERALD_QT_FOUND "")
foreach(v 6 5 4)
  if(HERALD_QT_FOUND OR (HERALD_QT AND NOT HERALD_QT STREQUAL v))
    continue()
  endif()
  if(v EQUAL 4)
    find_package(Qt4 4.8 QUIET COMPONENTS QtCore QtGui QtDBus)
    if(QT4_FOUND)
      set(HERALD_QT_FOUND 4)
    endif()
  else()
    find_package(Qt${v} QUIET COMPONENTS Widgets DBus)
    if(Qt${v}_FOUND)
      set(HERALD_QT_FOUND ${v})
    endif()
  endif()
endforeach()

if(NOT HERALD_QT_FOUND)
  message(STATUS "Qt not found: heraldvnc-agent will not be built")
  return()
endif()
message(STATUS "heraldvnc-agent: building with Qt ${HERALD_QT_FOUND}")

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(X11 REQUIRED)
set(AGENT_SOURCES main.cxx Agent.cxx PromptWindow.cxx Banner.cxx
  Layer.cxx Tray.cxx Style.cxx heraldvnc-agent.qrc)

if(HERALD_QT_FOUND EQUAL 4)
  include(${QT_USE_FILE})
  add_executable(heraldvnc-agent ${AGENT_SOURCES})
  target_link_libraries(heraldvnc-agent PRIVATE herald ${QT_LIBRARIES} ${X11_LIBRARIES})
else()
  add_executable(heraldvnc-agent ${AGENT_SOURCES})
  target_link_libraries(heraldvnc-agent PRIVATE herald
    Qt${HERALD_QT_FOUND}::Widgets Qt${HERALD_QT_FOUND}::DBus ${X11_LIBRARIES})
endif()

# On Wayland the banner and the notice are layer-shell surfaces, through
# LayerShellQt (Plasma 6's, so Qt 6 only); without it they are plain
# windows there, placed by the compositor
if(HERALD_QT_FOUND EQUAL 6)
  find_package(LayerShellQt 6 QUIET)
endif()
if(LayerShellQt_FOUND)
  message(STATUS "heraldvnc-agent: with LayerShellQt for Wayland")
  target_compile_definitions(heraldvnc-agent PRIVATE HAVE_LAYERSHELLQT)
  target_link_libraries(heraldvnc-agent PRIVATE LayerShellQt::Interface)
elseif(HERALD_QT_FOUND EQUAL 6)
  message(STATUS
    "heraldvnc-agent: LayerShellQt not found: plain windows on Wayland")
endif()

# Qt 6 needs C++17; the rest of the tree stays as it is
if(HERALD_QT_FOUND EQUAL 6)
  set_target_properties(heraldvnc-agent PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
else()
  set_target_properties(heraldvnc-agent PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON)
endif()

target_include_directories(heraldvnc-agent SYSTEM PRIVATE ${X11_INCLUDE_DIR})

install(TARGETS heraldvnc-agent DESTINATION ${CMAKE_INSTALL_FULL_BINDIR})
