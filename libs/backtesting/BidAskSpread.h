#ifndef __BID_ASK_SPREAD_H
#define __BID_ASK_SPREAD_H 1

#include <cmath>
#include <stdexcept>
#include <algorithm>
#include <numeric>
#include <vector>
#include <deque>
#include <limits>
#include <optional>
#include "TimeSeries.h"
#include "decimal_math.h"
#include "DecimalConstants.h"
#include "number.h"

namespace mkc_timeseries
{
    /**
     * @class CorwinSchultzSpreadCalculator
     * @brief Implements the Corwin and Schultz (2012) bid-ask spread estimator.
     *
     * @details
     * This class provides static methods to calculate the estimated bid-ask spread
     * using only the high and low prices from consecutive time series entries. The
     * implementation is based on the research paper:
     *
     * **"A Simple Way to Estimate Bid-Ask Spreads from Daily High and Low Prices"**
     * by Shane A. Corwin and Paul Schultz, The Journal of Finance, 2012.
     *
     * **Core Idea of the Algorithm:**
     * The estimator is founded on the principle that the observed high-low price range
     * for a security consists of two components: one from its fundamental price volatility
     * and another from the bid-ask spread. The key insight is that the volatility
     * component scales with the length of the observation period, while the spread
     * component does not.
     *
     * By comparing the squared log-ratio of high-to-low prices over a two-day period (`gamma`)
     * with the sum of squared log-ratios of two individual one-day periods (`beta`),
     * the algorithm can isolate and solve for the spread.
     *
     * For future maintenance, refer to the original paper for the detailed derivation
     * of the formulas for `alpha`, `beta`, `gamma`, and the final spread `S`.
     *
     * @tparam Decimal The numeric type for price data (e.g., double, float).
     * @tparam LookupPolicy The lookup policy used by the OHLCTimeSeries, required for template matching.
     */
    template <class Decimal, class LookupPolicy = mkc_timeseries::LogNLookupPolicy<Decimal>>
    class CorwinSchultzSpreadCalculator
    {
    private:
        // Static constant for the denominator used in alpha calculation: 3 - 2*sqrt(2)
        static const Decimal ALPHA_DENOMINATOR;
        
    public:
        // SECTION: Proportional (Percentage) Spread Calculation
      enum class NegativePolicy { ClampToZero, Skip, Epsilon };

        /**
         * @brief Calculates the proportional (percentage) bid-ask spread for a single two-day period.
         *
         * The calculation is performed for the period covering `date_t1` and the
         * immediately preceding entry in the time series. The result is a decimal ratio (e.g., 0.01 for 1%).
         *
         * @param series The OHLC time series containing the price data.
         * @param date_t1 The ptime for the second day (day t+1) of the two-day estimation period.
         * @return The estimated proportional spread. Can be negative in volatile conditions.
         * @throws std::runtime_error if data for the required two consecutive days cannot be found.
         */
        static Decimal calculateProportionalSpread(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
                                                   const boost::posix_time::ptime& date_t1)
        {
            try
            {
                const auto entry_t1 = series.getTimeSeriesEntry(date_t1, 0);
                const auto entry_t0 = series.getTimeSeriesEntry(date_t1, 1);

                return calculateProportionalSpread(entry_t0, entry_t1);
            }
            catch (const TimeSeriesException& e)
            {
                throw std::runtime_error(
                    "CorwinSchultzSpreadCalculator: Could not find data for the two consecutive periods ending on " +
                    boost::posix_time::to_simple_string(date_t1) + ". Original error: " + e.what());
            }
        }

