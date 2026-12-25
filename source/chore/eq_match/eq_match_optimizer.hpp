// Copyright (C) 2026 - zsliu98
// This file is part of ZLEqualizer
//
// ZLEqualizer is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License Version 3 as published by the Free Software Foundation.
//
// ZLEqualizer is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License along with ZLEqualizer. If not, see <https://www.gnu.org/licenses/>.

#pragma once
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wswitch-enum"
#pragma GCC diagnostic ignored "-Wzero-as-null-pointer-constant"
#include "nlopt.hpp"
#pragma GCC diagnostic pop

#include <optional>

#include "../../dsp/filter/ideal_filter/ideal.hpp"
#include "../../dsp/vector/vector.hpp"

namespace zlchore::eq_match {
    namespace hn = hwy::HWY_NAMESPACE;

    class EqMatchOptimizer final {
    public:
        EqMatchOptimizer(const double sample_rate,
                         const std::span<float> freqs,
                         const std::span<float> diffs) :
            lower_bound_({std::log(10.1), kMinGainScale, kMinQLog}),
            upper_bound_({std::log(sample_rate * (19.9 / 44.1)), kMaxGainScale, kMaxQLog}) {
            filter_.prepare(sample_rate);

            diffs_.resize(diffs.size());
            zldsp::vector::multiply(diffs_.data(), diffs.data(),
                                    static_cast<float>(std::log(10) * 0.1), diffs.size());

            const auto w_scale = static_cast<float>(2 * std::numbers::pi / sample_rate);
            ws_.resize(freqs.size());
            zldsp::vector::multiply(ws_.data(), freqs.data(), w_scale, ws_.size());

            res_.resize(freqs.size());
        }

        /**
         * fit current diff with filters
         * @param paras where to store filters' paras
         * @param num_band maximum number of bands
         * @param should_return check whether it should return early (like thread exit)
         * @param suggest_threshold suggest threshold
         * @return the suggest number of band that can make MSE less than suggest threshold
         */
        size_t fit(std::vector<zldsp::filter::FilterParameters>& paras,
                   const size_t num_band,
                   const std::function<bool()>& should_return,
                   const double suggest_threshold = 1.0) {
            start(num_band, suggest_threshold);
            while (step(should_return)) {
            }
            paras = paras_;
            return suggest_num_band_;
        }

        /**
         * start to fit current diff, in place of fit(). Call step() until it returns false
         * @param num_band maximum number of bands
         * @param suggest_threshold suggest threshold
         */
        void start(const size_t num_band, const double suggest_threshold = 1.0) {
            paras_.clear();
            num_band_ = num_band;
            suggest_threshold_ = suggest_threshold;
            suggest_num_band_ = 0;
            previous_mse_ = 1e6;
            filter_orders_ = {2, 4, 6};
            type_idx_ = order_idx_ = pass_ = algo_idx_ = 0;
            best_mse_ = 1e6;
            best_para_ = {};
            finished_ = num_band == 0 || zldsp::vector::sum_sqr(diffs_.data(), diffs_.size()) < kEps;
        }

        /**
         * run one algorithm for one combination of filter type and filter order
         * @param should_return check whether it should return early (like thread exit)
         * @return whether there is more to do
         */
        bool step(const std::function<bool()>& should_return) {
            if (finished_) {
                return false;
            }
            if (algo_idx_ == 0) {
                if (pass_ == 0) {
                    filter_.setFilterType(kFilterTypes[type_idx_]);
                    filter_.setOrder(filter_orders_[order_idx_]);
                    sol_.assign(kInitSol.begin(), kInitSol.end());
                }
                pass_mse_ = 1e6;
                pass_sol_ = sol_;
            }
            if (should_return() || !fitFGQ(pass_ == 0 ? kAlgos2[algo_idx_] : kAlgos1[algo_idx_], should_return)) {
                finished_ = true;
                return false;
            }
            // next algorithm
            if (++algo_idx_ < kAlgos1.size()) {
                return true;
            }
            algo_idx_ = 0;
            sol_ = pass_sol_;
            if (++pass_ < 2) {
                return true;
            }
            pass_ = 0;
            if (pass_mse_ < best_mse_) {
                best_mse_ = pass_mse_;
                best_para_.filter_type = kFilterTypes[type_idx_];
                best_para_.order = filter_orders_[order_idx_];
                best_para_.freq = std::exp(sol_[0]);
                best_para_.gain = sol_[1] / kGainScale;
                best_para_.q = std::exp(sol_[2]);
            }
            // next combination of filter type and filter order
            if (++order_idx_ < filter_orders_.size()) {
                return true;
            }
            order_idx_ = 0;
            if (++type_idx_ < kFilterTypes.size()) {
                return true;
            }
            type_idx_ = 0;
            finishBand();
            return !finished_;
        }

