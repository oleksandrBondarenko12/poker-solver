#ifndef POKER_SOLVER_SOLVER_DISCOUNTED_CFR_TRAINABLE_H_
#define POKER_SOLVER_SOLVER_DISCOUNTED_CFR_TRAINABLE_H_

#include "poker_solver/solver/information_set_strategy.h"
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <vector>

using json = nlohmann::json;

namespace poker_solver {
namespace solver {

/**
 * @brief CFR+ / DCFR / PCFR+ trainable node implementation.
 *
 * Implements Regret Matching+ (and Predictive RM+ / Discounted CFR) across
 * all hole-card combos in SoA [action][hand] layout.
 *
 * NOTE ON THREAD SAFETY:
 * Lazy evaluation caches (current_strategy_, average_strategy_) are written
 * via const methods GetCurrentStrategy() and GetAverageStrategy(). While safe
 * when each OpenMP thread works on disjoint nodes, concurrent reads to an
 * invalidated cache on the same node require external synchronization.
 */
class DiscountedCfrTrainable : public Trainable {
public:
  DiscountedCfrTrainable(size_t num_actions, size_t num_hands);
  DiscountedCfrTrainable(size_t num_actions, size_t num_hands,
                         double* regrets_buf, double* strategy_sum_buf);
  DiscountedCfrTrainable(size_t num_actions, size_t num_hands,
                         float* regrets_buf, float* strategy_sum_buf,
                         float* last_regret_buf = nullptr);
  ~DiscountedCfrTrainable() override = default;

  bool is_discounted_cfr() const override { return true; }
  bool has_float_storage() const { return use_float_storage_; }
  const float* regrets_f_ptr() const { return regrets_f_; }

  const std::vector<double>& GetCurrentStrategy() const override;
  const std::vector<double>& GetAverageStrategy() const override;

  void UpdateRegrets(const double* weighted_regrets, size_t size, int iteration) override;
  void UpdateRegrets(const std::vector<double>& weighted_regrets, int iteration) override {
    UpdateRegrets(weighted_regrets.data(), weighted_regrets.size(), iteration);
  }

  void AccumulateAverageStrategy(
      const std::vector<double>& current_strategy, const double* reach_probs, int iteration) override;

  void SetEv(const std::vector<double>& evs) override;

  json DumpStrategy(bool with_ev) const override;
  json DumpEvs() const override;

  void CopyStateFrom(const Trainable& other) override;

  // Fast SoA [action][hand] double hot-path methods (reads float or double storage)
  inline void compute_current_strategy_soa(double* __restrict__ out_strat) const {
    const size_t A = num_actions_;
    const size_t H = num_hands_;
    if (A == 0 || H == 0) return;
    const double default_prob = 1.0 / static_cast<double>(A);

    double rsum_stack[1326];
    std::vector<double> rsum_heap;
    double* __restrict__ rsum = rsum_stack;
    if (__builtin_expect(H > 1326, 0)) {
      rsum_heap.resize(H);
      rsum = rsum_heap.data();
    }

    if (use_float_storage_) {
      const float* reg0 = regrets_f_;
      for (size_t h = 0; h < H; ++h) {
        double r = static_cast<double>(reg0[h]);
        rsum[h] = (r > 0.0) ? r : 0.0;
      }
      for (size_t a = 1; a < A; ++a) {
        const float* reg = regrets_f_ + a * H;
        for (size_t h = 0; h < H; ++h) {
          double r = static_cast<double>(reg[h]);
          rsum[h] += (r > 0.0) ? r : 0.0;
        }
      }
      for (size_t a = 0; a < A; ++a) {
        const float* reg = regrets_f_ + a * H;
        double* out = out_strat + a * H;
        for (size_t h = 0; h < H; ++h) {
          double denom = rsum[h];
          double r = static_cast<double>(reg[h]);
          double pos = (r > 0.0) ? r : 0.0;
          out[h] = (denom > 0.0) ? (pos / denom) : default_prob;
        }
      }
    } else {
      const double* reg0 = regrets_;
      for (size_t h = 0; h < H; ++h) {
        double r = reg0[h];
        rsum[h] = (r > 0.0) ? r : 0.0;
      }
      for (size_t a = 1; a < A; ++a) {
        const double* reg = regrets_ + a * H;
        for (size_t h = 0; h < H; ++h) {
          double r = reg[h];
          rsum[h] += (r > 0.0) ? r : 0.0;
        }
      }
      for (size_t a = 0; a < A; ++a) {
        const double* reg = regrets_ + a * H;
        double* out = out_strat + a * H;
        for (size_t h = 0; h < H; ++h) {
          double denom = rsum[h];
          double r = reg[h];
          double pos = (r > 0.0) ? r : 0.0;
          out[h] = (denom > 0.0) ? (pos / denom) : default_prob;
        }
      }
    }
  }