        /**
         * @brief Calculates the proportional (percentage) bid-ask spread from two consecutive OHLC entries.
         *
         * This overload allows direct calculation if you have already fetched the entries.
         * The result is a decimal ratio (e.g., 0.01 for 1%).
         *
         * @param entry_t0 The OHLC entry for the first day (day t).
         * @param entry_t1 The OHLC entry for the second day (day t+1).
         * @return The estimated proportional spread.
         */
        static Decimal calculateProportionalSpread(const OHLCTimeSeriesEntry<Decimal>& entry_t0,
                                                   const OHLCTimeSeriesEntry<Decimal>& entry_t1)
        {
            // This is the core calculation logic from the paper.
            // The goal is to isolate the spread component from the volatility component
            // by comparing the price range over different time intervals.

            // Frequently used constants for better readability
            const Decimal zero = DecimalConstants<Decimal>::DecimalZero;
            const Decimal one = DecimalConstants<Decimal>::DecimalOne;
            const Decimal two = DecimalConstants<Decimal>::DecimalTwo;

            Decimal H0 = entry_t0.getHighValue();
            Decimal L0 = entry_t0.getLowValue();
            Decimal H1 = entry_t1.getHighValue();
            Decimal L1 = entry_t1.getLowValue();

            if (L0 <= zero || L1 <= zero)
            {
                throw std::domain_error("CorwinSchultzSpreadCalculator: Low price cannot be zero or negative.");
            }

            // Determine the highest high and lowest low over the combined two-day period.
            Decimal H_two_day = std::max(H0, H1);
            Decimal L_two_day = std::min(L0, L1);
            
            // --- Step 1: Calculate Beta (β) ---
            // Beta represents the sum of the squared "apparent" volatility for two
            // individual one-day periods. Each day's High-Low range contains both true
            // volatility and the bid-ask spread. Therefore, beta captures the effect
            // of two days of volatility PLUS two instances of the spread.
            // Formula: beta = [ln(H0/L0)]^2 + [ln(H1/L1)]^2
            Decimal log_ratio_t0 = std::log(H0 / L0);
            Decimal log_ratio_t1 = std::log(H1 / L1);
            Decimal beta = std::pow(log_ratio_t0, 2) + std::pow(log_ratio_t1, 2);

            // --- Step 2: Calculate Gamma (γ) ---
            // Gamma represents the squared "apparent" volatility over a single two-day
            // period. It captures the same two days of true volatility as beta, but because
            // it's a single continuous range (from the highest high to the lowest low),
            // it only captures ONE instance of the bid-ask spread.
            // Formula: gamma = [ln(H_two_day/L_two_day)]^2
            Decimal gamma = std::pow(std::log(H_two_day / L_two_day), 2);

            // --- Step 3: Solve for Alpha (α) ---
            // The difference between beta and gamma is the key to isolating the spread.
            // Alpha is an intermediate variable derived by solving the system of equations
            // for the spread. A negative gamma term in the formula reflects that a larger
            // two-day range (higher gamma) implies a smaller spread, all else being equal.
            // Formula: alpha = (sqrt(2*beta) - sqrt(beta)) / (3 - 2*sqrt(2)) - sqrt(gamma / (3 - 2*sqrt(2)))
            if (ALPHA_DENOMINATOR <= zero) {
                 throw std::runtime_error("CorwinSchultzSpreadCalculator: Internal math error, alpha denominator is non-positive.");
            }
            
            Decimal term_beta = std::sqrt(beta);
            Decimal term_2beta = std::sqrt(two * beta);

            Decimal first_term = (term_2beta - term_beta) / ALPHA_DENOMINATOR;
            Decimal second_term = zero;
            // The term under the square root can be negative if gamma is very large,
            // indicating high volatility that swamps the spread effect. This leads to a negative spread estimate.
            if ((gamma / ALPHA_DENOMINATOR) >= zero)
            {
                 second_term = std::sqrt(gamma / ALPHA_DENOMINATOR);
            }
            Decimal alpha = first_term - second_term;

            // --- Step 4: Calculate the Spread (S) ---
            // This final step converts the isolated alpha component back into a proportional spread percentage.
            // Formula: S = (2 * (e^alpha - 1)) / (1 + e^alpha)
            Decimal exp_alpha = std::exp(alpha);
            Decimal spread = (two * (exp_alpha - one)) / (one + exp_alpha);

            return spread;
        }

      /**
       * @brief Calculates the average proportional bid-ask spread over an entire time series.
       *
       * This method iterates through all overlapping two-day periods, calculates the
       * proportional spread for each, and returns the average. Negative spreads are floored at zero.
       *
       * @param series The OHLC time series to analyze.
       * @return The average proportional spread.
       */
      static Decimal calculateAverageProportionalSpread(const OHLCTimeSeries<Decimal, LookupPolicy>& series)
      {
	auto spreads = calculateProportionalSpreadsVector(series);
	if (spreads.empty())
	  {
	    return DecimalConstants<Decimal>::DecimalZero;
	  }
            
	Decimal sum = std::accumulate(spreads.begin(), spreads.end(), DecimalConstants<Decimal>::DecimalZero);
	return sum / spreads.size();
      }

