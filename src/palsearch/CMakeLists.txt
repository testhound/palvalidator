# palsearch: command-line front end of libs/palsearch (DESIGN.md 9 step 7).
# The target is palsearch_cli because the library target is already called palsearch.
add_executable(palsearch_cli main.cpp)
set_target_properties(palsearch_cli PROPERTIES OUTPUT_NAME palsearch)
target_link_libraries(palsearch_cli PRIVATE palsearch ${Boost_LIBRARIES})

# The template catalog (DESIGN.md 9.3): a copy next to the binary in the build tree (refreshed when
# the source catalog changes), and the installed file in <prefix>/share/palvalidator.
set(PALSEARCH_CATALOG_SOURCE "${CMAKE_SOURCE_DIR}/docs/pal-replacement/reference/pal_template_catalog.json")
configure_file("${PALSEARCH_CATALOG_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/pal_template_catalog.json" COPYONLY)
install(TARGETS palsearch_cli DESTINATION bin)
install(FILES "${PALSEARCH_CATALOG_SOURCE}" DESTINATION share/palvalidator)
# palsearch_helper.sh: asks for the symbol, format and split dates, runs palsearch --setup once into a
# new <SYM>_Search_<Mon>_<DD>_<YYYY>_<HHMM> directory and prints the two PalValidator --settings
# commands (same-day exits no and yes, with --profile); installed next to palsearch, as an executable.
install(PROGRAMS "${CMAKE_SOURCE_DIR}/scripts/palsearch_helper.sh" DESTINATION bin)

# The built binary finds the build-tree copy without --catalog or PALSEARCH_CATALOG, whatever the
# working directory, and reports it with its fingerprint (DESIGN.md 9.3).
add_test(NAME palsearch_catalog_lookup_test
         COMMAND palsearch_cli --data "${CMAKE_SOURCE_DIR}/docs/pal-replacement/fixtures/DIA_IS.txt"
                 --long 1.08202,1.394308 --modes Close --single-threaded
         WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/libs")
set_tests_properties(palsearch_catalog_lookup_test PROPERTIES
    ENVIRONMENT "PALSEARCH_CATALOG="
    PASS_REGULAR_EXPRESSION "catalog: [^\n]*/src/palsearch/pal_template_catalog\\.json \\(next to the executable\\), FNV-1a 64 [0-9a-f]+, 521 templates \\(58 searched\\)")
