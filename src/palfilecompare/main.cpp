#include <iostream>
#include <string>
#include <filesystem>
#include <memory>
#include <vector>
#include <set>
#include <unordered_set>
#include <algorithm>
#include <iomanip>
#include <fstream>
#include <optional>
#include <tuple>
#include <utility>

#include "PalParseDriver.h"
#include "PalAst.h"
#include "PatternComparison.h"
#include "number.h"
#include "version.h"

using namespace std;
using namespace mkc_palast;

// Return codes
constexpr int SUCCESS = 0;
constexpr int FILE_SYSTEM_ERROR = 1;
constexpr int PARSING_ERROR = 2;
constexpr int INVALID_INPUT_ERROR = 3;

/**
 * @brief Trims whitespace from both ends of a string
 * @param str The string to trim
 * @return Trimmed string
 */
string trim(const string& str)
{
    size_t start = str.find_first_not_of(" \t\n\r\f\v");
    if (start == string::npos) {
        return "";
    }
    size_t end = str.find_last_not_of(" \t\n\r\f\v");
    return str.substr(start, end - start + 1);
}

/**
 * @brief Prompts user for input with a default value
 * @param prompt The prompt message to display
 * @param defaultValue The default value if user presses enter
 * @return User input or default value
 */
string getUserInput(const string& prompt, const string& defaultValue = "")
{
    cout << prompt;
    if (!defaultValue.empty()) {
        cout << " [" << defaultValue << "]";
    }
    cout << ": ";

    string input;
    getline(cin, input);

    // Trim whitespace from input
    input = trim(input);

    if (input.empty() && !defaultValue.empty()) {
        return defaultValue;
    }

    return input;
}

/**
 * @brief Parses a PAL IR file and returns the pattern system
 * @param filePath Path to the PAL IR file
 * @return Shared pointer to PriceActionLabSystem, or nullptr on failure
 */
std::shared_ptr<PriceActionLabSystem> parsePatternFile(const std::filesystem::path& filePath)
{
    try {
        cout << "Parsing PAL IR file: " << filePath << "..." << endl;
        
        // Parse the PAL IR file
        PalParseDriver driver(filePath.string());
        int parseResult = driver.Parse();
        
        if (parseResult != 0) {
            cerr << "Error: Failed to parse PAL IR file '" << filePath << "'. Parse result: " << parseResult << endl;
            return nullptr;
        }
        
        // Get the parsed strategies
        auto system = driver.getPalStrategies();
        if (!system) {
            cerr << "Error: No strategies found in PAL IR file '" << filePath << "'" << endl;
            return nullptr;
        }
        
        cout << "Successfully parsed " << system->getNumPatterns() << " patterns ("
             << system->getNumLongPatterns() << " long, "
             << system->getNumShortPatterns() << " short)" << endl;
        
        return system;
    }
    catch (const exception& e) {
        cerr << "Error parsing file '" << filePath << "': " << e.what() << endl;
        return nullptr;
    }
}

/**
 * @brief Prompts user for a yes/no answer (default is yes)
 * @param prompt The prompt message to display
 * @return true if user answered yes (or pressed enter), false otherwise
 */
bool getUserYesNo(const string& prompt)
{
    cout << prompt << " [Y/n]: ";
    string input;
    getline(cin, input);
    input = trim(input);
    if (input.empty()) return true;          // default: yes
    return (input == "y" || input == "Y" || input == "yes" || input == "Yes" || input == "YES");
}

/**
 * @brief Resolves a filename against an optional directory prefix
 * @param directory Directory path (may be empty, meaning current directory)
 * @param filename  Filename or relative path supplied by the user
 * @return Combined filesystem path
 */
filesystem::path resolveFilePath(const string& directory, const string& filename)
{
    if (directory.empty()) {
        return filesystem::path(filename);
    }
    return filesystem::path(directory) / filesystem::path(filename);
}

/**
 * @brief Validates that a file exists and is readable
 * @param filePath Path to the file to validate
 * @return true if file exists and is readable, false otherwise
 */
