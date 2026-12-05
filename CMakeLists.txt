cmake_minimum_required(VERSION 3.21)
project(OpenTEM VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# -march=native only for a local Linux build (a macOS / distributed build must run on other CPUs too)
option(BV_NATIVE "Optimise for this machine's CPU (-march=native)" ${UNIX})
if(APPLE)
  set(BV_NATIVE OFF)
endif()
if(BV_NATIVE)
  set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -DNDEBUG")
else()
  set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG")
endif()

if(APPLE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
  add_compile_definitions(GL_SILENCE_DEPRECATION)
  # Apple clang has no built-in OpenMP: use Homebrew's libomp
  execute_process(COMMAND brew --prefix libomp OUTPUT_VARIABLE LIBOMP_PREFIX OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(LIBOMP_PREFIX)
    set(OpenMP_C_FLAGS "-Xpreprocessor -fopenmp -I${LIBOMP_PREFIX}/include")
    set(OpenMP_CXX_FLAGS "-Xpreprocessor -fopenmp -I${LIBOMP_PREFIX}/include")
    set(OpenMP_C_LIB_NAMES omp)
    set(OpenMP_CXX_LIB_NAMES omp)
    set(OpenMP_omp_LIBRARY "${LIBOMP_PREFIX}/lib/libomp.dylib")
  endif()
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Concurrent Network)
find_package(HDF5 REQUIRED COMPONENTS C)
find_package(OpenMP REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFTW3F REQUIRED IMPORTED_TARGET fftw3f)
find_library(FFTW3F_THREADS_LIB NAMES fftw3f_threads HINTS ${FFTW3F_LIBRARY_DIRS} REQUIRED)
pkg_check_modules(TIFF REQUIRED IMPORTED_TARGET libtiff-4)
find_package(nlohmann_json REQUIRED)

add_executable(opentem
  src/main.cpp
  src/core/ImageData.h
  src/core/Colormaps.h src/core/Colormaps.cpp
  src/core/Processing.h src/core/Processing.cpp
  src/core/Units.h src/core/Units.cpp
  src/core/Xray.h src/core/Xray.cpp
  src/core/SpectrumImage.h src/core/SpectrumImage.cpp
  src/core/Dpc.h src/core/Dpc.cpp
  src/core/EdsQuant.h src/core/EdsQuant.cpp
  src/core/Crystal.h src/core/Crystal.cpp
  src/core/Saed.h src/core/Saed.cpp
  src/core/FourD.h src/core/FourD.cpp src/core/FourDArina.cpp src/core/FourDMib.cpp
  src/core/FourDAcom.h src/core/FourDAcom.cpp
  src/FourDTest.cpp
  src/core/Palettes.h src/core/Palettes.cpp
  src/core/Particles.h src/core/Particles.cpp
  src/io/CifLibrary.h src/io/CifLibrary.cpp
  src/io/PhaseLabel.h src/io/PhaseLabel.cpp
  src/io/SiPresets.h src/io/SiPresets.cpp
  src/io/GatanDM.h src/io/GatanDM.cpp
  src/core/InSitu.h src/core/InSitu.cpp
  src/core/Eels.h src/core/Eels.cpp
  src/core/Expr.h src/core/Expr.cpp
  src/io/VeloxEmd.h src/io/VeloxEmd.cpp
  src/io/Export.h src/io/Export.cpp
  src/io/Figure.h src/io/Figure.cpp
  src/ui/MainWindow.h src/ui/MainWindow.cpp
  src/ui/ImageView.h src/ui/ImageView.cpp
  src/ui/HistogramWidget.h src/ui/HistogramWidget.cpp
  src/ui/SpectrumView.h src/ui/SpectrumView.cpp
  src/ui/ProfileView.h src/ui/ProfileView.cpp
  src/ui/DisplayPanel.h src/ui/DisplayPanel.cpp
  src/ui/ExperimentsPanel.h src/ui/ExperimentsPanel.cpp
  src/ui/ProcessingPanel.h src/ui/ProcessingPanel.cpp
  src/ui/SignalTab.h src/ui/SignalTab.cpp src/ui/ExtSources.h
  src/ui/Theme.h src/ui/Theme.cpp
  src/ui/PeriodicTable.h src/ui/PeriodicTable.cpp
  src/ui/SpectrumImageTab.h src/ui/SpectrumImageTab.cpp
  src/ui/PaletteMenu.h src/ui/PaletteMenu.cpp
  src/ui/DpcTab.h src/ui/DpcTab.cpp
  src/ui/FourDTab.h src/ui/FourDTab.cpp
  src/ui/TileTabs.h src/ui/TileTabs.cpp
  src/ui/SaedTab.h src/ui/SaedTab.cpp
  src/ui/ParticleTab.h src/ui/ParticleTab.cpp
  src/ui/InSituTab.h src/ui/InSituTab.cpp src/ui/SaedPhaseFinder.cpp
  src/ui/EelsTab.h src/ui/EelsTab.cpp src/ui/EftemDialog.h src/ui/EftemDialog.cpp
  src/ui/StatusLight.h src/ui/StatusLight.cpp
  src/ui/ExportDialog.h src/ui/ExportDialog.cpp
  src/ui/QuantPanel.h src/ui/QuantPanel.cpp
  resources/resources.qrc
)
target_include_directories(opentem PRIVATE src ${HDF5_INCLUDE_DIRS})
target_link_libraries(opentem PRIVATE
  Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Concurrent Qt6::Network
  ${HDF5_C_LIBRARIES} OpenMP::OpenMP_CXX PkgConfig::FFTW3F ${FFTW3F_THREADS_LIB} PkgConfig::TIFF
  nlohmann_json::nlohmann_json)
target_compile_definitions(opentem PRIVATE BV_VERSION="${PROJECT_VERSION}")
find_package(Qt6 QUIET COMPONENTS Svg)
if(Qt6Svg_FOUND)
  target_link_libraries(opentem PRIVATE Qt6::Svg)
  target_compile_definitions(opentem PRIVATE BV_HAVE_SVG=1)
  message(STATUS "SVG export enabled")
else()
  message(STATUS "Qt6 Svg not found: SVG export disabled (sudo apt install qt6-svg-dev)")
endif()

if(APPLE)
  # OpenTEM.app with icon and .emd document type
  set(BV_ICNS "${CMAKE_SOURCE_DIR}/packaging/macos/OpenTEM.icns")
  if(EXISTS "${BV_ICNS}")
    target_sources(opentem PRIVATE "${BV_ICNS}")
    set_source_files_properties("${BV_ICNS}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  endif()
  foreach(t emd dm3 dm4 blo)
    set(BV_DOC_ICNS "${CMAKE_SOURCE_DIR}/packaging/macos/doc-${t}.icns")
    if(EXISTS "${BV_DOC_ICNS}")
      target_sources(opentem PRIVATE "${BV_DOC_ICNS}")
      set_source_files_properties("${BV_DOC_ICNS}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    endif()
  endforeach()
  set_target_properties(opentem PROPERTIES
    OUTPUT_NAME OpenTEM
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/packaging/macos/Info.plist.in"
    MACOSX_BUNDLE_BUNDLE_NAME OpenTEM
    MACOSX_BUNDLE_GUI_IDENTIFIER org.opentem.OpenTEM
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_ICON_FILE OpenTEM.icns)
  install(TARGETS opentem BUNDLE DESTINATION .)
else()
  install(TARGETS opentem RUNTIME DESTINATION bin)
endif()