      /**
       * @brief Calculates a vector of proportional bid-ask spreads for all overlapping (t-1, t) pairs.
       *
       * By default, negative per-pair estimates are clamped to zero (legacy behavior).
       * - Use NegativePolicy::Skip to drop negative pairs from the output vector.
       * - Use NegativePolicy::Epsilon to replace negative/invalid with a tiny positive ε:
       *     ε = max(1e-8, tick / Close_t)
       *   (keeps the vector length stable without piling zeros; units consistent with proportional spreads)
       *
       * @param series The OHLC time series to analyze.
       * @param tick   Dollar tick size of the instrument (e.g., 0.01 for U.S. stocks). Only used for Epsilon.
       * @param negPolicy Handling of negative per-pair estimates. Default: ClampToZero (backward compatible).
       * @return A std::vector<Decimal> of proportional spreads, length ≤ n-1.
       */
      static std::vector<Decimal>
      calculateProportionalSpreadsVector(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
					 const Decimal& tick = DecimalConstants<Decimal>::DecimalZero,
					 NegativePolicy negPolicy = NegativePolicy::ClampToZero,
					 unsigned int window_len = 20)
      {
	std::vector<Decimal> spreads;
	const std::size_t n = series.getNumEntries();
	if (n < 2) {
	  return spreads;
	}

	// Guard silly windows (treat 0/1 as "no smoothing": i.e., emit on each pair as available)
	if (window_len == 0) window_len = 1;

	spreads.reserve(n - 1);

	// Constants
	const Decimal zero = DecimalConstants<Decimal>::DecimalZero;
	const Decimal one  = DecimalConstants<Decimal>::DecimalOne;
	const Decimal two  = DecimalConstants<Decimal>::DecimalTwo;

	// alpha denominator: (3 - 2*sqrt(2)) as Decimal
	static const Decimal SQRT2 = DEC_NAMESPACE::sqrt(two);
	static const Decimal ALPHA_DEN = (Decimal(3) - two * SQRT2);

	// Epsilon helpers (scale-aware; falls back to 1e-8)
	auto epsMin = []() -> Decimal {
	  return Decimal(1) / Decimal(100000000); // 1e-8
	};
	auto epsFromTick = [&](const Decimal& close_t) -> Decimal {
	  if (tick > zero && close_t > zero) {
	    Decimal e = tick / close_t;               // proportional epsilon
	    return (e > epsMin()) ? e : epsMin();
	  }
	  return epsMin();
	};

	// Rolling buffers/sums for beta and gamma
	std::deque<Decimal> beta_q;
	std::deque<Decimal> gamma_q;
	Decimal beta_sum  = zero;
	Decimal gamma_sum = zero;

	// Iterate consecutive pairs (t-1, t)
	auto it_prev = series.beginSortedAccess();
	auto it_curr = it_prev;
	++it_curr;

	for (; it_curr != series.endSortedAccess(); ++it_curr, ++it_prev)
	  {
	    const auto& e0 = *it_prev;
	    const auto& e1 = *it_curr;

	    // Extract prices as Decimals
	    const Decimal H0 = e0.getHighValue();
	    const Decimal L0 = e0.getLowValue();
	    const Decimal H1 = e1.getHighValue();
	    const Decimal L1 = e1.getLowValue();
	    const Decimal C1 = e1.getCloseValue(); // for epsilon scaling only

	    // Basic validity (strictly positive lows/highs)
	    if (L0 <= zero || L1 <= zero || H0 <= zero || H1 <= zero) {
	      // Keep vector length behavior consistent with legacy: emit 0 per pair
	      spreads.push_back(zero);
	      continue;
	    }

	    // Per Corwin–Schultz:
	    // beta_t = [ln(H0/L0)]^2 + [ln(H1/L1)]^2
	    // gamma_t = [ln(max(H0, H1)/min(L0, L1))]^2
	    const Decimal lnH0L0 = DEC_NAMESPACE::log(H0 / L0);
	    const Decimal lnH1L1 = DEC_NAMESPACE::log(H1 / L1);

	    const Decimal maxH = (H0 > H1) ? H0 : H1;
	    const Decimal minL = (L0 < L1) ? L0 : L1;
	    const Decimal lnRange2 = DEC_NAMESPACE::log(maxH / minL);

	    const Decimal beta_t  = lnH0L0 * lnH0L0 + lnH1L1 * lnH1L1;
	    const Decimal gamma_t = lnRange2 * lnRange2;

	    // Push into rolling window
	    beta_q.push_back(beta_t);
	    gamma_q.push_back(gamma_t);
	    beta_sum  += beta_t;
	    gamma_sum += gamma_t;

	    if (beta_q.size() > window_len) {
	      beta_sum  -= beta_q.front();  beta_q.pop_front();
	      gamma_sum -= gamma_q.front(); gamma_q.pop_front();
	    }

	    // Compute smoothed means (use whatever is available until the window fills)
	    const Decimal w = static_cast<Decimal>(beta_q.size());
	    const Decimal beta_bar  = beta_sum  / w;
	    const Decimal gamma_bar = gamma_sum / w;

	    // alpha = (sqrt(2*beta_bar) - sqrt(beta_bar)) / (3 - 2*sqrt(2)) - sqrt(gamma_bar / (3 - 2*sqrt(2)))
	    // Use DEC_NAMESPACE math to stay in Decimal domain
	    // Guard tiny negatives from rounding with max(zero, ·) before sqrt
	    const Decimal term_beta  = (Decimal)DEC_NAMESPACE::sqrt((two * beta_bar > zero) ? two * beta_bar : zero)
	      - (Decimal)DEC_NAMESPACE::sqrt((beta_bar > zero) ? beta_bar : zero);
	    const Decimal term_gamma = (Decimal)DEC_NAMESPACE::sqrt((gamma_bar > zero) ? (gamma_bar / ALPHA_DEN) : zero);
	    const Decimal alpha      = (ALPHA_DEN != zero) ? (term_beta / ALPHA_DEN - term_gamma) : zero;

	    // S = 2 * (e^alpha - 1) / (1 + e^alpha)  == 2 * tanh(alpha/2)
	    // Compute in a numerically friendly way in Decimal domain
	    const Decimal exp_a = DEC_NAMESPACE::exp(alpha);
	    Decimal S = zero;
	    if (exp_a + one != zero) {
	      S = (two * (exp_a - one)) / (exp_a + one);
	    } else {
	      // Pathological only if exp_a == -1 (impossible here), fall back
	      S = zero;
	    }

	    // Handle negatives and near-zeros per policy
	    if (S <= zero) {
	      if (negPolicy == NegativePolicy::Skip) {
		continue; // drop this observation
	      } else if (negPolicy == NegativePolicy::Epsilon) {
		spreads.push_back(epsFromTick(C1));
	      } else { // ClampToZero
		spreads.push_back(zero);
	      }
	    } else {
	      // Optional tiny-floor to avoid exact zeros if Epsilon is requested
	      if (negPolicy == NegativePolicy::Epsilon && S < epsMin()) {
		spreads.push_back(epsFromTick(C1));
	      } else {
		spreads.push_back(S);
	      }
	    }
	  }

	return spreads;
      }

