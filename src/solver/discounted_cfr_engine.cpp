#include "poker_solver/solver/discounted_cfr_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <vector>

using json = nlohmann::json;

namespace poker_solver {
namespace solver {

DiscountedCfrTrainable::DiscountedCfrTrainable(size_t num_actions, size_t num_hands)
    : num_actions_(num_actions), num_hands_(num_hands) {
  size_t total_size = num_actions_ * num_hands_;
  if (total_size > 0) {
    owned_data_.assign(total_size * 2, 0.0);
    regrets_ = owned_data_.data();
    strategy_sum_ = owned_data_.data() + total_size;
  }
}

DiscountedCfrTrainable::DiscountedCfrTrainable(
    size_t num_actions, size_t num_hands,
    double* regrets_buf, double* strategy_sum_buf)
    : num_actions_(num_actions),
      num_hands_(num_hands),
      regrets_(regrets_buf),
      strategy_sum_(strategy_sum_buf) {}

DiscountedCfrTrainable::DiscountedCfrTrainable(
    size_t num_actions, size_t num_hands,
    float* regrets_buf, float* strategy_sum_buf, float* last_regret_buf)
    : num_actions_(num_actions),
      num_hands_(num_hands),
      regrets_f_(regrets_buf),
      strategy_sum_f_(strategy_sum_buf),
      last_regret_f_(last_regret_buf),
      use_float_storage_(true) {}

void DiscountedCfrTrainable::CalculateCurrentStrategy() const {
  if (current_strategy_valid_) return;

  if (num_actions_ == 0 || num_hands_ == 0) {
    current_strategy_.clear();
    current_strategy_valid_ = true;
    return;
  }

  double default_prob = 1.0 / static_cast<double>(num_actions_);
  size_t total_size = num_actions_ * num_hands_;
  if (current_strategy_.size() != total_size) current_strategy_.resize(total_size);

  if (use_float_storage_) {
    for (size_t h = 0; h < num_hands_; ++h) {
      double regret_sum = 0.0;
      for (size_t a = 0; a < num_actions_; ++a) {
        double r = static_cast<double>(regrets_f_[a * num_hands_ + h]);
        if (r > 0.0) regret_sum += r;
      }

      for (size_t a = 0; a < num_actions_; ++a) {
        size_t out_idx = h * num_actions_ + a;
        if (regret_sum > 0.0) {
          double r = static_cast<double>(regrets_f_[a * num_hands_ + h]);
          current_strategy_[out_idx] = (r > 0.0) ? (r / regret_sum) : 0.0;
        } else {
          current_strategy_[out_idx] = default_prob;
        }
      }
    }
  } else {
    for (size_t h = 0; h < num_hands_; ++h) {
      double regret_sum = 0.0;
      for (size_t a = 0; a < num_actions_; ++a) {
        double r = regrets_[a * num_hands_ + h];
        if (r > 0.0) regret_sum += r;
      }

      for (size_t a = 0; a < num_actions_; ++a) {
        size_t out_idx = h * num_actions_ + a;
        if (regret_sum > 0.0) {
          double r = regrets_[a * num_hands_ + h];
          current_strategy_[out_idx] = (r > 0.0) ? (r / regret_sum) : 0.0;
        } else {
          current_strategy_[out_idx] = default_prob;
        }
      }
    }
  }
  current_strategy_valid_ = true;
}

void DiscountedCfrTrainable::CalculateAverageStrategy() const {
  if (average_strategy_valid_) return;

  if (num_actions_ == 0 || num_hands_ == 0) {
    average_strategy_.clear();
    average_strategy_valid_ = true;
    return;
  }

  double default_prob = 1.0 / static_cast<double>(num_actions_);
  size_t total_size = num_actions_ * num_hands_;
  if (average_strategy_.size() != total_size) average_strategy_.resize(total_size);

  if (use_float_storage_) {
    for (size_t h = 0; h < num_hands_; ++h) {
      double strategy_sum_total = 0.0;
      for (size_t a = 0; a < num_actions_; ++a) {
        strategy_sum_total += static_cast<double>(strategy_sum_f_[a * num_hands_ + h]);
      }

      for (size_t a = 0; a < num_actions_; ++a) {
        size_t out_idx = h * num_actions_ + a;
        if (strategy_sum_total > 0.0) {
          average_strategy_[out_idx] =
              static_cast<double>(strategy_sum_f_[a * num_hands_ + h]) / strategy_sum_total;
        } else {
          average_strategy_[out_idx] = default_prob;
        }
      }
    }
  } else {
    for (size_t h = 0; h < num_hands_; ++h) {
      double strategy_sum_total = 0.0;
      for (size_t a = 0; a < num_actions_; ++a) {
        strategy_sum_total += strategy_sum_[a * num_hands_ + h];
      }

      for (size_t a = 0; a < num_actions_; ++a) {
        size_t out_idx = h * num_actions_ + a;
        if (strategy_sum_total > 0.0) {
          average_strategy_[out_idx] = strategy_sum_[a * num_hands_ + h] / strategy_sum_total;
        } else {
          average_strategy_[out_idx] = default_prob;
        }
      }
    }
  }
  average_strategy_valid_ = true;
}

const std::vector<double>& DiscountedCfrTrainable::GetCurrentStrategy() const {
  if (!current_strategy_valid_) {
    CalculateCurrentStrategy();
  }
  return current_strategy_;
}

const std::vector<double>& DiscountedCfrTrainable::GetAverageStrategy() const {
  if (!average_strategy_valid_) {
    CalculateAverageStrategy();
  }
  return average_strategy_;
}

void DiscountedCfrTrainable::UpdateRegrets(const double* weighted_regrets, size_t size, int iteration) {
  size_t total_size = num_actions_ * num_hands_;
  if (size != total_size) {
    throw std::invalid_argument("Regret vector size mismatch in UpdateRegrets.");
  }
  if (!weighted_regrets) {
    throw std::invalid_argument("weighted_regrets is null in UpdateRegrets.");
  }
  if (iteration <= 0) {
    throw std::invalid_argument("Iteration number must be positive in UpdateRegrets.");
  }

  static bool use_dcfr = (std::getenv("USE_DCFR") != nullptr);
  if (use_float_storage_) {
    if (use_dcfr) {
      double t = static_cast<double>(iteration);
      double alpha_pow = std::pow(t, 1.5);
      double alpha_coef = alpha_pow / (1.0 + alpha_pow);
      double beta = 0.5;

      for (size_t h = 0; h < num_hands_; ++h) {
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          double old_r = static_cast<double>(regrets_f_[soa_idx]);
          double coef = (old_r > 0.0) ? alpha_coef : beta;
          regrets_f_[soa_idx] = static_cast<float>(old_r * coef + weighted_regrets[aos_idx]);
        }
      }
    } else {
      for (size_t h = 0; h < num_hands_; ++h) {
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          double r = static_cast<double>(regrets_f_[soa_idx]) + weighted_regrets[aos_idx];
          regrets_f_[soa_idx] = (r < 0.0) ? 0.0f : static_cast<float>(r);
        }
      }
    }
  } else {
    if (use_dcfr) {
      double t = static_cast<double>(iteration);
      double alpha_pow = std::pow(t, 1.5);
      double alpha_coef = alpha_pow / (1.0 + alpha_pow);
      double beta = 0.5;

      for (size_t h = 0; h < num_hands_; ++h) {
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          if (regrets_[soa_idx] > 0.0) {
            regrets_[soa_idx] *= alpha_coef;
          } else {
            regrets_[soa_idx] *= beta;
          }
          regrets_[soa_idx] += weighted_regrets[aos_idx];
        }
      }
    } else {
      for (size_t h = 0; h < num_hands_; ++h) {
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          double r = regrets_[soa_idx] + weighted_regrets[aos_idx];
          regrets_[soa_idx] = (r < 0.0) ? 0.0 : r;
        }
      }
    }
  }

  current_strategy_valid_ = false;
  average_strategy_valid_ = false;
}

