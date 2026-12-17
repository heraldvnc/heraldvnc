if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "cmake must be invoked with the top level directory")
endif()

include(GoogleTest)

# Google Test requires a new C++ standard
if(MSVC)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /std:c++17")
else()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=gnu++17")
endif()

enable_testing()

include_directories(${CMAKE_SOURCE_DIR}/vncviewer)

add_executable(configargs configargs.cxx)
target_link_libraries(configargs PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(configargs)

add_executable(conv conv.cxx)
target_link_libraries(conv PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(conv)

add_executable(convertlf convertlf.cxx)
target_link_libraries(convertlf PRIVATE core GTest::gtest_main)
gtest_discover_tests(convertlf)

add_executable(randomstream randomstream.cxx)
target_link_libraries(randomstream PRIVATE rdr core GTest::gtest_main)
gtest_discover_tests(randomstream)

add_executable(loginlimits loginlimits.cxx)
target_link_libraries(loginlimits PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(loginlimits)

add_executable(pointerqueue pointerqueue.cxx)
target_link_libraries(pointerqueue PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(pointerqueue)

add_executable(passwordcheck passwordcheck.cxx)
target_link_libraries(passwordcheck PRIVATE rfbserver rfb rdr core GTest::gtest_main)
if(UNIX)
  target_link_libraries(passwordcheck PRIVATE pthread)
endif()
gtest_discover_tests(passwordcheck)

add_executable(smsgreader smsgreader.cxx)
target_link_libraries(smsgreader PRIVATE rfbserver rfb rdr core GTest::gtest_main)
gtest_discover_tests(smsgreader)

add_executable(zlibinstream zlibinstream.cxx)
target_link_libraries(zlibinstream PRIVATE rdr core GTest::gtest_main)
gtest_discover_tests(zlibinstream)

if(NETTLE_FOUND)
  # The installer's apply step: plain C++ over two small interfaces, so
  # it is tested here on every platform
  add_executable(applyplan applyplan.cxx ../../win/setup/ApplyPlan.cxx)
  target_include_directories(applyplan SYSTEM PRIVATE ${NETTLE_INCLUDE_DIRS})
  target_link_libraries(applyplan PRIVATE herald rfbserver rfb rdr core
                        ${HOGWEED_LIBRARIES} ${NETTLE_LIBRARIES}
                        GTest::gtest_main)
  gtest_discover_tests(applyplan)

  add_executable(rsakeyfile rsakeyfile.cxx)
  target_include_directories(rsakeyfile SYSTEM PRIVATE ${NETTLE_INCLUDE_DIRS})
  target_link_libraries(rsakeyfile PRIVATE rfbserver rfb rdr core
                        ${HOGWEED_LIBRARIES} ${NETTLE_LIBRARIES}
                        GTest::gtest_main)
  gtest_discover_tests(rsakeyfile)

  add_executable(passwordhash passwordhash.cxx)
  target_include_directories(passwordhash SYSTEM PRIVATE ${NETTLE_INCLUDE_DIRS})
  target_link_libraries(passwordhash PRIVATE rfbserver rfb rdr core
                        ${HOGWEED_LIBRARIES} ${NETTLE_LIBRARIES}
                        GTest::gtest_main)
  gtest_discover_tests(passwordhash)
endif()

if(GNUTLS_FOUND)
  add_executable(tlspriority tlspriority.cxx)
  target_include_directories(tlspriority SYSTEM PRIVATE ${GNUTLS_INCLUDE_DIR})
  target_link_libraries(tlspriority PRIVATE rfb rdr core ${GNUTLS_LIBRARIES}
                        GTest::gtest_main)
  gtest_discover_tests(tlspriority)
endif()

# HeraldVNC's shared pieces, on every platform
add_executable(setup setup.cxx)
target_link_libraries(setup PRIVATE herald GTest::gtest_main)
gtest_discover_tests(setup)

if(UNIX)
  add_executable(setupkeys setupkeys.cxx)
  target_compile_definitions(setupkeys PRIVATE
                             HERALD_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(setupkeys PRIVATE herald GTest::gtest_main)
  gtest_discover_tests(setupkeys)

  add_executable(linuxsettings linuxsettings.cxx)
  target_link_libraries(linuxsettings PRIVATE heraldsettings rfbserver rfb
                        core GTest::gtest_main)
  gtest_discover_tests(linuxsettings)
endif()

add_executable(agentprotocol agentprotocol.cxx)
target_link_libraries(agentprotocol PRIVATE herald GTest::gtest_main)
gtest_discover_tests(agentprotocol)

add_executable(accesscontroller accesscontroller.cxx)
target_link_libraries(accesscontroller PRIVATE herald GTest::gtest_main)
gtest_discover_tests(accesscontroller)

add_executable(notification notification.cxx)
target_link_libraries(notification PRIVATE herald GTest::gtest_main)
gtest_discover_tests(notification)

add_executable(fltkwrap fltkwrap.cxx)
target_link_libraries(fltkwrap PRIVATE GTest::gtest_main)
gtest_discover_tests(fltkwrap)

add_executable(gesturehandler gesturehandler.cxx ../../vncviewer/GestureHandler.cxx)
target_link_libraries(gesturehandler PRIVATE core GTest::gtest_main)
gtest_discover_tests(gesturehandler)

add_executable(hostport hostport.cxx)
target_link_libraries(hostport PRIVATE network GTest::gtest_main)
gtest_discover_tests(hostport)

add_executable(socketlistener socketlistener.cxx)
target_link_libraries(socketlistener PRIVATE network GTest::gtest_main)
gtest_discover_tests(socketlistener)

add_executable(tcpfilter tcpfilter.cxx)
target_link_libraries(tcpfilter PRIVATE network GTest::gtest_main)
gtest_discover_tests(tcpfilter)

add_executable(connlifecycle connlifecycle.cxx)
target_link_libraries(connlifecycle PRIVATE rfbserver rfb network rdr core GTest::gtest_main)
gtest_discover_tests(connlifecycle)

add_executable(latencystats latencystats.cxx)
target_link_libraries(latencystats PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(latencystats)

add_executable(parameters parameters.cxx)
target_link_libraries(parameters PRIVATE core GTest::gtest_main)
gtest_discover_tests(parameters)

add_executable(pixelformat pixelformat.cxx)
target_link_libraries(pixelformat PRIVATE rfb GTest::gtest_main)
gtest_discover_tests(pixelformat)

add_executable(shortcuthandler shortcuthandler.cxx ../../vncviewer/ShortcutHandler.cxx)
target_link_libraries(shortcuthandler PRIVATE core GTest::gtest_main)
gtest_discover_tests(shortcuthandler)

add_executable(unicode unicode.cxx)
target_link_libraries(unicode PRIVATE core GTest::gtest_main)
gtest_discover_tests(unicode)

add_executable(emulatemb emulatemb.cxx ../../vncviewer/EmulateMB.cxx)
target_link_libraries(emulatemb PRIVATE core GTest::gtest_main)
gtest_discover_tests(emulatemb)

if(ENABLE_H264)
  add_executable(h264decoder h264decoder.cxx)
  target_link_libraries(h264decoder PRIVATE rfbclient GTest::gtest_main)
  gtest_discover_tests(h264decoder)
endif()

if(WIN32 AND BUILD_WINVNC)
  add_executable(installcheck installcheck.cxx ../../win/winvnc/InstallCheck.cxx)
  target_include_directories(installcheck PRIVATE ${CMAKE_SOURCE_DIR}/win)
  target_link_libraries(installcheck PRIVATE GTest::gtest_main)
  gtest_discover_tests(installcheck)

  add_executable(cursorshape cursorshape.cxx)
  target_link_libraries(cursorshape PRIVATE rfb_win32 core GTest::gtest_main)
  gtest_discover_tests(cursorshape)

  add_executable(socketmanager socketmanager.cxx)
  target_link_libraries(socketmanager PRIVATE rfb_win32 rfbserver rfb network rdr core GTest::gtest_main)
  gtest_discover_tests(socketmanager)

  add_executable(devicefb devicefb.cxx)
  target_link_libraries(devicefb PRIVATE rfb_win32 rfbserver rfb network rdr core GTest::gtest_main)
  gtest_discover_tests(devicefb)

  add_executable(sdisplay sdisplay.cxx)
  target_link_libraries(sdisplay PRIVATE rfb_win32 rfbserver rfb network rdr core GTest::gtest_main)
  gtest_discover_tests(sdisplay)

  add_executable(mousescale mousescale.cxx)
  target_include_directories(mousescale PRIVATE ${CMAKE_SOURCE_DIR}/win)
  target_link_libraries(mousescale PRIVATE GTest::gtest_main)
  gtest_discover_tests(mousescale)
endif()