      // SECTION: Dollar Spread Calculation

        /**
         * @brief Calculates the estimated dollar bid-ask spread for a single two-day period.
         *
         * This is computed as the proportional spread multiplied by the closing price of the second day.
         *
         * @param series The OHLC time series containing the price data.
         * @param date_t1 The ptime for the second day (day t+1) of the two-day estimation period.
         * @return The estimated dollar spread.
         */
        static Decimal calculateDollarSpread(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
                                             const boost::posix_time::ptime& date_t1)
        {
            const auto entry_t1 = series.getTimeSeriesEntry(date_t1, 0);
            const auto entry_t0 = series.getTimeSeriesEntry(date_t1, 1);

            return calculateDollarSpread(entry_t0, entry_t1);
        }

        /**
         * @brief Calculates the estimated dollar bid-ask spread from two consecutive OHLC entries.
         *
         * @param entry_t0 The OHLC entry for the first day (day t).
         * @param entry_t1 The OHLC entry for the second day (day t+1).
         * @return The estimated dollar spread.
         */
        static Decimal calculateDollarSpread(const OHLCTimeSeriesEntry<Decimal>& entry_t0,
                                             const OHLCTimeSeriesEntry<Decimal>& entry_t1)
        {
            Decimal proportionalSpread = calculateProportionalSpread(entry_t0, entry_t1);
            return proportionalSpread * entry_t1.getCloseValue();
        }

        /**
         * @brief Calculates the average dollar bid-ask spread over an entire time series.
         *
         * @param series The OHLC time series to analyze.
         * @return The average dollar spread.
         */
        static Decimal calculateAverageDollarSpread(const OHLCTimeSeries<Decimal, LookupPolicy>& series)
        {
            auto spreads = calculateDollarSpreadsVector(series);
            if (spreads.empty())
            {
                return DecimalConstants<Decimal>::DecimalZero;
            }

            Decimal sum = std::accumulate(spreads.begin(), spreads.end(), DecimalConstants<Decimal>::DecimalZero);
            return sum / spreads.size();
        }

        /**
         * @brief Calculates a vector of dollar bid-ask spreads for all overlapping periods.
         *
         * @param series The OHLC time series to analyze.
         * @return A std::vector<Decimal> containing the estimated dollar spread for each period.
         */
        static std::vector<Decimal> calculateDollarSpreadsVector(const OHLCTimeSeries<Decimal, LookupPolicy>& series)
        {
            std::vector<Decimal> spreads;
            if (series.getNumEntries() < 2)
            {
                return spreads;
            }
            spreads.reserve(series.getNumEntries() - 1);

            auto it = series.beginSortedAccess();
            auto prev_it = it;
            it++;

            for (; it != series.endSortedAccess(); ++it, ++prev_it)
            {
                try
                {
                    Decimal spread = calculateDollarSpread(*prev_it, *it);
                    spreads.push_back(std::max(DecimalConstants<Decimal>::DecimalZero, spread));
                }
                catch (const std::domain_error& e)
                {
                     std::cerr << "Warning: Skipping a period in vector calculation due to math error: " << e.what() << std::endl;
                }
            }
            return spreads;
        }
    };

