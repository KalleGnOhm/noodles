# Windows build of Verdandi (MSYS2 UCRT64). the Linux and macOS builds use waf.
#   CC=clang CXX=clang++ cmake -S windows -B build-windows -G Ninja && ninja -C build-windows
# clang, not gcc: the sources use designated initializers that g++ rejects.
cmake_minimum_required(VERSION 3.16)
project(verdandi C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(R ${CMAKE_CURRENT_SOURCE_DIR}/.. ABSOLUTE)
set(M ${R}/matron/src)
set(W ${M}/platform/windows)
set(MAC ${M}/platform/macos)
set(T ${R}/third-party)
set(JACK_DIR "C:/Program Files/JACK2" CACHE PATH "JACK2 install")

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET lua5.3 cairo cairo-ft sdl2 liblo sndfile)

add_library(link-c STATIC ${T}/link/extensions/abl_link/src/abl_link.cpp)
target_include_directories(link-c PUBLIC ${T}/link/extensions/abl_link/include
  PRIVATE ${T}/link/include ${T}/link/modules/asio-standalone/asio/include)
target_compile_definitions(link-c PRIVATE LINK_PLATFORM_WINDOWS _WIN32_WINNT=0x0A00)
target_compile_options(link-c PRIVATE -Wno-multichar)

add_library(cjson STATIC ${T}/lua-cjson/lua_cjson.c ${T}/lua-cjson/strbuf.c ${T}/lua-cjson/fpconv.c)
target_compile_definitions(cjson PRIVATE NDEBUG)
target_link_libraries(cjson PRIVATE PkgConfig::DEPS)

# libmonome (grid, arc), at the commit macos/setup-deps.sh pins, with our platform layer
set(LIBMONOME_DIR ${R}/../deps-win/libmonome CACHE PATH "libmonome source")
set(LM ${LIBMONOME_DIR}/src)
add_library(monome STATIC ${LM}/libmonome.c ${LM}/rotation.c ${LM}/monobright.c ${LM}/proto/40h.c ${LM}/proto/series.c
  ${LM}/proto/mext.c ${LM}/platform/embed.c ${W}/monome_platform_win.c ${W}/serial_ports.c)
target_include_directories(monome PUBLIC ${LIBMONOME_DIR}/public
  PRIVATE ${LM} ${LM}/private ${LM}/proto ${W})
target_compile_definitions(monome PRIVATE EMBED_PROTOS _GNU_SOURCE _WIN32_WINNT=0x0A00)
target_link_libraries(monome PUBLIC setupapi cfgmgr32 pthread)

