# The loader tests: the Construct formats and the cases made from them (tests/README.md, "The loader tests").
# loader.selftest: the map format against the generated maps; every platform.

set(_run "${CMAKE_CURRENT_SOURCE_DIR}/run.py")
file(GLOB_RECURSE _loader_py CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_loader_py})

add_test(NAME loader.selftest COMMAND "${Python3_EXECUTABLE}" -B "${_run}" selftest)
set_tests_properties(loader.selftest PROPERTIES LABELS "loader;generated" TIMEOUT 120)