    // Definition of static constant for alpha denominator: 3 - 2*sqrt(2) ≈ 0.171572875
    template <class Decimal, class LookupPolicy>
    const Decimal CorwinSchultzSpreadCalculator<Decimal, LookupPolicy>::ALPHA_DENOMINATOR =
        DecimalConstants<Decimal>::DecimalThree - DecimalConstants<Decimal>::DecimalTwo * DecimalSqrtConstants<Decimal>::getSqrt(2);

  /**
   * @class OhlcPriceVectors
   * @brief The open, high, low and close prices of a time series as vectors of double.
   *
   * @details
   * The spread estimators work on products of log returns, which for liquid ETFs are of
   * order 1e-8 to 1e-12. A fixed-point Decimal with 8 places (num::DefaultNumber) rounds
   * these to zero, so the estimators compute in double. This class extracts the prices
   * once, in time order. A price that is not strictly positive is stored as NaN, which the
   * estimators treat as missing, as the reference implementation does.
   *
   * @param series The OHLC time series whose prices are extracted.
   */
  class OhlcPriceVectors
  {
  public:
    /**
     * @brief Extracts the prices of a time series.
     * @param series The OHLC time series, any Decimal type convertible by num::to_double.
     */
    template <class Decimal, class LookupPolicy>
    explicit OhlcPriceVectors(const OHLCTimeSeries<Decimal, LookupPolicy>& series)
    {
      const std::size_t n = series.getNumEntries();
      mOpen.reserve(n);
      mHigh.reserve(n);
      mLow.reserve(n);
      mClose.reserve(n);
      for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
        {
          mOpen.push_back(positiveOrNaN(num::to_double(it->getOpenValue())));
          mHigh.push_back(positiveOrNaN(num::to_double(it->getHighValue())));
          mLow.push_back(positiveOrNaN(num::to_double(it->getLowValue())));
          mClose.push_back(positiveOrNaN(num::to_double(it->getCloseValue())));
        }
    }

    /**
     * @brief Builds the vectors from prices already in double.
     * @param open Open prices in ascending time order.
     * @param high High prices, same length.
     * @param low Low prices, same length.
     * @param close Close prices, same length.
     * @throws std::invalid_argument if the lengths differ.
     */
    OhlcPriceVectors(std::vector<double> open, std::vector<double> high,
                     std::vector<double> low, std::vector<double> close)
      : mOpen(std::move(open)), mHigh(std::move(high)), mLow(std::move(low)), mClose(std::move(close))
    {
      if (mHigh.size() != mOpen.size() || mLow.size() != mOpen.size() || mClose.size() != mOpen.size())
        throw std::invalid_argument("OhlcPriceVectors: open, high, low and close must have the same length");
    }

    /** @brief @return The open prices. */
    const std::vector<double>& getOpen() const { return mOpen; }
    /** @brief @return The high prices. */
    const std::vector<double>& getHigh() const { return mHigh; }
    /** @brief @return The low prices. */
    const std::vector<double>& getLow() const { return mLow; }
    /** @brief @return The close prices. */
    const std::vector<double>& getClose() const { return mClose; }
    /** @brief @return The number of bars. */
    std::size_t size() const { return mOpen.size(); }

  private:
    static double positiveOrNaN(double x)
    {
      return x > 0.0 ? x : std::numeric_limits<double>::quiet_NaN();
    }

    std::vector<double> mOpen;
    std::vector<double> mHigh;
    std::vector<double> mLow;
    std::vector<double> mClose;
  };

  /**
   * @class EdgeSpreadEstimator
   * @brief The EDGE bid-ask spread estimator of Ardia, Guidotti and Kroencke (2024), in double.
   *
   * @details
   * "Efficient estimation of bid-ask spreads from open, high, low, and close prices",
   * Journal of Financial Economics 161 (2024), https://doi.org/10.1016/j.jfineco.2024.103916.
   *
   * This follows the authors' reference implementation and pseudocode
   * (https://github.com/eguidotti/bidask, MIT License, Copyright (c) 2024 Emanuele Guidotti)
   * step for step, including its handling of missing prices (NaN), so the results agree with
   * the reference to floating-point precision. libs/backtesting/test/BidAskSpreadReferenceTest.cpp
   * checks that against values produced by the reference Python package.
   *
   * A window of n bars gives n-1 consecutive-bar pairs. An estimate is missing (std::nullopt)
   * when the window has fewer than 3 bars, fewer than two pairs with tau = 1, or no open or
   * close strictly inside the bar range (po = 0 or pc = 0). Unless sign is true the result is
   * sqrt(|s^2|), so a negative squared spread is reported as a positive spread; with sign true
   * it is returned with the sign of s^2.
   *
   * The class has only static methods.
   */
  class EdgeSpreadEstimator
  {
  public:
    /**
     * @brief Estimates the proportional spread over every bar of the input.
     * @param prices The prices in ascending time order.
     * @param sign Whether to return a signed estimate (negative when s^2 < 0).
     * @return The spread (0.01 is 1%), or std::nullopt when it cannot be estimated.
     */
    static std::optional<double> estimate(const OhlcPriceVectors& prices, bool sign = false)
    {
      const LogPrices lp(prices);
      return estimateRange(lp, 0, prices.size(), sign);
    }