  inline void compute_average_strategy_soa(double* __restrict__ out_strat) const {
    const size_t A = num_actions_;
    const size_t H = num_hands_;
    if (A == 0 || H == 0) return;
    const double default_prob = 1.0 / static_cast<double>(A);

    double ssum_stack[1326];
    std::vector<double> ssum_heap;
    double* __restrict__ ssum = ssum_stack;
    if (__builtin_expect(H > 1326, 0)) {
      ssum_heap.resize(H);
      ssum = ssum_heap.data();
    }

    if (use_float_storage_) {
      const float* s0 = strategy_sum_f_;
      for (size_t h = 0; h < H; ++h) {
        ssum[h] = static_cast<double>(s0[h]);
      }
      for (size_t a = 1; a < A; ++a) {
        const float* sa = strategy_sum_f_ + a * H;
        for (size_t h = 0; h < H; ++h) {
          ssum[h] += static_cast<double>(sa[h]);
        }
      }
      for (size_t a = 0; a < A; ++a) {
        const float* sa = strategy_sum_f_ + a * H;
        double* out = out_strat + a * H;
        for (size_t h = 0; h < H; ++h) {
          double denom = ssum[h];
          double sa_d = static_cast<double>(sa[h]);
          out[h] = (denom > 0.0) ? (sa_d / denom) : default_prob;
        }
      }
    } else {
      const double* s0 = strategy_sum_;
      for (size_t h = 0; h < H; ++h) {
        ssum[h] = s0[h];
      }
      for (size_t a = 1; a < A; ++a) {
        const double* sa = strategy_sum_ + a * H;
        for (size_t h = 0; h < H; ++h) {
          ssum[h] += sa[h];
        }
      }
      for (size_t a = 0; a < A; ++a) {
        const double* sa = strategy_sum_ + a * H;
        double* out = out_strat + a * H;
        for (size_t h = 0; h < H; ++h) {
          double denom = ssum[h];
          out[h] = (denom > 0.0) ? (sa[h] / denom) : default_prob;
        }
      }
    }
  }

