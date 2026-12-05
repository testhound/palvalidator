set(LIB_NAME palsearch)

# PAL replacement search engine (docs/pal-replacement/DESIGN.md).
add_library(${LIB_NAME} STATIC
    PriceMatrix.cpp
    OutcomeTable.cpp
    ConditionPattern.cpp
    IndexDate.cpp
    DiscoveredPattern.cpp
    PalExportFormat.cpp
    PalExportWriter.cpp
    AstBuilder.cpp
)

target_include_directories(${LIB_NAME} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(${LIB_NAME} PUBLIC priceactionlab timeseries)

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

# Golden PAL fixtures are read in place (the DIA export alone is 7 MB).
target_compile_definitions(${LIB_NAME}_unit_tests PRIVATE
    PALSEARCH_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/docs/pal-replacement/fixtures")

enable_testing()
add_test(NAME ${LIB_NAME}_unit_tests COMMAND ${LIB_NAME}_unit_tests)