    /**
     * @brief Estimates the spread over each rolling window of width bars.
     * @param prices The prices in ascending time order.
     * @param width The number of bars in each window (the reference's width).
     * @param sign Whether to return signed estimates.
     * @return One entry per bar: the estimate for the window ending at that bar, or
     *         std::nullopt for the first width-1 bars and for windows with no estimate.
     * @throws std::invalid_argument if width is zero.
     */
    static std::vector<std::optional<double>>
    rolling(const OhlcPriceVectors& prices, std::size_t width, bool sign = false)
    {
      if (width == 0)
        throw std::invalid_argument("EdgeSpreadEstimator::rolling: width must be positive");
      const LogPrices lp(prices);
      std::vector<std::optional<double>> out(prices.size());
      for (std::size_t last = width; last <= prices.size(); ++last)
        out[last - 1] = estimateRange(lp, last - width, last, sign);
      return out;
    }

  private:
    /** Log prices and mid-range m = (h + l) / 2. */
    class LogPrices
    {
    public:
      explicit LogPrices(const OhlcPriceVectors& p)
      {
        const std::size_t n = p.size();
        mO.resize(n);
        mH.resize(n);
        mL.resize(n);
        mC.resize(n);
        mM.resize(n);
        for (std::size_t i = 0; i < n; ++i)
          {
            mO[i] = std::log(p.getOpen()[i]);
            mH[i] = std::log(p.getHigh()[i]);
            mL[i] = std::log(p.getLow()[i]);
            mC[i] = std::log(p.getClose()[i]);
            mM[i] = (mH[i] + mL[i]) / 2.0;
          }
      }

      std::vector<double> mO, mH, mL, mC, mM;
    };

    /** Mean over the non-missing entries (numpy nanmean); NaN when all are missing. */
    class NanMean
    {
    public:
      void add(double x)
      {
        if (!std::isnan(x))
          {
            mSum += x;
            ++mCount;
          }
      }
      double mean() const { return mCount ? mSum / static_cast<double>(mCount) : std::nan(""); }
      double sum() const { return mSum; }

    private:
      double mSum = 0.0;
      std::size_t mCount = 0;
    };

    /** Indicator a != b, missing when either is missing. */
    static double notEqual(double a, double b)
    {
      if (std::isnan(a) || std::isnan(b))
        return std::nan("");
      return a != b ? 1.0 : 0.0;
    }

    /** The estimate on bars [first, last). */
    static std::optional<double>
    estimateRange(const LogPrices& lp, std::size_t first, std::size_t last, bool sign)
    {
      if (last < first + 3)
        return std::nullopt;

      const std::size_t n = last - first - 1;   // number of pairs
      std::vector<double> r1(n), r2(n), r3(n), r4(n), r5(n), tau(n);
      NanMean mTau, mPo1, mPo2, mPc1, mPc2, mR1, mR3, mR5;
      double tauSum = 0.0;

      for (std::size_t k = 0; k < n; ++k)
        {
          const std::size_t i = first + k + 1;  // current bar; i - 1 is the previous bar
          const double o = lp.mO[i], h = lp.mH[i], l = lp.mL[i], m = lp.mM[i];
          const double h1 = lp.mH[i - 1], l1 = lp.mL[i - 1], c1 = lp.mC[i - 1], m1 = lp.mM[i - 1];

          r1[k] = m - o;
          r2[k] = o - m1;
          r3[k] = m - c1;
          r4[k] = c1 - m1;
          r5[k] = o - c1;

          tau[k] = (std::isnan(h) || std::isnan(l) || std::isnan(c1))
            ? std::nan("") : ((h != l || l != c1) ? 1.0 : 0.0);
          mTau.add(tau[k]);
          if (!std::isnan(tau[k]))
            tauSum += tau[k];
          mPo1.add(tau[k] * notEqual(o, h));
          mPo2.add(tau[k] * notEqual(o, l));
          mPc1.add(tau[k] * notEqual(c1, h1));
          mPc2.add(tau[k] * notEqual(c1, l1));
          mR1.add(r1[k]);
          mR3.add(r3[k]);
          mR5.add(r5[k]);
        }

      const double pt = mTau.mean();
      const double po = mPo1.mean() + mPo2.mean();
      const double pc = mPc1.mean() + mPc2.mean();
      if (tauSum < 2.0 || po == 0.0 || pc == 0.0)
        return std::nullopt;

      const double c1Mean = mR1.mean() / pt, c3Mean = mR3.mean() / pt, c5Mean = mR5.mean() / pt;
      NanMean mX1, mX2, mX11, mX22;
      for (std::size_t k = 0; k < n; ++k)
        {
          const double d1 = r1[k] - c1Mean * tau[k];
          const double d3 = r3[k] - c3Mean * tau[k];
          const double d5 = r5[k] - c5Mean * tau[k];
          const double x1 = -4.0 / po * d1 * r2[k] + -4.0 / pc * d3 * r4[k];
          const double x2 = -4.0 / po * d1 * r5[k] + -4.0 / pc * d5 * r4[k];
          mX1.add(x1);
          mX2.add(x2);
          mX11.add(x1 * x1);
          mX22.add(x2 * x2);
        }

      const double e1 = mX1.mean(), e2 = mX2.mean();
      const double v1 = mX11.mean() - e1 * e1;
      const double v2 = mX22.mean() - e2 * e2;
      const double vt = v1 + v2;
      const double s2 = vt > 0.0 ? (v2 * e1 + v1 * e2) / vt : (e1 + e2) / 2.0;
      if (std::isnan(s2))
        return std::nullopt;

      double s = std::sqrt(std::abs(s2));
      if (sign && s2 < 0.0)
        s = -s;
      return s;
    }
  };