  // Fast SoA [action][hand] FP32 hot-path methods for training traversal
  inline void compute_current_strategy_soa_f(float* __restrict__ out_strat,
                                             bool use_prediction) const {
    const size_t A = num_actions_;
    const size_t H = num_hands_;
    if (A == 0 || H == 0) return;
    const float default_prob = 1.0f / static_cast<float>(A);

    float rsum_stack[1326];
    std::vector<float> rsum_heap;
    float* __restrict__ rsum = rsum_stack;
    if (__builtin_expect(H > 1326, 0)) {
      rsum_heap.resize(H);
      rsum = rsum_heap.data();
    }

    if (use_float_storage_) {
      if (!use_prediction || last_regret_f_ == nullptr) {
        const float* __restrict__ reg0 = regrets_f_;
        for (size_t h = 0; h < H; ++h) {
          float r = reg0[h];
          rsum[h] = (r > 0.0f) ? r : 0.0f;
        }
        for (size_t a = 1; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float r = reg[h];
            rsum[h] += (r > 0.0f) ? r : 0.0f;
          }
        }
#if defined(__ARM_NEON)
        const float32x4_t vzero = vdupq_n_f32(0.0f);
        const float32x4_t vone = vdupq_n_f32(1.0f);
        const float32x4_t vdef = vdupq_n_f32(default_prob);
        for (size_t a = 0; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          size_t h = 0;
          for (; h + 4 <= H; h += 4) {
            float32x4_t vd = vld1q_f32(rsum + h);
            uint32x4_t mask = vcgtq_f32(vd, vzero);
            float32x4_t safe_d = vbslq_f32(mask, vd, vone);
            float32x4_t vr = vld1q_f32(reg + h);
            float32x4_t vpos = vmaxnmq_f32(vr, vzero);
            float32x4_t vratio = vdivq_f32(vpos, safe_d);
            vst1q_f32(out + h, vbslq_f32(mask, vratio, vdef));
          }
          for (; h < H; ++h) {
            float denom = rsum[h];
            float r = reg[h];
            float pos = (r > 0.0f) ? r : 0.0f;
            float safe_d = (denom > 0.0f) ? denom : 1.0f;
            float ratio = pos / safe_d;
            out[h] = (denom > 0.0f) ? ratio : default_prob;
          }
        }
#else
        for (size_t a = 0; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          for (size_t h = 0; h < H; ++h) {
            float denom = rsum[h];
            float r = reg[h];
            float pos = (r > 0.0f) ? r : 0.0f;
            float safe_d = (denom > 0.0f) ? denom : 1.0f;
            float ratio = pos / safe_d;
            out[h] = (denom > 0.0f) ? ratio : default_prob;
          }
        }
#endif
      } else {
        const float* __restrict__ reg0 = regrets_f_;
        const float* __restrict__ lreg0 = last_regret_f_;
        for (size_t h = 0; h < H; ++h) {
          float pred = reg0[h] + lreg0[h];
          rsum[h] = (pred > 0.0f) ? pred : 0.0f;
        }
        for (size_t a = 1; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          const float* __restrict__ lreg = last_regret_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float pred = reg[h] + lreg[h];
            rsum[h] += (pred > 0.0f) ? pred : 0.0f;
          }
        }
#if defined(__ARM_NEON)
        const float32x4_t vzero = vdupq_n_f32(0.0f);
        const float32x4_t vone = vdupq_n_f32(1.0f);
        const float32x4_t vdef = vdupq_n_f32(default_prob);
        for (size_t a = 0; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          const float* __restrict__ lreg = last_regret_f_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          size_t h = 0;
          for (; h + 4 <= H; h += 4) {
            float32x4_t vd = vld1q_f32(rsum + h);
            uint32x4_t mask = vcgtq_f32(vd, vzero);
            float32x4_t safe_d = vbslq_f32(mask, vd, vone);
            float32x4_t vpred = vaddq_f32(vld1q_f32(reg + h), vld1q_f32(lreg + h));
            float32x4_t vpos = vmaxnmq_f32(vpred, vzero);
            float32x4_t vratio = vdivq_f32(vpos, safe_d);
            vst1q_f32(out + h, vbslq_f32(mask, vratio, vdef));
          }
          for (; h < H; ++h) {
            float denom = rsum[h];
            float pred = reg[h] + lreg[h];
            float pos = (pred > 0.0f) ? pred : 0.0f;
            float safe_d = (denom > 0.0f) ? denom : 1.0f;
            float ratio = pos / safe_d;
            out[h] = (denom > 0.0f) ? ratio : default_prob;
          }
        }
#else
        for (size_t a = 0; a < A; ++a) {
          const float* __restrict__ reg = regrets_f_ + a * H;
          const float* __restrict__ lreg = last_regret_f_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          for (size_t h = 0; h < H; ++h) {
            float denom = rsum[h];
            float pred = reg[h] + lreg[h];
            float pos = (pred > 0.0f) ? pred : 0.0f;
            float safe_d = (denom > 0.0f) ? denom : 1.0f;
            float ratio = pos / safe_d;
            out[h] = (denom > 0.0f) ? ratio : default_prob;
          }
        }
#endif
      }
    } else {
      if (!use_prediction || last_regret_ == nullptr) {
        const double* __restrict__ reg0 = regrets_;
        for (size_t h = 0; h < H; ++h) {
          float r = static_cast<float>(reg0[h]);
          rsum[h] = (r > 0.0f) ? r : 0.0f;
        }
        for (size_t a = 1; a < A; ++a) {
          const double* __restrict__ reg = regrets_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float r = static_cast<float>(reg[h]);
            rsum[h] += (r > 0.0f) ? r : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          const double* __restrict__ reg = regrets_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          for (size_t h = 0; h < H; ++h) {
            float denom = rsum[h];
            float r = static_cast<float>(reg[h]);
            float pos = (r > 0.0f) ? r : 0.0f;
            out[h] = (denom > 0.0f) ? (pos / denom) : default_prob;
          }
        }
      } else {
        const double* __restrict__ reg0 = regrets_;
        const double* __restrict__ lreg0 = last_regret_;
        for (size_t h = 0; h < H; ++h) {
          float pred = static_cast<float>(reg0[h] + lreg0[h]);
          rsum[h] = (pred > 0.0f) ? pred : 0.0f;
        }
        for (size_t a = 1; a < A; ++a) {
          const double* __restrict__ reg = regrets_ + a * H;
          const double* __restrict__ lreg = last_regret_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float pred = static_cast<float>(reg[h] + lreg[h]);
            rsum[h] += (pred > 0.0f) ? pred : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          const double* __restrict__ reg = regrets_ + a * H;
          const double* __restrict__ lreg = last_regret_ + a * H;
          float* __restrict__ out = out_strat + a * H;
          for (size_t h = 0; h < H; ++h) {
            float denom = rsum[h];
            float pred = static_cast<float>(reg[h] + lreg[h]);
            float pos = (pred > 0.0f) ? pred : 0.0f;
            out[h] = (denom > 0.0f) ? (pos / denom) : default_prob;
          }
        }
      }
    }
  }

