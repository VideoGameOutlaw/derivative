function(derivative_test name)
  add_executable(test_${name} ${name}.cpp)
  target_link_libraries(test_${name} PRIVATE derivative_static)
  add_test(NAME ${name} COMMAND test_${name} ${ARGN})
endfunction()
derivative_test(unit)
derivative_test(static)
if(DERIVATIVE_SANITIZE)
  derivative_test(fuzz 20000)
  derivative_test(algebra 200)
  derivative_test(std_regex 400)
else()
  derivative_test(fuzz 100000)
  derivative_test(algebra 1500)
  derivative_test(std_regex 4000)
  derivative_test(linear)
endif()

# A broken pattern must fail to compile and name the error and its offset.
add_test(NAME static_diagnostic COMMAND ${CMAKE_CXX_COMPILER} -std=c++20 -fsyntax-only
  -I${PROJECT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/static_error.cpp)
set_tests_properties(static_diagnostic PROPERTIES PASS_REGULAR_EXPRESSION "bad_class_range, 3")

find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME python_re COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/python_compare.py
    $<TARGET_FILE:dtool> 20000)
  add_test(NAME dgrep COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/dgrep_test.py $<TARGET_FILE:dgrep>)
endif()
