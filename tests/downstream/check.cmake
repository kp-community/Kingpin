# check.cmake: reads downstream folders as the build does (cmake/downstream.cmake), without a compiler, for the tests
# of its checks (tests/downstream/CMakeLists.txt).
#   cmake -DDIRS=<folder>[,<folder>...] -P check.cmake
# DIRS is comma-separated (a ";" would split the test's command line) and relative to this folder. A folder the build
# refuses ends the script with the build's message; folders it accepts print one "Downstream module" line each.

cmake_minimum_required(VERSION 3.28)

include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/downstream.cmake")
string(REPLACE "," ";" KP_DOWNSTREAM_DIRS "${DIRS}")
kp_downstream_read("${CMAKE_CURRENT_LIST_DIR}")