  inline void accumulate_and_update_soa_f(
      const float* __restrict__ strat_soa,
      const float* __restrict__ actor_reach,
      float actor_reach_sum,
      const float* __restrict__ child_utils_soa,
      const float* __restrict__ node_util,
      int iteration,
      int algorithm_id,
      uint16_t updated_action_mask) {
    const size_t A = num_actions_;
    const size_t H = num_hands_;
    if (A == 0 || H == 0) return;

    const bool accum_strategy = (actor_reach_sum > 0.0f);
    float w_stack[1326];
    std::vector<float> w_heap;
    float* __restrict__ w_reach = w_stack;
    if (accum_strategy && __builtin_expect(H > 1326, 0)) {
      w_heap.resize(H);
      w_reach = w_heap.data();
    }

    if (use_float_storage_) {
      if (algorithm_id == 0) {
        if (accum_strategy) {
          const float iter_w = static_cast<float>(iteration);
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            float* __restrict__ ssum = strategy_sum_f_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += w_reach[h] * st[h];
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          float* __restrict__ reg = regrets_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float r = reg[h] + (cu[h] - node_util[h]);
            reg[h] = (r > 0.0f) ? r : 0.0f;
          }
        }
      } else if (algorithm_id == 1) {
        const double t_d = static_cast<double>(iteration);
        const double alpha_pow = std::pow(t_d, 1.5);
        const float alpha_coef = static_cast<float>(alpha_pow / (1.0 + alpha_pow));
        const float beta = 0.5f;
        if (accum_strategy) {
          const float t1 = static_cast<float>(iteration + 1);
          const float iter_w = t1 * t1;
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            float* __restrict__ ssum = strategy_sum_f_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += w_reach[h] * st[h];
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          float* __restrict__ reg = regrets_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            float old_r = reg[h];
            float coef = (old_r > 0.0f) ? alpha_coef : beta;
            reg[h] = old_r * coef + (cu[h] - node_util[h]);
          }
        }
      } else {
        if (accum_strategy) {
          const float tf = static_cast<float>(iteration);
          const float iter_w = tf * tf;
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            float* __restrict__ ssum = strategy_sum_f_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += w_reach[h] * st[h];
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          float* __restrict__ reg = regrets_f_ + a * H;
          if (last_regret_f_ != nullptr) {
            float* __restrict__ lreg = last_regret_f_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              float inst_r = cu[h] - node_util[h];
              float r = reg[h] + inst_r;
              reg[h] = (r > 0.0f) ? r : 0.0f;
              lreg[h] = inst_r;
            }
          } else {
            for (size_t h = 0; h < H; ++h) {
              float inst_r = cu[h] - node_util[h];
              float r = reg[h] + inst_r;
              reg[h] = (r > 0.0f) ? r : 0.0f;
            }
          }
        }
      }
    } else {
      if (algorithm_id == 2 && last_regret_ == nullptr) {
        owned_last_regret_.assign(A * H, 0.0);
        last_regret_ = owned_last_regret_.data();
      }
      if (algorithm_id == 0) {
        if (accum_strategy) {
          const float iter_w = static_cast<float>(iteration);
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            double* __restrict__ ssum = strategy_sum_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += static_cast<double>(w_reach[h]) * static_cast<double>(st[h]);
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          double* __restrict__ reg = regrets_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            double r = reg[h] + static_cast<double>(cu[h] - node_util[h]);
            reg[h] = (r > 0.0) ? r : 0.0;
          }
        }
      } else if (algorithm_id == 1) {
        const double t_d = static_cast<double>(iteration);
        const double alpha_pow = std::pow(t_d, 1.5);
        const double alpha_coef = alpha_pow / (1.0 + alpha_pow);
        const double beta = 0.5;
        if (accum_strategy) {
          const float t1 = static_cast<float>(iteration + 1);
          const float iter_w = t1 * t1;
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            double* __restrict__ ssum = strategy_sum_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += static_cast<double>(w_reach[h]) * static_cast<double>(st[h]);
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          double* __restrict__ reg = regrets_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            double old_r = reg[h];
            double coef = (old_r > 0.0) ? alpha_coef : beta;
            reg[h] = old_r * coef + static_cast<double>(cu[h] - node_util[h]);
          }
        }
      } else {
        if (accum_strategy) {
          const float tf = static_cast<float>(iteration);
          const float iter_w = tf * tf;
          for (size_t h = 0; h < H; ++h) {
            float r = actor_reach[h];
            w_reach[h] = (r > 0.0f) ? (r * iter_w) : 0.0f;
          }
        }
        for (size_t a = 0; a < A; ++a) {
          if ((updated_action_mask & (1u << a)) == 0) continue;
          if (accum_strategy) {
            const float* __restrict__ st = strat_soa + a * H;
            double* __restrict__ ssum = strategy_sum_ + a * H;
            for (size_t h = 0; h < H; ++h) {
              ssum[h] += static_cast<double>(w_reach[h]) * static_cast<double>(st[h]);
            }
          }
          const float* __restrict__ cu = child_utils_soa + a * H;
          double* __restrict__ reg = regrets_ + a * H;
          double* __restrict__ lreg = last_regret_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            double inst_r = static_cast<double>(cu[h] - node_util[h]);
            double r = reg[h] + inst_r;
            reg[h] = (r > 0.0) ? r : 0.0;
            lreg[h] = inst_r;
          }
        }
      }
    }
    current_strategy_valid_ = false;
    average_strategy_valid_ = false;
  }

  inline void accumulate_and_update_soa(const double* strat_soa,
                                        const double* actor_reach,
                                        const double* child_utils_soa,
                                        const double* node_util,
                                        int iteration,
                                        bool use_dcfr) {
    const size_t A = num_actions_;
    const size_t H = num_hands_;
    if (A == 0 || H == 0) return;

    double w_stack[1326];
    std::vector<double> w_heap;
    double* w_reach = w_stack;
    if (__builtin_expect(H > 1326, 0)) {
      w_heap.resize(H);
      w_reach = w_heap.data();
    }

    if (!use_dcfr) {
      const double iter_w = static_cast<double>(iteration);
      for (size_t h = 0; h < H; ++h) {
        double r = actor_reach[h];
        w_reach[h] = (r > 0.0) ? (r * iter_w) : 0.0;
      }
      for (size_t a = 0; a < A; ++a) {
        const double* st = strat_soa + a * H;
        const double* cu = child_utils_soa + a * H;
        if (use_float_storage_) {
          float* ssum = strategy_sum_f_ + a * H;
          float* reg = regrets_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            ssum[h] += static_cast<float>(w_reach[h] * st[h]);
          }
          for (size_t h = 0; h < H; ++h) {
            double r = static_cast<double>(reg[h]) + (cu[h] - node_util[h]);
            reg[h] = (r > 0.0) ? static_cast<float>(r) : 0.0f;
          }
        } else {
          double* ssum = strategy_sum_ + a * H;
          double* reg = regrets_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            ssum[h] += w_reach[h] * st[h];
          }
          for (size_t h = 0; h < H; ++h) {
            double r = reg[h] + (cu[h] - node_util[h]);
            reg[h] = (r > 0.0) ? r : 0.0;
          }
        }
      }
    } else {
      const double t = static_cast<double>(iteration);
      const double alpha_pow = std::pow(t, 1.5);
      const double alpha_coef = alpha_pow / (1.0 + alpha_pow);
      const double beta = 0.5;
      const double t1 = t + 1.0;
      const double iter_w = t1 * t1;
      for (size_t h = 0; h < H; ++h) {
        double r = actor_reach[h];
        w_reach[h] = (r > 0.0) ? (r * iter_w) : 0.0;
      }
      for (size_t a = 0; a < A; ++a) {
        const double* st = strat_soa + a * H;
        const double* cu = child_utils_soa + a * H;
        if (use_float_storage_) {
          float* ssum = strategy_sum_f_ + a * H;
          float* reg = regrets_f_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            ssum[h] += static_cast<float>(w_reach[h] * st[h]);
          }
          for (size_t h = 0; h < H; ++h) {
            double old_r = static_cast<double>(reg[h]);
            double coef = (old_r > 0.0) ? alpha_coef : beta;
            reg[h] = static_cast<float>(old_r * coef + (cu[h] - node_util[h]));
          }
        } else {
          double* ssum = strategy_sum_ + a * H;
          double* reg = regrets_ + a * H;
          for (size_t h = 0; h < H; ++h) {
            ssum[h] += w_reach[h] * st[h];
          }
          for (size_t h = 0; h < H; ++h) {
            double old_r = reg[h];
            double coef = (old_r > 0.0) ? alpha_coef : beta;
            reg[h] = old_r * coef + (cu[h] - node_util[h]);
          }
        }
      }
    }
    current_strategy_valid_ = false;
    average_strategy_valid_ = false;
  }