void DiscountedCfrTrainable::AccumulateAverageStrategy(
    const std::vector<double>& current_strategy, const double* reach_probs, int iteration) {
  size_t total_size = num_actions_ * num_hands_;
  if (current_strategy.size() != total_size) {
    throw std::invalid_argument("Strategy vector size mismatch in AccumulateAverageStrategy.");
  }
  if (!reach_probs) {
    throw std::invalid_argument("reach_probs is null in AccumulateAverageStrategy.");
  }
  if (iteration <= 0) {
    throw std::invalid_argument("Iteration must be positive in AccumulateAverageStrategy.");
  }

  static bool use_dcfr = (std::getenv("USE_DCFR") != nullptr);
  if (use_float_storage_) {
    if (use_dcfr) {
      double t1 = static_cast<double>(iteration + 1);
      double iter_w = t1 * t1;
      for (size_t h = 0; h < num_hands_; ++h) {
        if (reach_probs[h] <= 0.0) continue;
        double reach_weight = reach_probs[h] * iter_w;
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          strategy_sum_f_[soa_idx] += static_cast<float>(reach_weight * current_strategy[aos_idx]);
        }
      }
    } else {
      double current_weight = static_cast<double>(iteration);
      for (size_t h = 0; h < num_hands_; ++h) {
        if (reach_probs[h] <= 0.0) continue;
        double reach_weight = reach_probs[h] * current_weight;
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          strategy_sum_f_[soa_idx] += static_cast<float>(reach_weight * current_strategy[aos_idx]);
        }
      }
    }
  } else {
    if (use_dcfr) {
      double t = static_cast<double>(iteration);
      double strategy_discount = std::pow(t / (t + 1.0), 2.0);

      for (size_t h = 0; h < num_hands_; ++h) {
        double reach_weight = (reach_probs[h] > 0.0) ? reach_probs[h] : 0.0;
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          strategy_sum_[soa_idx] = strategy_sum_[soa_idx] * strategy_discount + reach_weight * current_strategy[aos_idx];
        }
      }
    } else {
      // Linear weighting with actor reach probability for CFR+
      double current_weight = static_cast<double>(iteration);
      for (size_t h = 0; h < num_hands_; ++h) {
        if (reach_probs[h] <= 0.0) continue;
        double reach_weight = reach_probs[h] * current_weight;
        for (size_t a = 0; a < num_actions_; ++a) {
          size_t soa_idx = a * num_hands_ + h;
          size_t aos_idx = h * num_actions_ + a;
          strategy_sum_[soa_idx] += reach_weight * current_strategy[aos_idx];
        }
      }
    }
  }
  average_strategy_valid_ = false;
}