# every core source except the Pi hardware and the Linux device layer
file(GLOB CORE CONFIGURE_DEPENDS ${M}/*.cc ${M}/*.cpp ${M}/clocks/*.cc ${R}/crone/src/*.cpp
  ${R}/crone/softcut/softcut-lib/src/*.cpp)
list(FILTER CORE EXCLUDE REGEX "/crone/src/(cos_win|convert)")

add_executable(Verdandi
  ${CORE}
  ${M}/device/device.cc ${M}/device/device_list.cc ${M}/device/device_midi.cc ${M}/device/device_monome.cc
  ${M}/hardware/input.cc ${M}/hardware/io.cc ${M}/hardware/platform.cc ${M}/hardware/screen.cc
  ${M}/hardware/screen/sdl.cc ${M}/hardware/input/sdl.cc
  ${MAC}/hardware_null.cc ${MAC}/device_skin.c ${MAC}/skin_theme.c ${MAC}/window_keys.c
  ${MAC}/vgrid_proto.c ${MAC}/vgrid_skin.c ${W}/vgrid_win.c
  ${MAC}/varc_skin.c ${MAC}/vkeys_skin.c ${MAC}/vcrow_skin.c ${MAC}/vcrow_sim.c ${W}/vcrow_win.c ${W}/vpanes.cc ${W}/remote_win.c ${W}/settings_win.cc ${W}/send_win.cc ${W}/send_copy.cc ${W}/hw_norns.cc ${W}/app_input.cc ${W}/install_win.cc
  ${W}/main.cc ${W}/sdl_window.cc ${W}/sidecar_win.cc ${W}/stat_win.cc ${W}/devices_null.cc ${W}/glob.c ${W}/device_monitor_win.cc)
# the Windows stand-in headers come first
set_target_properties(Verdandi PROPERTIES OUTPUT_NAME Noodles)
target_include_directories(Verdandi PRIVATE
  ${W}/include ${MAC}/include ${MAC} ${M}
  ${T}/concurrentqueue ${T}/readerwriterqueue ${R}/crone ${R}/crone/src ${R}/crone/faust
  ${R}/crone/softcut/softcut-lib/include ${R}/norns "${JACK_DIR}/include")
target_compile_options(Verdandi PRIVATE
  "SHELL:-iquote ${M}" "SHELL:-iquote ${M}/device" "SHELL:-iquote ${M}/hardware")
target_compile_definitions(Verdandi PRIVATE
  NORNS_DESKTOP HAVE_ABLETON_LINK=1 HAVE_LUA_CJSON=1 _GNU_SOURCE SDL_MAIN_HANDLED _WIN32_WINNT=0x0A00
  VERSION_MAJOR=0 VERSION_MINOR=0 VERSION_PATCH=0 VERSION_HASH="windows")
target_compile_options(Verdandi PRIVATE -include ${W}/include/compat.h)
target_link_libraries(Verdandi PRIVATE link-c cjson monome PkgConfig::DEPS "${JACK_DIR}/lib/libjack64.dll.a"
  ws2_32 iphlpapi winmm shell32 dwmapi mpr ole32 uuid winhttp pthread)
# lua C modules resolve against the executable
target_link_options(Verdandi PRIVATE -Wl,--export-all-symbols)

pkg_check_modules(NNG QUIET IMPORTED_TARGET nng)
find_library(NNG_LIB nng REQUIRED)
add_executable(ws-wrapper ${W}/ws_wrapper.c)
target_link_libraries(ws-wrapper PRIVATE ${NNG_LIB} ws2_32 pthread)

# the plugin's bridge: a jack client next to norns (macos/auv3, shared with the Mac)
add_executable(daw-bridge ${R}/macos/auv3/auv3_bridge.c ${R}/macos/auv3/bridge_core.c)
target_include_directories(daw-bridge PRIVATE ${R}/macos/auv3 ${M}/clocks "${JACK_DIR}/include")
target_compile_definitions(daw-bridge PRIVATE _GNU_SOURCE _WIN32_WINNT=0x0A00)
target_link_libraries(daw-bridge PRIVATE "${JACK_DIR}/lib/libjack64.dll.a" ws2_32 pthread m)

# its timing core, with simulated clocks
add_executable(bridge-core-test EXCLUDE_FROM_ALL ${R}/macos/tests/bridge_core_test.c ${R}/macos/auv3/bridge_core.c)
target_include_directories(bridge-core-test PRIVATE ${R}/macos/auv3)
target_link_libraries(bridge-core-test PRIVATE pthread m)

# the VST3 (instrument and effect), when Steinberg's SDK is there
set(VST3_SDK ${R}/../deps-win/vst3sdk CACHE PATH "github.com/steinbergmedia/vst3sdk")
if(EXISTS ${VST3_SDK}/public.sdk/source/vst/vstsinglecomponenteffect.cpp)
  set(P ${VST3_SDK}/public.sdk/source)
  set(B ${VST3_SDK}/base/source)
  set(I ${VST3_SDK}/pluginterfaces/base)
  # the norns window is drawn with the same code as Noodles, cairo linked in
  pkg_check_modules(CAIRO_STATIC REQUIRED cairo)
  add_library(vst3 MODULE ${R}/windows/vst3/plugin.cpp ${MAC}/device_skin.c ${MAC}/skin_theme.c
    ${MAC}/vgrid_skin.c ${MAC}/varc_skin.c
    ${I}/coreiids.cpp ${I}/funknown.cpp ${I}/ustring.cpp ${I}/conststringtable.cpp
    ${B}/baseiids.cpp ${B}/fbuffer.cpp ${B}/fdebug.cpp ${B}/fobject.cpp ${B}/fstreamer.cpp ${B}/fstring.cpp
    ${B}/updatehandler.cpp ${VST3_SDK}/base/thread/source/flock.cpp
    ${P}/common/commoniids.cpp ${P}/common/pluginview.cpp
    ${P}/vst/vstinitiids.cpp ${P}/vst/vstsinglecomponenteffect.cpp
    ${P}/vst/vstcomponentbase.cpp ${P}/vst/vstbus.cpp ${P}/vst/vstparameters.cpp
    ${P}/main/pluginfactory.cpp ${P}/main/moduleinit.cpp ${P}/main/dllmain.cpp)
  target_include_directories(vst3 PRIVATE ${VST3_SDK} ${R}/windows/vst3 ${R}/macos/auv3 ${MAC} ${MAC}/include
    ${W}/include ${CAIRO_STATIC_INCLUDE_DIRS})
  target_compile_definitions(vst3 PRIVATE RELEASE=1 NDEBUG _WIN32_WINNT=0x0A00)
  target_link_libraries(vst3 PRIVATE ${CAIRO_STATIC_STATIC_LIBRARIES} iconv ws2_32 ole32 winmm shell32 advapi32)
  target_compile_options(vst3 PRIVATE -O2) # its window is drawn on the DAW's own thread
  target_compile_definitions(vst3 PRIVATE CAIRO_WIN32_STATIC_BUILD SKIN_NO_SETUP SKIN_PLUGIN_XY)
  # all of the runtime inside: the DAW has no MSYS2 on its path
  target_link_options(vst3 PRIVATE -static)
  set_target_properties(vst3 PROPERTIES PREFIX "" SUFFIX ".vst3" OUTPUT_NAME Noodles
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/Noodles.vst3/Contents/x86_64-win)
endif()

# the double-click launcher; it belongs in the folder above the repository
add_executable(launcher ${R}/windows/launcher.c)
target_compile_definitions(launcher PRIVATE _WIN32_WINNT=0x0A00)
target_link_options(launcher PRIVATE -static -municode -mwindows)
set_target_properties(launcher PROPERTIES OUTPUT_NAME "Noodles"
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/launcher)
  # the icon of the starter and of the norns window (SDL takes the program's own for its windows)
  enable_language(RC)
  foreach(t Verdandi launcher)
    target_sources(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/noodles.rc)
  endforeach()
