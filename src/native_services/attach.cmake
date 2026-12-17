# Add only our library target to the pinned donor dependency build. The donor
# executable and direct-title entry point are not linked into this library.
set(_gcnllr_services_source "${CMAKE_CURRENT_LIST_DIR}")
cmake_language(DEFER CALL include "${_gcnllr_services_source}/CMakeLists.txt")
# Shared host cores need add_subdirectory while the donor project() is active.
# The machine attachment replaces this hook with its project.cmake, which
# includes the same file.
set(CMAKE_PROJECT_bluewake_windows_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/../../cmake/SharedHostCores.cmake")
