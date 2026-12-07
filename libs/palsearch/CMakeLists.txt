set(LIB_NAME palsearch)

# PAL replacement search engine (docs/pal-replacement/DESIGN.md).
add_library(${LIB_NAME} STATIC
    PriceMatrix.cpp
    OutcomeTable.cpp
    ExitPriceRounding.cpp
    ConditionPattern.cpp
    IndexDate.cpp
    DiscoveredPattern.cpp
    PalExportFormat.cpp
    PalExportWriter.cpp
    AstBuilder.cpp
    AstReader.cpp
    TemplateCatalog.cpp
    RankingSignature.cpp
    PatternSearchEngine.cpp
    SearchSummary.cpp
    SearchCommandLine.cpp
)

target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${LIB_NAME} PUBLIC priceactionlab timeseries concurrency palsetup_lib)

################################################################################
# Unit tests
################################################################################
file(GLOB TEST_LIST ${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp)

add_executable(${LIB_NAME}_unit_tests ${TEST_LIST})

find_package(Catch2 CONFIG REQUIRED)

target_link_libraries(${LIB_NAME}_unit_tests PRIVATE ${LIB_NAME})
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE priceactionlab)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE timeseries)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE Catch2::Catch2WithMain)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE ${Boost_LIBRARIES})

# The full-catalog reference outputs (acceptance test 6) are stored gzipped.
find_package(ZLIB REQUIRED)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE ZLIB::ZLIB)

# Golden PAL fixtures are read in place (the DIA export alone is 7 MB).
target_compile_definitions(${LIB_NAME}_unit_tests PRIVATE
    PALSEARCH_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/docs/pal-replacement/fixtures"
    PALSEARCH_CATALOG_FILE="${CMAKE_SOURCE_DIR}/docs/pal-replacement/reference/pal_template_catalog.json"
    PALSEARCH_DATASET_DIR="${CMAKE_SOURCE_DIR}/dataset"
    PALSEARCH_PALSETUP_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/src/palsetup/test/golden")

enable_testing()
add_test(NAME ${LIB_NAME}_unit_tests COMMAND ${LIB_NAME}_unit_tests)
