set(LIB_NAME palvalidator)

file(GLOB_RECURSE SRC_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/*.txt
)

# Exclude test files from the main library
list(FILTER SRC_LIST EXCLUDE REGEX ".*/test/.*")

add_library(${LIB_NAME} STATIC ${SRC_LIST})
target_include_directories(${LIB_NAME} PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/utils
    ${CMAKE_CURRENT_SOURCE_DIR}/analysis
    ${CMAKE_CURRENT_SOURCE_DIR}/filtering
    ${CMAKE_CURRENT_SOURCE_DIR}/reporting
    ${CMAKE_CURRENT_SOURCE_DIR}/diagnostics
)
target_include_directories(${LIB_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/utils
    ${CMAKE_CURRENT_SOURCE_DIR}/analysis
    ${CMAKE_CURRENT_SOURCE_DIR}/filtering
    ${CMAKE_CURRENT_SOURCE_DIR}/reporting
    ${CMAKE_CURRENT_SOURCE_DIR}/diagnostics
)
target_link_libraries(${LIB_NAME} PRIVATE priceactionlab)
target_link_libraries(${LIB_NAME} PRIVATE backtesting)
target_link_libraries(${LIB_NAME} PRIVATE statistics)
# Settings-file mode (DESIGN.md 9.2): the settings file's types, hash and threshold.
target_link_libraries(${LIB_NAME} PUBLIC palsetup_lib)

add_executable(PalValidator main.cpp)

# permutation_test_policies.json (DESIGN.md 9.3): a copy next to the binary in the build tree;
# installed to <prefix>/share/palvalidator (top-level CMakeLists.txt).
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/permutation_test_policies.json"
               "${CMAKE_CURRENT_BINARY_DIR}/permutation_test_policies.json" COPYONLY)
# The installed validation profiles (DESIGN.md 9.6): a copy in profiles/ next to the binary in the
# build tree; installed to <prefix>/share/palvalidator/profiles (top-level CMakeLists.txt).
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/profiles/standard.json"
               "${CMAKE_CURRENT_BINARY_DIR}/profiles/standard.json" COPYONLY)
target_link_libraries(PalValidator PRIVATE
    ${LIB_NAME}
    priceactionlab
    backtesting
    statistics
    concurrency
    timeseries
    ${Boost_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT}
    ${CURL_LIBRARIES}
)

file(GLOB TEST_LIST
    ${CMAKE_CURRENT_SOURCE_DIR}/test/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/filtering/test/*.cpp
)

add_executable(${LIB_NAME}_unit_tests ${TEST_LIST})

find_package(Catch2 CONFIG REQUIRED)

target_link_libraries(${LIB_NAME}_unit_tests PRIVATE statistics)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE Catch2::Catch2WithMain)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE ${Boost_LIBRARIES})
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE "-lcurl")
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE testinfra)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE palvalidator)
target_link_libraries(${LIB_NAME}_unit_tests PRIVATE backtesting)
target_compile_definitions(${LIB_NAME}_unit_tests PRIVATE
    PALVALIDATOR_POLICIES_FILE="${CMAKE_CURRENT_SOURCE_DIR}/permutation_test_policies.json")

enable_testing()

add_test(NAME ${LIB_NAME}_test COMMAND ${LIB_NAME}_unit_tests)

file(COPY ${DATASET_FILES} DESTINATION ${CMAKE_CURRENT_BINARY_DIR})
