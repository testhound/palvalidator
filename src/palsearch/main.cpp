// palsearch: the PAL replacement pattern search (docs/pal-replacement/DESIGN.md).
//
// All the work is in libs/palsearch (SearchCommandLine); this file only maps errors to exit codes.

#include <exception>
#include <iostream>
#include <string>
#include <vector>

#include "SearchCommandLine.h"

int main(int argc, char** argv)
{
  using namespace mkc_palsearch;
  try
    {
      const SearchCommand command = parseSearchCommandLine(std::vector<std::string>(argv + 1, argv + argc));
      if (command.help)
        {
          std::cout << searchUsage();
          return 0;
        }
      runSearchCommand(command, std::cout);
      return 0;
    }
  catch (const CommandLineError& e)
    {
      std::cerr << "palsearch: " << e.what() << "\n\n" << searchUsage();
      return 2;
    }
  catch (const std::exception& e)
    {
      std::cerr << "palsearch: " << e.what() << "\n";
      return 1;
    }
}
