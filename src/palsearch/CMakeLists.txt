# palsearch: command-line front end of libs/palsearch (DESIGN.md 9 step 7).
# The target is palsearch_cli because the library target is already called palsearch.
add_executable(palsearch_cli main.cpp)
set_target_properties(palsearch_cli PROPERTIES OUTPUT_NAME palsearch)
target_link_libraries(palsearch_cli PRIVATE palsearch ${Boost_LIBRARIES})
