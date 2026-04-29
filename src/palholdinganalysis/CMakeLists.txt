# palholdinganalysis: holding period optimization tool

# Main executable
add_executable(palholdinganalysis
    main.cpp
    TrajectoryExtractor.cpp
    DecayAnalyzer.cpp
    MetastrategyComposer.cpp
    ValidationOrchestrator.cpp
    BootstrapStatistics.cpp
    ValidationBootstrap.cpp
    ReportWriter.cpp
    ${CMAKE_SOURCE_DIR}/src/palvalidator/ValidatorConfiguration.cpp
)

target_include_directories(palholdinganalysis PRIVATE
    ${CMAKE_SOURCE_DIR}/libs/timeseries
    ${CMAKE_SOURCE_DIR}/libs/backtesting
    ${CMAKE_SOURCE_DIR}/libs/priceactionlab
    ${CMAKE_SOURCE_DIR}/libs/statistics
    ${CMAKE_SOURCE_DIR}/libs/concurrency
    ${CMAKE_SOURCE_DIR}/src/palvalidator
)

target_link_libraries(palholdinganalysis
    timeseries
    backtesting
    priceactionlab
    ${Boost_LIBRARIES}
    ${CURL_LIBRARIES}
    Threads::Threads
)

set_target_properties(palholdinganalysis PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)

# Unit tests
file(GLOB TEST_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp
)

add_executable(palholdinganalysis_unit_tests
    ${TEST_LIST}
    ${CMAKE_CURRENT_SOURCE_DIR}/TrajectoryExtractor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/DecayAnalyzer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/MetastrategyComposer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/ValidationOrchestrator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/BootstrapStatistics.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/ValidationBootstrap.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/ReportWriter.cpp
    ${CMAKE_SOURCE_DIR}/src/palvalidator/ValidatorConfiguration.cpp
)

find_package(Catch2 CONFIG REQUIRED)

target_include_directories(palholdinganalysis_unit_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/libs/timeseries
    ${CMAKE_SOURCE_DIR}/libs/backtesting
    ${CMAKE_SOURCE_DIR}/libs/priceactionlab
    ${CMAKE_SOURCE_DIR}/libs/statistics
    ${CMAKE_SOURCE_DIR}/libs/concurrency
    ${CMAKE_SOURCE_DIR}/src/palvalidator
)

target_link_libraries(palholdinganalysis_unit_tests PRIVATE timeseries)
target_link_libraries(palholdinganalysis_unit_tests PRIVATE backtesting)
target_link_libraries(palholdinganalysis_unit_tests PRIVATE priceactionlab)
target_link_libraries(palholdinganalysis_unit_tests PRIVATE Catch2::Catch2WithMain)
target_link_libraries(palholdinganalysis_unit_tests PRIVATE ${Boost_LIBRARIES})
target_link_libraries(palholdinganalysis_unit_tests PRIVATE ${CURL_LIBRARIES})
target_link_libraries(palholdinganalysis_unit_tests PRIVATE Threads::Threads)

set_target_properties(palholdinganalysis_unit_tests PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)

enable_testing()
add_test(NAME palholdinganalysis_unit_tests COMMAND palholdinganalysis_unit_tests)
