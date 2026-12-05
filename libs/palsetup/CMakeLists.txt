# libs/palsetup: palsetup's computing code (DESIGN.md 9.1, step 9a): loading with symbol-aware
# rounding, the quantization-aware clean start, the split, the bootstrapped target/stop, the
# bid/ask analysis and the output files. Used by the palsetup command (src/palsetup).
#
# The target is palsetup_lib because the palsetup executable already uses the name palsetup.
add_library(palsetup_lib STATIC
    PalSetupTypes.cpp
    QuantizationAnalyzer.cpp
    CleanStartSelection.cpp
    TimeSeriesProcessor.cpp
    DirectoryManager.cpp
    StatisticsCalculator.cpp
    FileOperations.cpp
    BidAskAnalyzer.cpp
)
target_include_directories(palsetup_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(palsetup_lib PUBLIC backtesting statistics timeseries)