        [[nodiscard]] const std::vector<zldsp::filter::FilterParameters>& getParas() const { return paras_; }

        [[nodiscard]] size_t getSuggestedNumBand() const { return suggest_num_band_; }

    private:
        static constexpr double kEps = 1e-3, kHighOrderEps = 4.;

        static constexpr std::array kFilterTypes{
            zldsp::filter::FilterType::kPeak,
            zldsp::filter::FilterType::kLowShelf,
            zldsp::filter::FilterType::kHighShelf
        };

        static constexpr std::array kAlgos1{
            nlopt::algorithm::LD_MMA, nlopt::algorithm::LD_SLSQP, nlopt::algorithm::LD_VAR2
        };
        static constexpr std::array kAlgos2{
            nlopt::algorithm::GN_CRS2_LM, nlopt::algorithm::GN_CRS2_LM, nlopt::algorithm::LD_SLSQP
        };

        static constexpr double kMinGain = -29.999, kMaxGain = 29.999, kGainScale = .15;
        static constexpr double kMinGainScale = kMinGain * kGainScale;
        static constexpr double kMaxGainScale = kMaxGain * kGainScale;
        static constexpr double kMinQLog = -2.3025850929940455, kMaxQLog = 2.302585092994046;
        static constexpr std::array<double, 3> kInitSol{6.214608098422191, 0.0, -0.3465735902799726};

        const std::array<double, 3> lower_bound_;
        const std::array<double, 3> upper_bound_;

        zldsp::filter::Ideal<float, 6> filter_;
        zldsp::vector::aligned_vector<float> ws_;
        zldsp::vector::aligned_vector<float> diffs_;
        zldsp::vector::aligned_vector<float> res_;

        // where step() is
        std::vector<zldsp::filter::FilterParameters> paras_;
        size_t num_band_{0}, suggest_num_band_{0};
        double suggest_threshold_{1.0}, previous_mse_{1e6};
        std::vector<size_t> filter_orders_{2, 4, 6};
        size_t type_idx_{0}, order_idx_{0}, pass_{0}, algo_idx_{0};
        std::vector<double> sol_, pass_sol_;
        double pass_mse_{1e6}, best_mse_{1e6};
        zldsp::filter::FilterParameters best_para_{};
        bool finished_{true};

        /**
         * add the best filter among all combinations and update the diff with it
         */
        void finishBand() {
            filter_.setFilterType(best_para_.filter_type);
            filter_.setOrder(best_para_.order);
            filter_.setFreq(best_para_.freq);
            filter_.setGain(best_para_.gain);
            filter_.setQ(best_para_.q);
            filter_.updateCoeffs();
            filter_.updateMagnitudeSquare(ws_, res_);

            {
                static constexpr hn::ScalableTag<float> d;
                static constexpr size_t lanes = hn::MaxLanes(d);
                size_t i = 0;
                for (; i + lanes <= diffs_.size(); i += lanes) {
                    const auto v_diff = hn::Load(d, diffs_.data() + i);
                    const auto v_res  = hn::Load(d, res_.data() + i);
                    const auto v_log = hn::Log(d, v_res);
                    const auto v_result = hn::Sub(v_diff, v_log);
                    hn::Store(v_result, d, diffs_.data() + i);
                }
                for (; i < diffs_.size(); ++i) {
                    diffs_[i] -= std::log(res_[i]);
                }
            }

            paras_.emplace_back(best_para_);
            const auto delta_mse = previous_mse_ - best_mse_;
            previous_mse_ = best_mse_;
            if (delta_mse < suggest_threshold_ && suggest_num_band_ == 0) {
                suggest_num_band_ = paras_.size();
            }
            if (delta_mse < kHighOrderEps) {
                filter_orders_ = {2};
            }
            finished_ = delta_mse < kEps || paras_.size() == num_band_;
            if (finished_ && suggest_num_band_ == 0) {
                suggest_num_band_ = paras_.size() == num_band_ ? num_band_ : paras_.size() - 1;
            }
            best_mse_ = 1e6;
            best_para_ = {};
        }