bool validateInputFile(const filesystem::path& filePath)
{
    if (!filesystem::exists(filePath)) {
        cerr << "Error: Input file does not exist: " << filePath << endl;
        return false;
    }
    
    if (!filesystem::is_regular_file(filePath)) {
        cerr << "Error: Input path is not a regular file: " << filePath << endl;
        return false;
    }
    
    // Test if file is readable
    ifstream testFile(filePath);
    if (!testFile.is_open()) {
        cerr << "Error: Cannot read input file: " << filePath << endl;
        return false;
    }
    
    return true;
}

/**
 * @brief Displays the program header
 */
void displayHeader()
{
    cout << "PAL File Comparator - " << palvalidator::Version::getVersionFull() << endl;
    cout << "=========================================" << endl;
    cout << "Compares two Price Action Lab IR files and reports differences" << endl;
    cout << endl;
}

/**
 * @brief Displays usage information
 */
void displayUsage(const string& programName)
{
    cout << "Usage: " << programName << " [OPTIONS] <FILE1> <FILE2>" << endl;
    cout << endl;
    cout << "Arguments:" << endl;
    cout << "  FILE1     Path to the first PAL IR file" << endl;
    cout << "  FILE2     Path to the second PAL IR file" << endl;
    cout << endl;
    cout << "Options:" << endl;
    cout << "  --unmatched-dir DIR   Write the patterns without a match to DIR (created if needed):" << endl;
    cout << "                        <FILE1 stem>_file1_only.txt and <FILE2 stem>_file2_only.txt," << endl;
    cout << "                        in PAL's export format" << endl;
    cout << "  --compare-stats       Compare Trades, win % and CL of the matched patterns; with" << endl;
    cout << "                        --unmatched-dir, write the disagreeing pairs to" << endl;
    cout << "                        DIR/stats_differences.txt" << endl;
    cout << "  --win-tolerance P     With --compare-stats: win % may differ by up to P percentage" << endl;
    cout << "                        points (default 0, exact)" << endl;
    cout << "  --stats-out FILE      With --compare-stats: write the disagreeing pairs to FILE" << endl;
    cout << "  --version             Show version information and exit" << endl;
    cout << "  -h, --help            Show this help message" << endl;
    cout << "  Options that take a value accept --opt VALUE and --opt=VALUE." << endl;
    cout << endl;
    cout << "Description:" << endl;
    cout << "  Compares two PAL IR files and reports:" << endl;
    cout << "  - Number of patterns in each file" << endl;
    cout << "  - Number of patterns common to both files" << endl;
    cout << "  - Number of patterns unique to first file" << endl;
    cout << "  - Number of patterns unique to second file" << endl;
    cout << "  - The share of each file's patterns the other file contains, by side" << endl;
    cout << "  - Pattern overlap percentage and Jaccard similarity" << endl;
    cout << endl;
}

/**
 * @brief Main program entry point
 */