  /**
   * @class CorwinSchultzEstimator
   * @brief The Corwin and Schultz (2012) high-low spread estimator, in double, as in the
   *        reference implementation.
   *
   * @details
   * "A Simple Way to Estimate Bid-Ask Spreads from Daily High and Low Prices", Journal of
   * Finance 67(2), 2012. This follows the CS function of the bidask package
   * (https://github.com/eguidotti/bidask, r/R/cs.R, MIT License, Copyright (c) 2024
   * Emanuele Guidotti), including the paper's overnight adjustment: when the previous close
   * lies outside the current bar's high-low range, the current high and low are shifted by
   * the gap before the two-bar range is taken.
   *
   * Each pair of consecutive bars gives a two-day estimate S. Over a window the estimate is
   * either the mean of the signed S (Variant::kSignedMean; its absolute value unless sign is
   * true), or the mean after negative S are set to zero (Variant::kFlooredMean, the paper's
   * monthly procedure). A window of n bars uses its n-1 pairs.
   *
   * The class has only static methods.
   */
  class CorwinSchultzEstimator
  {
  public:
    /** How two-day estimates are combined over a window. */
    enum class Variant { kSignedMean, kFlooredMean };

    /**
     * @brief The two-day estimate for each bar and its predecessor.
     * @param prices The prices in ascending time order.
     * @return One entry per bar; entry 0, and any entry with a missing price, is NaN.
     */
    static std::vector<double> twoDayEstimates(const OhlcPriceVectors& prices)
    {
      const std::size_t n = prices.size();
      std::vector<double> s(n, std::nan(""));
      const double k = 3.0 - 2.0 * std::sqrt(2.0);
      for (std::size_t i = 1; i < n; ++i)
        {
          const double h = std::log(prices.getHigh()[i]), l = std::log(prices.getLow()[i]);
          const double h1 = std::log(prices.getHigh()[i - 1]), l1 = std::log(prices.getLow()[i - 1]);
          const double c1 = std::log(prices.getClose()[i - 1]);
          // std::max and std::min do not propagate NaN, so check for missing prices first.
          if (std::isnan(h) || std::isnan(l) || std::isnan(h1) || std::isnan(l1) || std::isnan(c1))
            continue;
          const double gap = std::max(0.0, c1 - h) + std::min(0.0, c1 - l);
          const double ah = h + gap, al = l + gap;
          const double b = (h - l) * (h - l) + (h1 - l1) * (h1 - l1);
          const double g = (std::max(ah, h1) - std::min(al, l1)) * (std::max(ah, h1) - std::min(al, l1));
          const double a = (std::sqrt(2.0 * b) - std::sqrt(b)) / k - std::sqrt(g / k);
          s[i] = 2.0 * (std::exp(a) - 1.0) / (1.0 + std::exp(a));
        }
      return s;
    }

    /**
     * @brief Estimates the spread over every bar of the input.
     * @param prices The prices in ascending time order.
     * @param variant How the two-day estimates are combined.
     * @param sign For kSignedMean, whether to keep the sign of the mean.
     * @return The spread, or std::nullopt with fewer than 2 bars or a missing price.
     */
    static std::optional<double>
    estimate(const OhlcPriceVectors& prices, Variant variant, bool sign = false)
    {
      return combine(twoDayEstimates(prices), 1, prices.size(), variant, sign);
    }