        struct OptFData {
            size_t n;
            zldsp::filter::Ideal<float, 6>* filter;
            float* ws;
            float* diffs;
            float* res;
            const std::function<bool()>* should_return;
        };

        /**
         * calculate MSE error of the
         * @param x freq (& gain & q) value
         * @param data outside data
         * @return
         */
        template <size_t sol_size>
        static double calculateMSE(const std::span<double> x, const OptFData* data) {
            if ((*data->should_return)()) {
                throw nlopt::forced_stop{};
            }
            const auto filter = data->filter;
            if constexpr (sol_size >= 1) {
                filter->setFreq(std::exp(x[0]));
                if constexpr (sol_size >= 2) {
                    filter->setGain(x[1] / kGainScale);
                    if constexpr (sol_size >= 3) {
                        filter->setQ(std::exp(x[2]));
                    }
                }
            }
            filter->updateCoeffs();
            filter->updateMagnitudeSquare(std::span(data->ws, data->n),
                                          std::span(data->res, data->n));
            double sum_sqr = 0.0;
            zldsp::vector::log<float, true>(data->res, data->n);
            for (size_t i = 0; i < data->n; ++i) {
                const auto err = data->diffs[i] - data->res[i];
                sum_sqr += static_cast<double>(err * err);
            }
            return 100. * sum_sqr / static_cast<double>(data->n);
        }

        /**
         * calculate error and gradient at the current solution
         * @param x freq (& gain & q) value
         * @param grad gradient
         * @param f_data outside data
         * @return
         */
        template <size_t sol_size>
        static double func(const std::vector<double>& x, std::vector<double>& grad, void* f_data) {
            const auto* data = static_cast<OptFData*>(f_data);
            std::array<double, sol_size> x_temp;
            for (size_t i = 0; i < sol_size; ++i) {
                x_temp[i] = x[i];
            }
            const auto mse = calculateMSE<sol_size>(x_temp, data);
            if (!grad.empty()) {
                for (size_t i = 0; i < sol_size; ++i) {
                    const auto xi = x[i];
                    x_temp[i] = xi - kEps;
                    const auto mse_l = calculateMSE<sol_size>(x_temp, data);
                    x_temp[i] = xi + kEps;
                    const auto mse_r = calculateMSE<sol_size>(x_temp, data);
                    x_temp[i] = xi;
                    grad[i] = (mse_r - mse_l) / (2.0 * kEps);
                }
            }
            return mse;
        }

        /**
         * fit freq & gain & q value of a given filter with one algorithm
         * filter type and filter order should have been assigned
         * @return false if it had to return early
         */
        bool fitFGQ(const nlopt::algorithm algo, const std::function<bool()>& should_return) {
            OptFData data{ws_.size(), &filter_, ws_.data(), diffs_.data(), res_.data(), &should_return};
            auto opt = nlopt::opt(algo, 3);
            opt.set_min_objective(func<3>, &data);
            opt.set_lower_bounds(std::vector<double>{lower_bound_.begin(), lower_bound_.end()});
            opt.set_upper_bounds(std::vector<double>{upper_bound_.begin(), upper_bound_.end()});
            opt.set_stopval(kEps);
            opt.set_xtol_abs(kEps);
            opt.set_population(80);
            opt.set_maxtime(1);
            try {
                std::vector<double> c_sol{sol_};
                double c_mse = 1e6;
                const auto res = opt.optimize(c_sol, c_mse);
                if (res >= 0 && c_mse < pass_mse_) {
                    pass_mse_ = c_mse;
                    pass_sol_ = c_sol;
                }
            }
            catch (const nlopt::forced_stop&) {
                return false;
            }
            catch (...) {
            }
            return true;
        }
    };
}