int main(int argc, char* argv[])
{
    displayHeader();
    
    string file1Path, file2Path;
    bool showHelp = false;
    optional<string> unmatchedDir, statsOut, winToleranceText;
    bool compareStats = false;

    // Parse command line arguments
    for (int i = 1; i < argc; i++) {
        string arg = argv[i];

        // An option with a value: --opt VALUE or --opt=VALUE.
        optional<string>* valueOption = nullptr;
        string optionName = arg.substr(0, arg.find('='));
        if (optionName == "--unmatched-dir") valueOption = &unmatchedDir;
        else if (optionName == "--stats-out") valueOption = &statsOut;
        else if (optionName == "--win-tolerance") valueOption = &winToleranceText;
        if (valueOption) {
            if (arg.size() > optionName.size()) {
                *valueOption = arg.substr(optionName.size() + 1);
            }
            else if (i + 1 < argc) {
                *valueOption = argv[++i];
            }
            else {
                cerr << "Error: " << optionName << " needs a value" << endl;
                displayUsage(argv[0]);
                return INVALID_INPUT_ERROR;
            }
            if ((*valueOption)->empty()) {
                cerr << "Error: " << optionName << " needs a value" << endl;
                displayUsage(argv[0]);
                return INVALID_INPUT_ERROR;
            }
            continue;
        }

        if (arg == "--compare-stats") {
            compareStats = true;
        }
        else if (arg == "--version") {
            cout << palvalidator::Version::getAboutString() << endl;
            return SUCCESS;
        }
        else if (arg == "-h" || arg == "--help") {
            showHelp = true;
            break;
        }
        else if (arg.length() > 0 && arg[0] == '-') {
            cerr << "Error: Unknown option: " << arg << endl;
            displayUsage(argv[0]);
            return INVALID_INPUT_ERROR;
        }
        else {
            // Positional arguments: file1, then file2
            if (file1Path.empty()) {
                file1Path = arg;
            }
            else if (file2Path.empty()) {
                file2Path = arg;
            }
            else {
                cerr << "Error: Too many arguments provided" << endl;
                displayUsage(argv[0]);
                return INVALID_INPUT_ERROR;
            }
        }
    }
    
    if (showHelp) {
        displayUsage(argv[0]);
        return SUCCESS;
    }

    // --win-tolerance and --stats-out belong to --compare-stats.
    for (const auto& [given, name] : {pair<bool, const char*>{winToleranceText.has_value(), "--win-tolerance"},
                                      {statsOut.has_value(), "--stats-out"}}) {
        if (given && !compareStats) {
            cerr << "Error: " << name << " needs --compare-stats" << endl;
            displayUsage(argv[0]);
            return INVALID_INPUT_ERROR;
        }
    }

    decimal7 winTolerance(0);
    if (winToleranceText) {
        const string& t = *winToleranceText;
        const bool wellFormed = t.find_first_not_of("0123456789.") == string::npos &&
                                count(t.begin(), t.end(), '.') <= 1 && t != ".";
        if (!wellFormed) {
            cerr << "Error: --win-tolerance must be a number of percentage points, 0 or more: " << t << endl;
            displayUsage(argv[0]);
            return INVALID_INPUT_ERROR;
        }
        winTolerance = decimal7(t);
    }
    
    // -----------------------------------------------------------------------
    // Resolve file paths
    //
    // When both paths are supplied on the command line they are used as-is.
    // When only the first is, it is used as-is and the user is asked whether
    // the second file is in the same directory: if yes, only its file name is
    // asked for; if no, its full path.
    // With neither, the user is first asked whether the two files share
    // a common directory (the most common scenario).  If yes, the directory is
    // collected once and prepended to each filename; if no, each full path is
    // collected independently.
    // -----------------------------------------------------------------------

    filesystem::path filePath1, filePath2;

    if (!file1Path.empty() && !file2Path.empty()) {
        // Both paths provided on the command line – use them directly.
        filePath1 = filesystem::path(file1Path);
        filePath2 = filesystem::path(file2Path);
    }
    else if (!file1Path.empty()) {
        // Only the first path provided: keep it, and ask only for the second.
        filePath1 = filesystem::path(file1Path);

        if (getUserYesNo("Is the second PAL IR file in the same directory as " + file1Path + "?")) {
            string fname2 = getUserInput("Enter the filename of the second PAL IR file");
            if (fname2.empty()) {
                cerr << "Error: Second filename cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }
            filePath2 = filePath1.parent_path() / filesystem::path(fname2);
        }
        else {
            file2Path = getUserInput("Enter the full path to the second PAL IR file");
            if (file2Path.empty()) {
                cerr << "Error: Second file path cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }
            filePath2 = filesystem::path(file2Path);
        }
    }
    else {
        // Neither path provided: ask about a shared directory first.
        bool sameDirectory = getUserYesNo("Are both PAL IR files in the same directory?");

        if (sameDirectory) {
            string sharedDir = getUserInput("Enter the directory containing both files");
            if (sharedDir.empty()) {
                cerr << "Error: Directory path cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }

            // Validate the directory exists up front so we can give a clear error.
            if (!filesystem::exists(sharedDir) || !filesystem::is_directory(sharedDir)) {
                cerr << "Error: Directory does not exist or is not a directory: " << sharedDir << endl;
                return FILE_SYSTEM_ERROR;
            }

            string fname1 = getUserInput("Enter the filename of the first PAL IR file");

            if (fname1.empty()) {
                cerr << "Error: First filename cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }

            string fname2 = getUserInput("Enter the filename of the second PAL IR file");

            if (fname2.empty()) {
                cerr << "Error: Second filename cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }

            filePath1 = resolveFilePath(sharedDir, fname1);
            filePath2 = resolveFilePath(sharedDir, fname2);
        }
        else {
            // Files are in different directories – collect each full path separately.
            file1Path = getUserInput("Enter the full path to the first PAL IR file");
            if (file1Path.empty()) {
                cerr << "Error: First file path cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }

            file2Path = getUserInput("Enter the full path to the second PAL IR file");
            if (file2Path.empty()) {
                cerr << "Error: Second file path cannot be empty" << endl;
                return INVALID_INPUT_ERROR;
            }

            filePath1 = filesystem::path(file1Path);
            filePath2 = filesystem::path(file2Path);
        }
    }

    try {
        
        // Validate input files
        if (!validateInputFile(filePath1)) {
            return FILE_SYSTEM_ERROR;
        }
        
        if (!validateInputFile(filePath2)) {
            return FILE_SYSTEM_ERROR;
        }
        
        // Parse both files
        auto system1 = parsePatternFile(filePath1);
        if (!system1) {
            return PARSING_ERROR;
        }
        
        auto system2 = parsePatternFile(filePath2);
        if (!system2) {
            return PARSING_ERROR;
        }
        
        // Compare the pattern systems
        const auto result = palfilecompare::comparePatterns(palfilecompare::patternsOf(*system1),
                                                            palfilecompare::patternsOf(*system2));
        palfilecompare::printComparisonReport(cout, result,
                                              filePath1.filename().string(),
                                              filePath2.filename().string());

        optional<palfilecompare::StatisticsComparison> stats;
        if (compareStats) {
            stats = palfilecompare::compareStatistics(result.pairs, winTolerance);
            palfilecompare::printStatisticsReport(cout, *stats);
        }

        // Output files. A file that cannot be written is a file system error.
        try {
            if (unmatchedDir) {
                const filesystem::path dir(*unmatchedDir);
                filesystem::create_directories(dir);
                cout << "\nUnmatched patterns:" << endl;
                for (const auto& [file, only, which] :
                     {tuple<const filesystem::path&, const vector<PALPatternPtr>&, const char*>{filePath1, result.onlyInFile1, "file1"},
                      {filePath2, result.onlyInFile2, "file2"}}) {
                    const filesystem::path out = dir / (file.stem().string() + "_" + which + "_only.txt");
                    const auto written = palfilecompare::writePatternFile(out, only);
                    cout << "  " << written.written << " patterns written to " << out.string() << endl;
                    if (written.fallback > 0) {
                        cerr << "Warning: " << written.fallback << " of the patterns in " << out.string()
                             << " could not be written in PAL's exact format (for example, conditions that do not"
                             << " form a chain) and were written in LogPalPattern's format, which the PAL parser"
                             << " also reads" << endl;
                    }
                }
            }

            if (stats && (statsOut || unmatchedDir)) {
                const filesystem::path out = statsOut ? filesystem::path(*statsOut)
                                                      : filesystem::path(*unmatchedDir) / "stats_differences.txt";
                ofstream file(out);
                if (!file) {
                    throw runtime_error("cannot write " + out.string());
                }
                palfilecompare::writeStatisticsDifferences(file, *stats);
                file.flush();
                if (!file) {
                    throw runtime_error("cannot write " + out.string());
                }
                cout << "\nStatistics differences: " << stats->differences.size()
                     << " disagreeing pairs written to " << out.string() << endl;
            }
        }
        catch (const exception& e) {
            cerr << "Error: " << e.what() << endl;
            return FILE_SYSTEM_ERROR;
        }

        cout << "\nComparison completed successfully!" << endl;
    }
    catch (const filesystem::filesystem_error& e) {
        cerr << "Error: File system error: " << e.what() << endl;
        return FILE_SYSTEM_ERROR;
    }
    catch (const exception& e) {
        cerr << "Error: Unexpected error: " << e.what() << endl;
        return PARSING_ERROR;
    }
    
    return SUCCESS;
}