    /**
     * @brief Estimates the spread over each rolling window of width bars.
     * @param prices The prices in ascending time order.
     * @param width The number of bars in each window.
     * @param variant How the two-day estimates are combined.
     * @param sign For kSignedMean, whether to keep the sign of the mean.
     * @return One entry per bar: the estimate for the window ending there, or std::nullopt.
     * @throws std::invalid_argument if width is less than 2.
     */
    static std::vector<std::optional<double>>
    rolling(const OhlcPriceVectors& prices, std::size_t width, Variant variant, bool sign = false)
    {
      if (width < 2)
        throw std::invalid_argument("CorwinSchultzEstimator::rolling: width must be at least 2");
      const std::vector<double> s = twoDayEstimates(prices);
      std::vector<std::optional<double>> out(prices.size());
      for (std::size_t last = width; last <= prices.size(); ++last)
        out[last - 1] = combine(s, last - width + 1, last, variant, sign);
      return out;
    }

  private:
    /** Mean of s over [first, last); missing if any value is missing, as in the reference. */
    static std::optional<double>
    combine(const std::vector<double>& s, std::size_t first, std::size_t last, Variant variant, bool sign)
    {
      if (last <= first)
        return std::nullopt;
      double sum = 0.0;
      for (std::size_t i = first; i < last; ++i)
        {
          if (std::isnan(s[i]))
            return std::nullopt;
          sum += (variant == Variant::kFlooredMean && s[i] < 0.0) ? 0.0 : s[i];
        }
      const double mean = sum / static_cast<double>(last - first);
      return (variant == Variant::kSignedMean && !sign) ? std::abs(mean) : mean;
    }
  };

  /**
   * @class EdgeSpreadCalculator
   * @brief Rolling EDGE spreads of an OHLC time series as Decimal values.
   *
   * @details
   * A thin wrapper over EdgeSpreadEstimator, which computes in double and follows the
   * reference implementation of Ardia, Guidotti and Kroencke (2024). See EdgeSpreadEstimator
   * for the estimator and its references.
   *
   * @tparam Decimal The numeric type of the returned spreads.
   * @tparam LookupPolicy The lookup policy of the OHLCTimeSeries.
   */
  template <class Decimal, class LookupPolicy = mkc_timeseries::LogNLookupPolicy<Decimal>>
  class EdgeSpreadCalculator
  {
  public:
    enum class NegativePolicy { ClampToZero, Skip, Epsilon };

    /**
     * @brief Calculates rolling proportional spreads using the EDGE method.
     *
     * @details
     * One value is returned for each window of window_len bars (window_len - 1 consecutive
     * pairs) that ends at a bar of the series and has an estimate; windows without an estimate
     * (see EdgeSpreadEstimator) are left out. Values are |s| unless sign is true. A value that
     * is not positive is handled by negPolicy: ClampToZero returns 0, Skip leaves it out, and
     * Epsilon returns max(1e-8, tick / close) of the window's last bar.
     *
     * @param series The OHLC time series to analyze.
     * @param window_len The number of bars in each window; at least 3 for any estimate.
     * @param tick The instrument's tick; used only by NegativePolicy::Epsilon.
     * @param negPolicy Handling of non-positive estimates.
     * @param sign Whether to compute signed estimates.
     * @return The proportional spreads (0.01 is 1%), in time order.
     */
    static std::vector<Decimal>
    calculateProportionalSpreadsVector(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
                                       unsigned int window_len = 30,
                                       const Decimal& tick = DecimalConstants<Decimal>::DecimalZero,
                                       NegativePolicy negPolicy = NegativePolicy::ClampToZero,
                                       bool sign = false)
    {
      std::vector<Decimal> spreads;
      if (window_len == 0)
        return spreads;

      const OhlcPriceVectors prices(series);
      const auto estimates = EdgeSpreadEstimator::rolling(prices, window_len, sign);
      const double tickValue = num::to_double(tick);

      for (std::size_t i = 0; i < estimates.size(); ++i)
        {
          if (!estimates[i])
            continue;
          const double s = *estimates[i];
          if (s > 0.0)
            {
              spreads.push_back(Decimal(s));
              continue;
            }
          if (negPolicy == NegativePolicy::Skip)
            continue;
          if (negPolicy == NegativePolicy::Epsilon)
            {
              const double close = prices.getClose()[i];
              const double e = (tickValue > 0.0 && close > 0.0) ? tickValue / close : 0.0;
              spreads.push_back(Decimal(std::max(1e-8, e)));
            }
          else
            spreads.push_back(DecimalConstants<Decimal>::DecimalZero);
        }
      return spreads;
    }
  };
} // namespace mkc_timeseries

#endif // __BID_ASK_SPREAD_H
