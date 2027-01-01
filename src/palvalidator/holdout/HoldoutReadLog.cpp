#include "HoldoutReadLog.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace palvalidator::holdout
{
  namespace
  {
    /// The number of columns of a row.
    constexpr std::size_t kColumns = 12;

    /// A bar's date or date-time as YYYYMMDDTHHMMSS, a date taken as its first or last second.
    std::string normalizedBar(const std::string& bar, bool endOfDay)
    {
      if (bar.size() == 8)
        return bar + (endOfDay ? "T235959" : "T000000");
      return bar;
    }

    std::vector<std::string> splitTabs(const std::string& line)
    {
      std::vector<std::string> fields;
      std::string field;
      std::istringstream in(line);
      while (std::getline(in, field, '\t'))
        fields.push_back(field);
      if (!line.empty() && line.back() == '\t')
        fields.emplace_back();
      return fields;
    }

    double parseDouble(const std::string& text, const std::string& where)
    {
      try
        {
          std::size_t used = 0;
          const double value = std::stod(text, &used);
          if (used == text.size())
            return value;
        }
      catch (const std::exception&)
        {
        }
      throw std::runtime_error(where + ": not a number: '" + text + "'");
    }

    std::size_t parseCount(const std::string& text, const std::string& where)
    {
      if (text.empty() || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; }))
        throw std::runtime_error(where + ": not a count: '" + text + "'");
      return static_cast<std::size_t>(std::stoull(text));
    }

    HoldoutRead parseRow(const std::string& line, const std::string& where)
    {
      const auto f = splitTabs(line);
      if (f.size() != kColumns)
        throw std::runtime_error(where + ": expected " + std::to_string(kColumns) + " tab-separated columns, found " +
                                 std::to_string(f.size()));
      std::optional<double> pValue;
      if (f[8] != "-")
        pValue = parseDouble(f[8], where);
      return HoldoutRead(f[0], f[1], f[2], f[3], f[4], f[5], parseCount(f[6], where), parseCount(f[7], where), pValue,
                         parseDouble(f[9], where), parseDouble(f[10], where), f[11]);
    }
  }

  HoldoutRead::HoldoutRead(std::string time, std::string symbol, std::string dataContentHash, std::string first,
                           std::string last, std::string patternsHash, std::size_t patternCount,
                           std::size_t tradeCount, std::optional<double> pValue, double annualizedReturn,
                           double hurdle, std::string verdict)
    : mTime(std::move(time)),
      mSymbol(std::move(symbol)),
      mDataContentHash(std::move(dataContentHash)),
      mFirst(std::move(first)),
      mLast(std::move(last)),
      mPatternsHash(std::move(patternsHash)),
      mPatternCount(patternCount),
      mTradeCount(tradeCount),
      mPValue(pValue),
      mAnnualizedReturn(annualizedReturn),
      mHurdle(hurdle),
      mVerdict(std::move(verdict))
  {
  }

  bool HoldoutRead::overlaps(const std::string& symbol, const std::string& first, const std::string& last) const
  {
    if (symbol != mSymbol)
      return false;
    return normalizedBar(mFirst, false) <= normalizedBar(last, true) &&
           normalizedBar(first, false) <= normalizedBar(mLast, true);
  }

  const char* const HoldoutReadLog::kHeader =
      "# time\tsymbol\tdata_hash\tfirst\tlast\tpatterns_hash\tpatterns\ttrades\tp_value\tannualized_return\thurdle\tverdict";

  HoldoutReadLog::HoldoutReadLog(std::filesystem::path file)
    : mFile(std::move(file))
  {
  }

  std::vector<HoldoutRead> HoldoutReadLog::findEarlierReads(const std::string& symbol, const std::string& first,
                                                            const std::string& last) const
  {
    std::vector<HoldoutRead> reads;
    if (!std::filesystem::exists(mFile))
      return reads;
    std::ifstream in(mFile);
    if (!in)
      throw std::runtime_error("cannot read the holdout read log " + mFile.string());
    std::string line;
    std::size_t lineNumber = 0;
    while (std::getline(in, line))
      {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r')
          line.pop_back();
        if (line.empty() || line.front() == '#')
          continue;
        HoldoutRead read = parseRow(line, mFile.string() + ", line " + std::to_string(lineNumber));
        if (read.overlaps(symbol, first, last))
          reads.push_back(std::move(read));
      }
    return reads;
  }

  void HoldoutReadLog::record(const HoldoutRead& read) const
  {
    const bool isNew = !std::filesystem::exists(mFile);
    std::ofstream out(mFile, std::ios::app);
    if (!out)
      throw std::runtime_error("cannot write the holdout read log " + mFile.string());
    if (isNew)
      out << kHeader << "\n";
    out << std::setprecision(10);
    out << read.getTime() << '\t' << read.getSymbol() << '\t' << read.getDataContentHash() << '\t' << read.getFirst()
        << '\t' << read.getLast() << '\t' << read.getPatternsHash() << '\t' << read.getPatternCount() << '\t'
        << read.getTradeCount() << '\t';
    if (read.getPValue())
      out << *read.getPValue();
    else
      out << '-';
    out << '\t' << read.getAnnualizedReturn() << '\t' << read.getHurdle() << '\t' << read.getVerdict() << "\n";
    if (!out)
      throw std::runtime_error("cannot write the holdout read log " + mFile.string());
  }

  std::string fnv1a64Hex(const std::string& text)
  {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (unsigned char c : text)
      {
        hash ^= c;
        hash *= 0x100000001b3ull;
      }
    std::ostringstream os;
    os << std::hex << std::setw(16) << std::setfill('0') << hash;
    return os.str();
  }

  std::string patternSetHash(std::vector<std::string> patternTexts)
  {
    std::sort(patternTexts.begin(), patternTexts.end());
    std::string joined;
    for (const auto& text : patternTexts)
      {
        joined += text;
        joined += '\n';
      }
    return fnv1a64Hex(joined);
  }

  std::string localTimeNow()
  {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    std::ostringstream os;
    os << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
    return os.str();
  }
}
