# paldatafilecompare: standalone tool for comparing two OHLC time-series
# CSV files for equality. Used in the trading-strategy data-validation
# workflow to confirm two historical data sets match on their common dates.
#
# Library dependencies:
#   timeseries  -- core OHLCTimeSeries types, CSV readers, CsvReaderFactory
#   backtesting -- SecurityAttributesFactory (for --ticker tick lookup)

# Main executable
add_executable(paldatafilecompare
    main.cpp
)

target_include_directories(paldatafilecompare PRIVATE
    ${CMAKE_SOURCE_DIR}/libs/timeseries
    ${CMAKE_SOURCE_DIR}/libs/backtesting
)

target_link_libraries(paldatafilecompare
    timeseries
    backtesting
    ${Boost_LIBRARIES}
    ${CURL_LIBRARIES}
    Threads::Threads
)

set_target_properties(paldatafilecompare PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)