private:
  void CalculateCurrentStrategy() const;
  void CalculateAverageStrategy() const;

  size_t num_actions_;
  size_t num_hands_;
  double* regrets_ = nullptr;
  double* strategy_sum_ = nullptr;
  double* last_regret_ = nullptr;
  float* regrets_f_ = nullptr;
  float* strategy_sum_f_ = nullptr;
  float* last_regret_f_ = nullptr;
  bool use_float_storage_ = false;
  std::vector<double> owned_data_;
  std::vector<double> owned_last_regret_;
  mutable std::vector<double> current_strategy_;
  mutable std::vector<double> average_strategy_;
  mutable bool current_strategy_valid_ = false;
  mutable bool average_strategy_valid_ = false;
  std::vector<double> expected_values_;
  bool has_evs_ = false;

  DiscountedCfrTrainable(const DiscountedCfrTrainable &) = delete;
  DiscountedCfrTrainable& operator=(const DiscountedCfrTrainable &) = delete;
  DiscountedCfrTrainable(DiscountedCfrTrainable &&) = delete;
  DiscountedCfrTrainable& operator=(DiscountedCfrTrainable &&) = delete;
};

} // namespace solver
} // namespace poker_solver

#endif // POKER_SOLVER_SOLVER_DISCOUNTED_CFR_TRAINABLE_H_
