# palfilecompare: compares two PAL pattern files (README.md).

# The comparison, the reports and the pattern-file writer, as a library the program and the unit
# tests share.
add_library(palfilecompare_lib STATIC PatternComparison.cpp)
target_include_directories(palfilecompare_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# palsearch: AstReader and PalExportWriter (PAL's export format); backtesting: LogPalPattern.
target_link_libraries(palfilecompare_lib PUBLIC priceactionlab palsearch backtesting)

add_executable(palfilecompare main.cpp)
target_link_libraries(palfilecompare PRIVATE palfilecompare_lib)

find_package(Catch2 CONFIG REQUIRED)
add_executable(palfilecompare_unit_tests test/PatternComparisonTest.cpp)
target_link_libraries(palfilecompare_unit_tests PRIVATE palfilecompare_lib Catch2::Catch2WithMain)
add_test(NAME palfilecompare_unit_tests COMMAND palfilecompare_unit_tests)