void DiscountedCfrTrainable::SetEv(const std::vector<double>& evs) {
  size_t total_size = num_actions_ * num_hands_;
  if (evs.size() != total_size) throw std::invalid_argument("EV vector size mismatch in SetEv.");
  expected_values_ = evs;
  has_evs_ = true;
}

json DiscountedCfrTrainable::DumpStrategy(bool with_ev) const {
  json result = json::object();
  const auto &avg_strategy = GetAverageStrategy();
  
  std::vector<std::vector<double>> strategy_out;
  std::vector<std::vector<double>> evs_out;
  
  bool has_evs = with_ev && has_evs_;

  for (size_t h = 0; h < num_hands_; ++h) {
    std::vector<double> hand_avg_strategy(num_actions_);

    for (size_t a = 0; a < num_actions_; ++a) {
      size_t index = h * num_actions_ + a;
      if (index < avg_strategy.size()) hand_avg_strategy[a] = avg_strategy[index];
    }
    strategy_out.push_back(hand_avg_strategy);
    
    if (has_evs) {
      std::vector<double> hand_evs(num_actions_, std::numeric_limits<double>::quiet_NaN());
      for (size_t a = 0; a < num_actions_; ++a) {
        size_t index = h * num_actions_ + a;
        if (index < expected_values_.size()) {
          hand_evs[a] = expected_values_[index];
        }
      }
      evs_out.push_back(hand_evs);
    }
  }
  result["strategy"] = strategy_out;
  if (has_evs) result["evs"] = evs_out;
  return result;
}

