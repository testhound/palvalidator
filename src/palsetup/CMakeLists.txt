# palsetup: the command-line front end of libs/palsetup (DESIGN.md 9.1). It keeps the
# interactive questions (UserInterface) and the printing; the computing code is in the library.
add_executable(palsetup
    ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/UserInterface.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/UserInterface.h
)
target_include_directories(palsetup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(palsetup PRIVATE palsetup_lib)

# Golden test: palsetup's output files must stay byte-identical (DESIGN.md 9.1).
add_test(NAME palsetup_golden_test
         COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/test/golden_test.sh $<TARGET_FILE:palsetup>
                 ${CMAKE_SOURCE_DIR}/dataset ${CMAKE_CURRENT_SOURCE_DIR}/test/golden
                 --palsearch $<TARGET_FILE:palsearch_cli>
                 ${CMAKE_SOURCE_DIR}/docs/pal-replacement/reference/pal_template_catalog.json)