json DiscountedCfrTrainable::DumpEvs() const {
  json result = json::object();
  std::vector<std::vector<double>> evs_out;

  for (size_t h = 0; h < num_hands_; ++h) {
    std::vector<double> hand_evs(num_actions_, std::numeric_limits<double>::quiet_NaN());
    for (size_t a = 0; a < num_actions_; ++a) {
      size_t index = h * num_actions_ + a;
      if (index < expected_values_.size()) hand_evs[a] = expected_values_[index];
    }
    evs_out.push_back(hand_evs);
  }
  result["evs"] = evs_out;
  return result;
}

void DiscountedCfrTrainable::CopyStateFrom(const Trainable& other) {
  const auto *other_dcfr_ptr = dynamic_cast<const DiscountedCfrTrainable *>(&other);
  if (!other_dcfr_ptr) {
    throw std::invalid_argument("Cannot copy state: 'other' is not a DiscountedCfrTrainable.");
  }
  const DiscountedCfrTrainable &other_dcfr = *other_dcfr_ptr;
  if (num_actions_ != other_dcfr.num_actions_ || num_hands_ != other_dcfr.num_hands_) {
    throw std::invalid_argument("Cannot copy state: Dimensions mismatch.");
  }
  size_t total_size = num_actions_ * num_hands_;
  if (total_size > 0) {
    if (use_float_storage_ && other_dcfr.use_float_storage_) {
      std::copy_n(other_dcfr.regrets_f_, total_size, regrets_f_);
      std::copy_n(other_dcfr.strategy_sum_f_, total_size, strategy_sum_f_);
      if (last_regret_f_ != nullptr && other_dcfr.last_regret_f_ != nullptr) {
        std::copy_n(other_dcfr.last_regret_f_, total_size, last_regret_f_);
      } else if (last_regret_f_ != nullptr) {
        std::fill_n(last_regret_f_, total_size, 0.0f);
      }
    } else if (!use_float_storage_ && !other_dcfr.use_float_storage_) {
      std::copy_n(other_dcfr.regrets_, total_size, regrets_);
      std::copy_n(other_dcfr.strategy_sum_, total_size, strategy_sum_);
      if (other_dcfr.last_regret_ != nullptr) {
        if (last_regret_ == nullptr) {
          owned_last_regret_.resize(total_size);
          last_regret_ = owned_last_regret_.data();
        }
        std::copy_n(other_dcfr.last_regret_, total_size, last_regret_);
      } else if (last_regret_ != nullptr) {
        std::fill_n(last_regret_, total_size, 0.0);
      }
    } else if (use_float_storage_ && !other_dcfr.use_float_storage_) {
      for (size_t i = 0; i < total_size; ++i) {
        regrets_f_[i] = static_cast<float>(other_dcfr.regrets_[i]);
        strategy_sum_f_[i] = static_cast<float>(other_dcfr.strategy_sum_[i]);
      }
      if (last_regret_f_ != nullptr) {
        if (other_dcfr.last_regret_ != nullptr) {
          for (size_t i = 0; i < total_size; ++i) {
            last_regret_f_[i] = static_cast<float>(other_dcfr.last_regret_[i]);
          }
        } else {
          std::fill_n(last_regret_f_, total_size, 0.0f);
        }
      }
    } else {
      for (size_t i = 0; i < total_size; ++i) {
        regrets_[i] = static_cast<double>(other_dcfr.regrets_f_[i]);
        strategy_sum_[i] = static_cast<double>(other_dcfr.strategy_sum_f_[i]);
      }
      if (other_dcfr.last_regret_f_ != nullptr) {
        if (last_regret_ == nullptr) {
          owned_last_regret_.resize(total_size);
          last_regret_ = owned_last_regret_.data();
        }
        for (size_t i = 0; i < total_size; ++i) {
          last_regret_[i] = static_cast<double>(other_dcfr.last_regret_f_[i]);
        }
      } else if (last_regret_ != nullptr) {
        std::fill_n(last_regret_, total_size, 0.0);
      }
    }
  }
  this->current_strategy_ = other_dcfr.current_strategy_;
  this->average_strategy_ = other_dcfr.average_strategy_;
  this->current_strategy_valid_ = other_dcfr.current_strategy_valid_;
  this->average_strategy_valid_ = other_dcfr.average_strategy_valid_;
  this->expected_values_ = other_dcfr.expected_values_;
  this->has_evs_ = other_dcfr.has_evs_;
}

}
}
