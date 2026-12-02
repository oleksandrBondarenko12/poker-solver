#include "poker_solver/solver/public_chance_cfr_solver.h"
#include "poker_solver/core/poker_card.h"
#include "poker_solver/core/solver_math_utils.h"
#include "poker_solver/tree/scenario_game_rule.h"
#include "poker_solver/solver/discounted_cfr_engine.h"
#include "poker_solver/solver/information_set_strategy.h"
#include "poker_solver/core/combinatorial_subsets.h"
#include "poker_solver/core/canonical_flop_isomorphism.h"
#include "poker_solver/solver/exploitability_calculator.h"

#include <algorithm>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <omp.h>
#include <stdexcept>
#include <vector>

namespace poker_solver {
namespace solver {

namespace {
constexpr size_t kMaxHands = 1326;
constexpr size_t kMaxActions = 10;

inline float mul_reach_and_max(const float * __restrict__ a,
                               const float * __restrict__ b,
                               float * __restrict__ out,
                               size_t n) {
#if defined(__ARM_NEON)
  float32x4_t vmax0 = vdupq_n_f32(0.0f);
  float32x4_t vmax1 = vdupq_n_f32(0.0f);
  size_t h = 0;
  for (; h + 8 <= n; h += 8) {
    float32x4_t va0 = vld1q_f32(a + h);
    float32x4_t vb0 = vld1q_f32(b + h);
    float32x4_t va1 = vld1q_f32(a + h + 4);
    float32x4_t vb1 = vld1q_f32(b + h + 4);
    float32x4_t vp0 = vmulq_f32(va0, vb0);
    float32x4_t vp1 = vmulq_f32(va1, vb1);
    vst1q_f32(out + h, vp0);
    vst1q_f32(out + h + 4, vp1);
    vmax0 = vmaxnmq_f32(vmax0, vp0);
    vmax1 = vmaxnmq_f32(vmax1, vp1);
  }
  for (; h + 4 <= n; h += 4) {
    float32x4_t vp = vmulq_f32(vld1q_f32(a + h), vld1q_f32(b + h));
    vst1q_f32(out + h, vp);
    vmax0 = vmaxnmq_f32(vmax0, vp);
  }
  float m = vmaxvq_f32(vmaxnmq_f32(vmax0, vmax1));
  for (; h < n; ++h) {
    float p = a[h] * b[h];
    out[h] = p;
    if (p > m) m = p;
  }
  return m;
#else
  float m0 = 0.0f, m1 = 0.0f, m2 = 0.0f, m3 = 0.0f;
  size_t h = 0;
  for (; h + 4 <= n; h += 4) {
    float p0 = a[h + 0] * b[h + 0];
    float p1 = a[h + 1] * b[h + 1];
    float p2 = a[h + 2] * b[h + 2];
    float p3 = a[h + 3] * b[h + 3];
    out[h + 0] = p0;
    out[h + 1] = p1;
    out[h + 2] = p2;
    out[h + 3] = p3;
    m0 = (p0 > m0) ? p0 : m0;
    m1 = (p1 > m1) ? p1 : m1;
    m2 = (p2 > m2) ? p2 : m2;
    m3 = (p3 > m3) ? p3 : m3;
  }
  for (; h < n; ++h) {
    float p = a[h] * b[h];
    out[h] = p;
    m0 = (p > m0) ? p : m0;
  }
  float ma = (m0 > m1) ? m0 : m1;
  float mb = (m2 > m3) ? m2 : m3;
  return (ma > mb) ? ma : mb;
#endif
}

inline float array_max_f(const float * __restrict__ a, size_t n) {
#if defined(__ARM_NEON)
  float32x4_t vmax0 = vdupq_n_f32(0.0f);
  float32x4_t vmax1 = vdupq_n_f32(0.0f);
  size_t h = 0;
  for (; h + 8 <= n; h += 8) {
    vmax0 = vmaxnmq_f32(vmax0, vld1q_f32(a + h));
    vmax1 = vmaxnmq_f32(vmax1, vld1q_f32(a + h + 4));
  }
  for (; h + 4 <= n; h += 4) {
    vmax0 = vmaxnmq_f32(vmax0, vld1q_f32(a + h));
  }
  float m = vmaxvq_f32(vmaxnmq_f32(vmax0, vmax1));
  for (; h < n; ++h) {
    float v = a[h];
    if (v > m) m = v;
  }
  return m;
#else
  float m0 = 0.0f, m1 = 0.0f, m2 = 0.0f, m3 = 0.0f;
  size_t h = 0;
  for (; h + 4 <= n; h += 4) {
    float v0 = a[h + 0];
    float v1 = a[h + 1];
    float v2 = a[h + 2];
    float v3 = a[h + 3];
    m0 = (v0 > m0) ? v0 : m0;
    m1 = (v1 > m1) ? v1 : m1;
    m2 = (v2 > m2) ? v2 : m2;
    m3 = (v3 > m3) ? v3 : m3;
  }
  for (; h < n; ++h) {
    float v = a[h];
    m0 = (v > m0) ? v : m0;
  }
  float ma = (m0 > m1) ? m0 : m1;
  float mb = (m2 > m3) ? m2 : m3;
  return (ma > mb) ? ma : mb;
#endif
}

inline float mask_reach_and_max(const float * __restrict__ reach,
                                const uint64_t * __restrict__ masks,
                                uint64_t card_bit,
                                float * __restrict__ out,
                                size_t n) {
  float m0 = 0.0f, m1 = 0.0f, m2 = 0.0f, m3 = 0.0f;
  size_t h = 0;
  for (; h + 4 <= n; h += 4) {
    float r0 = ((masks[h + 0] & card_bit) == 0ULL) ? reach[h + 0] : 0.0f;
    float r1 = ((masks[h + 1] & card_bit) == 0ULL) ? reach[h + 1] : 0.0f;
    float r2 = ((masks[h + 2] & card_bit) == 0ULL) ? reach[h + 2] : 0.0f;
    float r3 = ((masks[h + 3] & card_bit) == 0ULL) ? reach[h + 3] : 0.0f;
    out[h + 0] = r0;
    out[h + 1] = r1;
    out[h + 2] = r2;
    out[h + 3] = r3;
    m0 = (r0 > m0) ? r0 : m0;
    m1 = (r1 > m1) ? r1 : m1;
    m2 = (r2 > m2) ? r2 : m2;
    m3 = (r3 > m3) ? r3 : m3;
  }
  for (; h < n; ++h) {
    float r = ((masks[h] & card_bit) == 0ULL) ? reach[h] : 0.0f;
    out[h] = r;
    m0 = (r > m0) ? r : m0;
  }
  float ma = (m0 > m1) ? m0 : m1;
  float mb = (m2 > m3) ? m2 : m3;
  return (ma > mb) ? ma : mb;
}

const std::vector<uint64_t> &get_all_raw_flops() {
  static const std::vector<uint64_t> flops = []() {
    std::vector<uint64_t> result;
    result.reserve(22100);
    for (int a = 0; a < 52; ++a) {
      for (int b = a + 1; b < 52; ++b) {
        for (int c = b + 1; c < 52; ++c) {
          result.push_back((1ULL << a) | (1ULL << b) | (1ULL << c));
        }
      }
    }
    return result;
  }();
  return flops;
}

std::vector<uint64_t> build_raw_flops_for_board(uint64_t clean_board_mask,
                                                double &out_possible_deals) {
  int avail[52];
  int num_avail = 0;
  for (int c = 0; c < 52; ++c) {
    if ((clean_board_mask & (1ULL << c)) == 0) {
      avail[num_avail++] = c;
    }
  }
  std::vector<uint64_t> result;
  if (num_avail < 3) {
    out_possible_deals = 1.0;
    return result;
  }
  result.reserve(static_cast<size_t>(num_avail * (num_avail - 1) * (num_avail - 2) / 6));
  for (int i = 0; i < num_avail; ++i) {
    for (int j = i + 1; j < num_avail; ++j) {
      for (int k = j + 1; k < num_avail; ++k) {
        result.push_back((1ULL << avail[i]) | (1ULL << avail[j]) | (1ULL << avail[k]));
      }
    }
  }
  int remaining = num_avail - 4;
  out_possible_deals =
      (remaining >= 3)
          ? static_cast<double>(remaining * (remaining - 1) * (remaining - 2) / 6)
          : 1.0;
  return result;
}
} // namespace

CfrPlusSolver::CfrPlusSolver(std::shared_ptr<tree::GameTree> game_tree,
                       std::shared_ptr<ranges::PrivateHandManager> phm,
                       std::shared_ptr<ranges::RiverRangeManager> rrm,
                       const config::Rule &rule, Config solver_config)
    : Solver(std::move(game_tree)), phm_(std::move(phm)), rrm_(std::move(rrm)),
      deck_(rule.GetDeck()), config_(std::move(solver_config)),
      initial_board_mask_(
          core::Card::CardIntsToUint64(rule.GetInitialBoardCardsInt())),
      initial_pot_(rule.GetInitialPot()) {}

void CfrPlusSolver::preallocate_trainables(core::NodeRef node) {
  // Deprecated, allocating dynamically on the fly
}

void CfrPlusSolver::exchange_suit(double *utility, size_t num_hands, int player,
                              int suit1, int suit2) const {
  if (suit1 == suit2)
    return;
  const auto &swap_indices = phm_->GetSuitSwapIndices(player, suit1, suit2);
  double backup[kMaxHands];
  std::copy(utility, utility + num_hands, backup);

  for (size_t i = 0; i < num_hands; ++i) {
    int idx = swap_indices[i];
    utility[i] = (idx != -1) ? backup[idx] : 0.0;
  }
}

void CfrPlusSolver::train() {
  stop_signal_ = false;
  evs_calculated_ = false;
  completed_iterations_ = 0;
  if (config_.iteration_limit <= 0) {
    return;
  }

  effective_algorithm_ = config_.algorithm;
  if (effective_algorithm_ == SolverAlgorithm::kCfrPlus) {
    if (config_.use_dcfr || (std::getenv("USE_DCFR") != nullptr)) {
      effective_algorithm_ = SolverAlgorithm::kDcfr;
    } else if (std::getenv("USE_PCFR_PLUS") != nullptr) {
      effective_algorithm_ = SolverAlgorithm::kPcfrPlus;
    }
  }
  effective_use_dcfr_ = (effective_algorithm_ == SolverAlgorithm::kDcfr);
  effective_enable_rbp_ = config_.enable_rbp || (std::getenv("USE_RBP") != nullptr);

  if (config_.num_threads > 0)
    omp_set_num_threads(config_.num_threads);
  else
    omp_set_num_threads(1);

  std::vector<std::vector<double>> initial_reach_probs(num_players_);
  std::vector<std::vector<float>> initial_reach_probs_f(num_players_);
  for (size_t p = 0; p < num_players_; ++p) {
    initial_reach_probs[p] = phm_->GetInitialReachProbs(p);
    initial_reach_probs_f[p].resize(initial_reach_probs[p].size());
    for (size_t h = 0; h < initial_reach_probs[p].size(); ++h) {
      initial_reach_probs_f[p][h] = static_cast<float>(initial_reach_probs[p][h]);
    }
  }

  game_tree_->preallocate_flat_trainables(
      initial_board_mask_, *phm_,
      effective_algorithm_ == SolverAlgorithm::kPcfrPlus);
  rrm_->precompute_compact_river_cache(
      initial_board_mask_, phm_->GetPlayerRange(0), phm_->GetPlayerRange(1));

  for (int i = 1; i <= config_.iteration_limit; ++i) {
    if (stop_signal_)
      break;
    completed_iterations_ = i;
    if ((i % 10 == 0 || i == config_.iteration_limit) && config_.progress_callback)
      config_.progress_callback(i);

    for (int traverser = 0; traverser < static_cast<int>(num_players_);
         ++traverser) {
      float root_utility[kMaxHands];
      cfr_train_utility(game_tree_->GetRoot(), initial_reach_probs_f[0].data(),
                        initial_reach_probs_f[1].data(), traverser, i,
                        initial_board_mask_, true, root_utility);
    }

    if ((config_.target_exploitability > 0.0 || config_.exploitability_callback) &&
        (i % config_.exploitability_interval == 0 || i == config_.iteration_limit)) {
      BestResponseCalculator br_calc(game_tree_, phm_, rrm_, initial_board_mask_);
      double current_exp = br_calc.compute_exploitability(initial_reach_probs, initial_pot_);
      last_exploitability_ = current_exp;
      std::cout << "[Iteration " << i << "] Exploitability: " << std::fixed << std::setprecision(4)
                << current_exp << "%" << std::endl;
      if (config_.exploitability_callback) {
        config_.exploitability_callback(i, current_exp);
      }
      if (config_.target_exploitability > 0.0 && current_exp <= config_.target_exploitability) {
        std::cout << "Target exploitability reached: " << std::fixed << std::setprecision(4)
                  << current_exp << "% <= " << config_.target_exploitability
                  << "% at iteration " << i << std::endl;
        break;
      }
    }
  }
}

std::vector<double> CfrPlusSolver::compute_ev() {
  game_tree_->preallocate_flat_trainables(initial_board_mask_, *phm_);
  rrm_->precompute_compact_river_cache(
      initial_board_mask_, phm_->GetPlayerRange(0), phm_->GetPlayerRange(1));

  std::vector<std::vector<double>> initial_reach_probs(num_players_);
  for (size_t p = 0; p < num_players_; ++p)
    initial_reach_probs[p] = phm_->GetInitialReachProbs(p);

  double valid_deal_mass = phm_->CalculateValidDealMass(initial_reach_probs);

  std::vector<double> results(num_players_, 0.0);
  for (int traverser = 0; traverser < static_cast<int>(num_players_);
       ++traverser) {
    double evs[kMaxHands] = {0};
    cfr_utility(game_tree_->GetRoot(), initial_reach_probs[0].data(),
                initial_reach_probs[1].data(), traverser, 1,
                initial_board_mask_, true, true, evs);

    double unnormalized_ev = 0.0;
    for (size_t i = 0; i < phm_->GetPlayerRange(traverser).size(); ++i) {
      unnormalized_ev += initial_reach_probs[traverser][i] * evs[i];
    }
    if (valid_deal_mass > 1e-12) {
      unnormalized_ev /= valid_deal_mass;
    }
    results[traverser] = unnormalized_ev;
  }
  evs_calculated_ = true;
  return results;
}

double CfrPlusSolver::compute_exploitability() const {
  std::vector<std::vector<double>> initial_reach_probs(num_players_);
  for (size_t p = 0; p < num_players_; ++p) {
    initial_reach_probs[p] = phm_->GetInitialReachProbs(p);
  }
  BestResponseCalculator br_calc(game_tree_, phm_, rrm_, initial_board_mask_);
  return br_calc.compute_exploitability(initial_reach_probs, initial_pot_);
}

void CfrPlusSolver::stop() { stop_signal_ = true; }

json CfrPlusSolver::dump_strategy(bool dump_evs, int max_depth, int max_chance_outcomes) const {
  if (dump_evs && !evs_calculated_) {
    const_cast<CfrPlusSolver *>(this)->compute_ev();
  }
  // The root JSON is the root tree node itself
  json result =
      dump_strategy_recursive(game_tree_->GetRoot(), dump_evs, 0, max_depth, initial_board_mask_, max_chance_outcomes);

  result["metadata"]["dump_evs"] = dump_evs;
  std::vector<std::string> init_board;
  for (const auto &card : core::Card::Uint64ToCards(initial_board_mask_)) {
    init_board.push_back(card.ToString());
  }
  result["metadata"]["initial_board"] = init_board;

  // Add ranges
  json ranges_array = json::array();
  for (size_t p = 0; p < num_players_; ++p) {
    json range_json = json::array();
    for (const auto &combo : phm_->GetPlayerRange(p)) {
      range_json.push_back(combo.ToString());
    }
    ranges_array.push_back(range_json);
  }
  result["ranges"] = ranges_array;

  return result;
}

json CfrPlusSolver::dump_strategy_recursive(core::NodeRef node, bool dump_evs,
                                         int current_depth,
                                         int max_depth,
                                         uint64_t current_board_mask,
                                         int max_chance_outcomes) const {
  if (node == core::kNullNode)
    return json::object();

  json result = json::object();

  if (node.type == core::GameTreeNodeType::kAction) {
    result["node_type"] = "Action";
    result["round"] = core::GameTreeNode::GameRoundToString(game_tree_->GetActionRound(node.index));
    int player = game_tree_->GetActionPlayer(node.index);
    result["player"] = player;
    result["pot"] = game_tree_->GetActionPot(node.index);

    std::vector<std::string> current_board;
    for (const auto &card : core::Card::Uint64ToCards(current_board_mask)) {
      current_board.push_back(card.ToString());
    }
    result["board"] = current_board;

    auto edges = game_tree_->GetActionEdges(node.index);
    size_t num_actions = edges.size();
    size_t acting_player_num_hands = phm_->GetPlayerRange(player).size();

    json actions_array = json::array();
    for (const auto &edge : edges) {
      actions_array.push_back(edge.action.ToString());
    }
    result["actions"] = actions_array;

    auto trainable = game_tree_->GetTrainable(
        node.index, current_board_mask, num_actions, acting_player_num_hands);
    if (trainable) {
      result["strategy"] = trainable->DumpStrategy(dump_evs);
    }

    if (max_depth == -1 || current_depth < max_depth) {
      json children = json::array();
      for (const auto &edge : edges) {
        json child_obj = json::object();
        child_obj["action"] = edge.action.ToString();
        child_obj["node"] = dump_strategy_recursive(
            edge.child, dump_evs, current_depth + 1, max_depth, current_board_mask, max_chance_outcomes);
        children.push_back(child_obj);
      }
      result["children"] = children;
    }
  } else if (node.type == core::GameTreeNodeType::kChance) {
    result["node_type"] = "Chance";
    result["round"] = core::GameTreeNode::GameRoundToString(game_tree_->GetChanceRound(node.index));
    std::vector<std::string> current_board;
    for (const auto &card : core::Card::Uint64ToCards(current_board_mask)) {
      current_board.push_back(card.ToString());
    }
    result["board"] = current_board;

    if (max_depth == -1 || current_depth < max_depth) {
      json children = json::array();
      core::NodeRef child_node = game_tree_->GetChanceChild(node.index);
      if (child_node != core::kNullNode) {
        core::GameRound round_after_chance = game_tree_->GetChanceRound(node.index);
        int num_cards_to_deal =
            (round_after_chance == core::GameRound::kFlop) ? 3 : 1;

        if (num_cards_to_deal == 3) {
          const bool no_flop_iso = (std::getenv("NO_FLOP_ISO") != nullptr);
          const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
          const bool use_flop_iso =
              !no_flop_iso && (clean_board == 0ULL) && phm_->IsAllSuitsSymmetric();

          if (use_flop_iso) {
            const auto &canonical_flops = utils::FlopIsomorphism::GetCanonicalFlops();
            int dumped_flops = 0;
            for (const auto &flop : canonical_flops) {
              if (max_chance_outcomes > 0 && dumped_flops >= max_chance_outcomes) {
                break;
              }
              uint64_t outcome_board_mask = flop.first;
              uint64_t next_board_mask = current_board_mask | outcome_board_mask;
              std::string deal_str = "deal:";
              for (int c : core::Card::Uint64ToCardInts(outcome_board_mask)) {
                deal_str += core::Card::IntToString(c);
              }
              json child_obj = json::object();
              child_obj["action"] = deal_str;
              child_obj["node"] = dump_strategy_recursive(
                  child_node, dump_evs, current_depth + 1, max_depth, next_board_mask, max_chance_outcomes);
              children.push_back(child_obj);
              dumped_flops++;
            }
          } else {
            double unused_deals = 1.0;
            std::vector<uint64_t> local_flops;
            if (clean_board != 0ULL) {
              local_flops = build_raw_flops_for_board(clean_board, unused_deals);
            }
            const std::vector<uint64_t> &raw_flops =
                (clean_board == 0ULL) ? get_all_raw_flops() : local_flops;
            int dumped_flops = 0;
            for (uint64_t outcome_board_mask : raw_flops) {
              if (max_chance_outcomes > 0 && dumped_flops >= max_chance_outcomes) {
                break;
              }
              uint64_t next_board_mask = current_board_mask | outcome_board_mask;
              std::string deal_str = "deal:";
              for (int c : core::Card::Uint64ToCardInts(outcome_board_mask)) {
                deal_str += core::Card::IntToString(c);
              }
              json child_obj = json::object();
              child_obj["action"] = deal_str;
              child_obj["node"] = dump_strategy_recursive(
                  child_node, dump_evs, current_depth + 1, max_depth, next_board_mask, max_chance_outcomes);
              children.push_back(child_obj);
              dumped_flops++;
            }
          }
        } else {
          std::vector<int> available_card_indices;
          available_card_indices.reserve(52);
          for (int i = 0; i < 52; ++i) {
            if (!core::Card::DoBoardsOverlap(1ULL << i, current_board_mask)) {
              available_card_indices.push_back(i);
            }
          }
          uint64_t turn_card_code = (current_board_mask >> 52) & 0x3FULL;
          uint64_t prior_street_mask =
              (turn_card_code > 0)
                  ? ((current_board_mask & 0x000FFFFFFFFFFFFFULL) &
                     ~(1ULL << (turn_card_code - 1)))
                  : initial_board_mask_;
          std::array<int, 4> initial_iso =
              utils::FlopIsomorphism::GetSuitIsoOffset(prior_street_mask);
          std::array<int, 4> current_iso_offset =
              utils::FlopIsomorphism::GetSuitIsoOffset(current_board_mask);
          for (int s = 0; s < 4; ++s) {
            if (current_iso_offset[s] < 0) {
              int canon = s + current_iso_offset[s];
              int initial_canon = (initial_iso[s] < 0) ? (s + initial_iso[s]) : s;
              int initial_canon_target =
                  (initial_iso[canon] < 0) ? (canon + initial_iso[canon]) : canon;
              if (initial_canon != initial_canon_target ||
                  !phm_->IsSuitPairSymmetric(canon, s)) {
                current_iso_offset[s] = 0;
              }
            }
          }

          // Group available canonical cards by rank (12 down to 0: Ace down to 2)
          std::vector<std::vector<int>> canonical_cards_by_rank(13);
          for (int card_int : available_card_indices) {
            int suit = card_int % 4;
            if (current_iso_offset[suit] >= 0) {
              int rank = card_int / 4;
              canonical_cards_by_rank[rank].push_back(card_int);
            }
          }

          std::vector<int> deals_to_dump;
          if (max_chance_outcomes <= 0) {
            // Dump all canonical deals for all ranks
            for (int r = 12; r >= 0; --r) {
              for (int c : canonical_cards_by_rank[r]) {
                deals_to_dump.push_back(c);
              }
            }
          } else {
            // Distribute outcomes across all 13 ranks (A down to 2) so all ranks are represented
            int cards_per_rank = std::max(1, max_chance_outcomes / 13);
            for (int r = 12; r >= 0 && static_cast<int>(deals_to_dump.size()) < max_chance_outcomes; --r) {
              int taken = 0;
              for (int c : canonical_cards_by_rank[r]) {
                if (taken >= cards_per_rank) break;
                deals_to_dump.push_back(c);
                taken++;
                if (static_cast<int>(deals_to_dump.size()) >= max_chance_outcomes) break;
              }
            }
            // If quota remains, fill with any remaining canonical cards
            if (static_cast<int>(deals_to_dump.size()) < max_chance_outcomes) {
              for (int r = 12; r >= 0 && static_cast<int>(deals_to_dump.size()) < max_chance_outcomes; --r) {
                for (int c : canonical_cards_by_rank[r]) {
                  if (std::find(deals_to_dump.begin(), deals_to_dump.end(), c) == deals_to_dump.end()) {
                    deals_to_dump.push_back(c);
                    if (static_cast<int>(deals_to_dump.size()) >= max_chance_outcomes) break;
                  }
                }
              }
            }
          }

          for (int card_int : deals_to_dump) {
            uint64_t next_board_mask = core::encode_next_board_mask(
                current_board_mask, round_after_chance, card_int);
            json child_obj = json::object();
            child_obj["action"] = "deal:" + core::Card::IntToString(card_int);
            child_obj["node"] = dump_strategy_recursive(
              child_node, dump_evs, current_depth + 1, max_depth, next_board_mask, max_chance_outcomes);
            children.push_back(child_obj);
          }
        }
      }
      result["children"] = children;
    }
  } else if (node.type == core::GameTreeNodeType::kTerminal) {
    result["node_type"] = "Terminal";
    result["pot"] = game_tree_->GetTerminalPot(node.index);
    std::vector<std::string> current_board;
    for (const auto &card : core::Card::Uint64ToCards(current_board_mask)) {
      current_board.push_back(card.ToString());
    }
    result["board"] = current_board;
  } else if (node.type == core::GameTreeNodeType::kShowdown) {
    result["node_type"] = "Showdown";
    result["pot"] = game_tree_->GetShowdownPot(node.index);
    std::vector<std::string> current_board;
    for (const auto &card : core::Card::Uint64ToCards(current_board_mask)) {
      current_board.push_back(card.ToString());
    }
    result["board"] = current_board;
  }

  return result;
}

void CfrPlusSolver::cfr_utility(core::NodeRef node, const double *reach_probs_0,
                             const double *reach_probs_1, int traverser,
                             int iteration, uint64_t current_board_mask,
                             bool is_top_chance, bool use_average_strategy,
                             double *out_utility) {
  if (node == core::kNullNode)
    return;
  switch (node.type) {
  case core::GameTreeNodeType::kTerminal:
    cfr_terminal_node(node.index, reach_probs_0, reach_probs_1, traverser,
                      current_board_mask, out_utility);
    break;
  case core::GameTreeNodeType::kShowdown:
    cfr_showdown_node(node.index, reach_probs_0, reach_probs_1, traverser,
                      current_board_mask, out_utility);
    break;
  case core::GameTreeNodeType::kChance:
    cfr_chance_node(node.index, reach_probs_0, reach_probs_1, traverser,
                    iteration, current_board_mask, is_top_chance,
                    use_average_strategy, out_utility);
    break;
  case core::GameTreeNodeType::kAction:
    cfr_action_node(node.index, reach_probs_0, reach_probs_1, traverser,
                    iteration, current_board_mask, is_top_chance,
                    use_average_strategy, out_utility);
    break;
  }
}

void CfrPlusSolver::cfr_action_node(uint32_t node_idx, const double *reach_probs_0,
                                 const double *reach_probs_1, int traverser,
                                 int iteration, uint64_t current_board_mask,
                                 bool is_top_chance, bool use_average_strategy,
                                 double *out_utility) {

  size_t acting_player = game_tree_->GetActionPlayer(node_idx);
  auto edges = game_tree_->GetActionEdges(node_idx);
  size_t num_actions = edges.size();

  size_t traverser_num_hands = phm_->num_hands(traverser);
  std::fill_n(out_utility, traverser_num_hands, 0.0);

  size_t acting_player_num_hands = phm_->num_hands(acting_player);
  if (num_actions == 0 || acting_player_num_hands == 0)
    return;

  if (__builtin_expect(num_actions > kMaxActions, 0)) {
    throw std::runtime_error("Exceeded kMaxActions limit in cfr_action_node!");
  }

  auto trainable = game_tree_->get_trainable_fast(
      node_idx, current_board_mask, num_actions, acting_player_num_hands);

  double strat_soa[kMaxActions * kMaxHands];
  const bool is_dcfr_trainable = trainable->is_discounted_cfr();
  const std::vector<double>* legacy_strat_ptr = nullptr;
  if (is_dcfr_trainable) {
    auto* dcfr = static_cast<DiscountedCfrTrainable*>(trainable);
    if (use_average_strategy) {
      dcfr->compute_average_strategy_soa(strat_soa);
    } else {
      dcfr->compute_current_strategy_soa(strat_soa);
    }
  } else {
    const std::vector<double>& legacy_strat =
        use_average_strategy ? trainable->GetAverageStrategy()
                             : trainable->GetCurrentStrategy();
    legacy_strat_ptr = &legacy_strat;
    for (size_t h = 0; h < acting_player_num_hands; ++h) {
      for (size_t a = 0; a < num_actions; ++a) {
        strat_soa[a * acting_player_num_hands + h] =
            legacy_strat[h * num_actions + a];
      }
    }
  }

  const double *actor_reach =
      (acting_player == 0) ? reach_probs_0 : reach_probs_1;
  const double *non_actor_reach =
      (acting_player == 0) ? reach_probs_1 : reach_probs_0;

  bool non_actor_checked = false;
  double non_actor_reach_sum = 0.0;
  auto has_non_actor_reach = [&]() -> bool {
    if (!non_actor_checked) {
      const size_t non_actor_hands = phm_->num_hands(1 - acting_player);
      double s = 0.0;
      for (size_t h = 0; h < non_actor_hands; ++h) {
        s += non_actor_reach[h];
      }
      non_actor_reach_sum = s;
      non_actor_checked = true;
    }
    return non_actor_reach_sum > 0.0;
  };

  if (acting_player != static_cast<size_t>(traverser)) {
    double child_util[kMaxHands];
    double next_reach_acting[kMaxHands];
    for (size_t a = 0; a < num_actions; ++a) {
      if (edges[a].child == core::kNullNode) {
        continue;
      }
      const double *strat_a = strat_soa + a * acting_player_num_hands;
      double acting_reach_sum = 0.0;
      for (size_t h = 0; h < acting_player_num_hands; ++h) {
        double nr = actor_reach[h] * strat_a[h];
        next_reach_acting[h] = nr;
        acting_reach_sum += nr;
      }
      if (acting_reach_sum == 0.0 && (use_average_strategy || !has_non_actor_reach())) {
        continue;
      }
      const double *next_r0 = (acting_player == 0) ? next_reach_acting : reach_probs_0;
      const double *next_r1 = (acting_player == 1) ? next_reach_acting : reach_probs_1;
      cfr_utility(edges[a].child, next_r0, next_r1, traverser, iteration,
                  current_board_mask, is_top_chance, use_average_strategy, child_util);
      for (size_t h = 0; h < traverser_num_hands; ++h) {
        out_utility[h] += child_util[h];
      }
    }
    return;
  }

  double child_utils[kMaxActions * kMaxHands];
  double next_reach_acting[kMaxHands];

  for (size_t a = 0; a < num_actions; ++a) {
    double *cu = child_utils + a * traverser_num_hands;
    if (edges[a].child == core::kNullNode) {
      std::fill_n(cu, traverser_num_hands, 0.0);
      continue;
    }
    const double *strat_a = strat_soa + a * acting_player_num_hands;
    double acting_reach_sum = 0.0;
    for (size_t h = 0; h < acting_player_num_hands; ++h) {
      double nr = actor_reach[h] * strat_a[h];
      next_reach_acting[h] = nr;
      acting_reach_sum += nr;
    }
    if (acting_reach_sum == 0.0 && !has_non_actor_reach()) {
      std::fill_n(cu, traverser_num_hands, 0.0);
      continue;
    }
    const double *next_r0 = (acting_player == 0) ? next_reach_acting : reach_probs_0;
    const double *next_r1 = (acting_player == 1) ? next_reach_acting : reach_probs_1;
    cfr_utility(edges[a].child, next_r0, next_r1, traverser, iteration,
                current_board_mask, is_top_chance, use_average_strategy, cu);
  }

  for (size_t a = 0; a < num_actions; ++a) {
    const double *strat_a = strat_soa + a * traverser_num_hands;
    const double *cu = child_utils + a * traverser_num_hands;
    for (size_t h = 0; h < traverser_num_hands; ++h) {
      out_utility[h] += strat_a[h] * cu[h];
    }
  }

  if (!use_average_strategy) {
    if (is_dcfr_trainable) {
      static_cast<DiscountedCfrTrainable*>(trainable)->accumulate_and_update_soa(
          strat_soa, actor_reach, child_utils, out_utility, iteration, effective_use_dcfr_);
    } else {
      size_t total_regrets = num_actions * acting_player_num_hands;
      double weighted_regrets[kMaxActions * kMaxHands];
      for (size_t h = 0; h < acting_player_num_hands; ++h) {
        for (size_t a = 0; a < num_actions; ++a) {
          weighted_regrets[h * num_actions + a] =
              child_utils[a * acting_player_num_hands + h] - out_utility[h];
        }
      }
      trainable->AccumulateAverageStrategy(*legacy_strat_ptr, actor_reach, iteration);
      trainable->UpdateRegrets(weighted_regrets, total_regrets, iteration);
    }
  } else {
    int opponent_player = 1 - static_cast<int>(acting_player);
    size_t oppo_hands = phm_->num_hands(opponent_player);
    const uint64_t *oppo_masks = phm_->hand_masks(opponent_player);
    const uint8_t *oppo_c1 = phm_->hand_card1(opponent_player);
    const uint8_t *oppo_c2 = phm_->hand_card2(opponent_player);
    const double *oppo_reach = non_actor_reach;

    double oppo_sum = 0.0;
    double oppo_card_sum[52] = {0.0};
    for (size_t oh = 0; oh < oppo_hands; ++oh) {
      if (core::Card::DoBoardsOverlap(oppo_masks[oh], current_board_mask))
        continue;
      double p = oppo_reach[oh];
      oppo_sum += p;
      oppo_card_sum[oppo_c1[oh]] += p;
      oppo_card_sum[oppo_c2[oh]] += p;
    }

    const uint64_t *act_masks = phm_->hand_masks(acting_player);
    const uint8_t *act_c1 = phm_->hand_card1(acting_player);
    const uint8_t *act_c2 = phm_->hand_card2(acting_player);
    const int *same_opp = phm_->same_hand_opp_indices(acting_player);
    const double reach_eps = std::max(oppo_sum * 1e-12, 1e-300);

    std::vector<double> evs(num_actions * acting_player_num_hands);
    for (size_t h = 0; h < acting_player_num_hands; ++h) {
      if (core::Card::DoBoardsOverlap(act_masks[h], current_board_mask)) {
        for (size_t a = 0; a < num_actions; ++a) {
          evs[h * num_actions + a] = 0.0;
        }
        continue;
      }
      int opp_idx = same_opp[h];
      double same_prob = (opp_idx >= 0) ? oppo_reach[opp_idx] : 0.0;
      double compat_oppo_reach = oppo_sum -
                                 oppo_card_sum[act_c1[h]] -
                                 oppo_card_sum[act_c2[h]] +
                                 same_prob;

      if (compat_oppo_reach > reach_eps) {
        for (size_t a = 0; a < num_actions; ++a) {
          evs[h * num_actions + a] =
              child_utils[a * acting_player_num_hands + h] / compat_oppo_reach;
        }
      } else {
        for (size_t a = 0; a < num_actions; ++a) {
          evs[h * num_actions + a] = 0.0;
        }
      }
    }
    trainable->SetEv(evs);
  }
}

void CfrPlusSolver::cfr_chance_node(uint32_t node_idx, const double *reach_probs_0,
                                 const double *reach_probs_1, int traverser,
                                 int iteration, uint64_t current_board_mask,
                                 bool is_top_chance, bool use_average_strategy,
                                 double *out_utility) {

  core::NodeRef child = game_tree_->GetChanceChild(node_idx);
  core::GameRound round_after_chance = game_tree_->GetChanceRound(node_idx);
  int num_cards_to_deal =
      (round_after_chance == core::GameRound::kFlop) ? 3 : 1;

  size_t traverser_num_hands = phm_->GetPlayerRange(traverser).size();
  std::fill_n(out_utility, traverser_num_hands, 0.0);

  if (num_cards_to_deal == 3) {
    const bool no_flop_iso = (std::getenv("NO_FLOP_ISO") != nullptr);
    const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
    const bool use_flop_iso =
        !no_flop_iso && (clean_board == 0ULL) && phm_->IsAllSuitsSymmetric();

    if (use_flop_iso) {
      const auto &canonical_flops = utils::FlopIsomorphism::GetCanonicalFlops();
      const auto &flop_perm_counts =
          utils::FlopIsomorphism::GetCanonicalFlopPermCounts();

      const auto &traverser_range = phm_->GetPlayerRange(traverser);
      int card_pair_to_index[52 * 52];
      std::fill_n(card_pair_to_index, 52 * 52, -1);
      for (size_t h = 0; h < traverser_num_hands; ++h) {
        int c1 = traverser_range[h].Card1Int();
        int c2 = traverser_range[h].Card2Int();
        if (c1 > c2)
          std::swap(c1, c2);
        card_pair_to_index[c1 * 52 + c2] = static_cast<int>(h);
      }

      int mapped_hands[24][kMaxHands];
      for (int p = 0; p < 24; ++p) {
        const auto &perm = utils::FlopIsomorphism::get_permutation_by_index(p);
        for (size_t h = 0; h < traverser_num_hands; ++h) {
          int c1 = traverser_range[h].Card1Int();
          int c2 = traverser_range[h].Card2Int();
          int mc1 = (c1 / 4) * 4 + perm[c1 % 4];
          int mc2 = (c2 / 4) * 4 + perm[c2 % 4];
          if (mc1 > mc2)
            std::swap(mc1, mc2);
          mapped_hands[p][h] = card_pair_to_index[mc1 * 52 + mc2];
        }
      }

      if (is_top_chance && config_.num_threads > 1 && canonical_flops.size() > 1) {
#pragma omp parallel
        {
          double thread_utility[kMaxHands];
          std::fill_n(thread_utility, traverser_num_hands, 0.0);
          double child_ev[kMaxHands];

#pragma omp for schedule(dynamic) nowait
          for (size_t i = 0; i < canonical_flops.size(); ++i) {
            uint64_t outcome_board_mask = canonical_flops[i].first;
            uint64_t next_board_mask = current_board_mask | outcome_board_mask;

            double next_reach_0[kMaxHands];
            double next_reach_1[kMaxHands];

            bool can_reach = false;
            for (size_t p = 0; p < num_players_; ++p) {
              const size_t num_h = phm_->num_hands(p);
              const uint64_t *masks = phm_->hand_masks(p);
              const double *current_reach =
                  (p == 0) ? reach_probs_0 : reach_probs_1;
              double *next_reach = (p == 0) ? next_reach_0 : next_reach_1;

              double current_reach_sum = 0.0;
              for (size_t h = 0; h < num_h; ++h) {
                double nr = core::Card::DoBoardsOverlap(masks[h], outcome_board_mask)
                                ? 0.0
                                : current_reach[h];
                next_reach[h] = nr;
                current_reach_sum += nr;
              }
              if (current_reach_sum > 0.0)
                can_reach = true;
            }

            if (can_reach) {
              cfr_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                          next_board_mask, false, use_average_strategy, child_ev);

              for (size_t h = 0; h < traverser_num_hands; ++h) {
                double h_utility = 0.0;
                for (int p = 0; p < 24; ++p) {
                  int count = flop_perm_counts[i][p];
                  if (count == 0)
                    continue;
                  int mh = mapped_hands[p][h];
                  if (mh >= 0) {
                    h_utility += child_ev[mh] * count;
                  }
                }
                thread_utility[h] += h_utility;
              }
            }
          }

#pragma omp critical
          {
            for (size_t u = 0; u < traverser_num_hands; ++u) {
              out_utility[u] += thread_utility[u];
            }
          }
        }
      } else {
        double child_ev[kMaxHands];
        for (size_t i = 0; i < canonical_flops.size(); ++i) {
          uint64_t outcome_board_mask = canonical_flops[i].first;
          uint64_t next_board_mask = current_board_mask | outcome_board_mask;

          double next_reach_0[kMaxHands];
          double next_reach_1[kMaxHands];

          bool can_reach = false;
          for (size_t p = 0; p < num_players_; ++p) {
            const size_t num_h = phm_->num_hands(p);
            const uint64_t *masks = phm_->hand_masks(p);
            const double *current_reach =
                (p == 0) ? reach_probs_0 : reach_probs_1;
            double *next_reach = (p == 0) ? next_reach_0 : next_reach_1;

            double current_reach_sum = 0.0;
            for (size_t h = 0; h < num_h; ++h) {
              double nr = core::Card::DoBoardsOverlap(masks[h], outcome_board_mask)
                              ? 0.0
                              : current_reach[h];
              next_reach[h] = nr;
              current_reach_sum += nr;
            }
            if (current_reach_sum > 0.0)
              can_reach = true;
          }

          if (can_reach) {
            cfr_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                        next_board_mask, false, use_average_strategy, child_ev);

            for (size_t h = 0; h < traverser_num_hands; ++h) {
              double h_utility = 0.0;
              for (int p = 0; p < 24; ++p) {
                int count = flop_perm_counts[i][p];
                if (count == 0)
                  continue;
                int mh = mapped_hands[p][h];
                if (mh >= 0) {
                  h_utility += child_ev[mh] * count;
                }
              }
              out_utility[h] += h_utility;
            }
          }
        }
      }
      constexpr double kInvFlopDeals = 1.0 / 17296.0;
      for (size_t u = 0; u < traverser_num_hands; ++u) {
        out_utility[u] *= kInvFlopDeals;
      }
    } else {
      double possible_deals = 17296.0;
      std::vector<uint64_t> local_flops;
      if (clean_board != 0ULL) {
        local_flops = build_raw_flops_for_board(clean_board, possible_deals);
      }
      const std::vector<uint64_t> &raw_flops =
          (clean_board == 0ULL) ? get_all_raw_flops() : local_flops;

#pragma omp parallel if (is_top_chance && config_.num_threads > 1 && raw_flops.size() > 1)
      {
        double thread_utility[kMaxHands];
        std::fill_n(thread_utility, traverser_num_hands, 0.0);
        double child_ev[kMaxHands];

#pragma omp for schedule(dynamic) nowait
        for (size_t i = 0; i < raw_flops.size(); ++i) {
          uint64_t outcome_board_mask = raw_flops[i];
          if (core::Card::DoBoardsOverlap(outcome_board_mask, clean_board))
            continue;
          uint64_t next_board_mask = current_board_mask | outcome_board_mask;

          double next_reach_0[kMaxHands];
          double next_reach_1[kMaxHands];

          bool can_reach = false;
          bool traverser_has_unblocked = false;
          for (size_t p = 0; p < num_players_; ++p) {
            const size_t num_h = phm_->num_hands(p);
            const uint64_t *masks = phm_->hand_masks(p);
            const double *current_reach =
                (p == 0) ? reach_probs_0 : reach_probs_1;
            double *next_reach = (p == 0) ? next_reach_0 : next_reach_1;

            double current_reach_sum = 0.0;
            for (size_t h = 0; h < num_h; ++h) {
              if (core::Card::DoBoardsOverlap(masks[h], outcome_board_mask)) {
                next_reach[h] = 0.0;
              } else {
                next_reach[h] = current_reach[h];
                if (static_cast<int>(p) == traverser) {
                  traverser_has_unblocked = true;
                }
              }
              current_reach_sum += next_reach[h];
            }
            if (current_reach_sum > 0.0)
              can_reach = true;
          }

          if (can_reach && traverser_has_unblocked) {
            cfr_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                        next_board_mask, false, use_average_strategy, child_ev);

            for (size_t h = 0; h < traverser_num_hands; ++h) {
              thread_utility[h] += child_ev[h];
            }
          }
        }

#pragma omp critical
        {
          for (size_t u = 0; u < traverser_num_hands; ++u) {
            out_utility[u] += thread_utility[u];
          }
        }
      }
      const double inv_deals = 1.0 / possible_deals;
      for (size_t u = 0; u < traverser_num_hands; ++u) {
        out_utility[u] *= inv_deals;
      }
    }
  } else {
    // 1-card deal logic
    int available_cards[52];
    int num_available = 0;
    for (int i = 0; i < 52; ++i) {
      if (!core::Card::DoBoardsOverlap(1ULL << i, current_board_mask)) {
        available_cards[num_available++] = i;
      }
    }

    if (num_available < num_cards_to_deal)
      return;

    static bool no_turn_iso = (std::getenv("NO_TURN_ISO") != nullptr);
    uint64_t turn_card_code = (current_board_mask >> 52) & 0x3FULL;
    uint64_t prior_street_mask =
        (turn_card_code > 0)
            ? ((current_board_mask & 0x000FFFFFFFFFFFFFULL) &
               ~(1ULL << (turn_card_code - 1)))
            : initial_board_mask_;
    std::array<int, 4> initial_iso =
        utils::FlopIsomorphism::GetSuitIsoOffset(prior_street_mask);
    std::array<int, 4> current_iso_offset =
        no_turn_iso ? std::array<int, 4>{0, 0, 0, 0}
                    : utils::FlopIsomorphism::GetSuitIsoOffset(current_board_mask);
    for (int s = 0; s < 4; ++s) {
      if (current_iso_offset[s] < 0) {
        int canon = s + current_iso_offset[s];
        int initial_canon = (initial_iso[s] < 0) ? (s + initial_iso[s]) : s;
        int initial_canon_target =
            (initial_iso[canon] < 0) ? (canon + initial_iso[canon]) : canon;
        if (initial_canon != initial_canon_target ||
            !phm_->IsSuitPairSymmetric(canon, s)) {
          current_iso_offset[s] = 0;
        }
      }
    }

    int valid_card_indices[52];
    int num_valid = 0;
    for (int i = 0; i < num_available; ++i) {
      int card_int = available_cards[i];
      int suit = card_int % 4;
      if (current_iso_offset[suit] >= 0) {
        valid_card_indices[num_valid++] = i;
      }
    }

    int mapped_suits_count[4] = {0, 0, 0, 0};
    int mapped_suits[4][4] = {{0}};
    for (int s = 0; s < 4; ++s) {
      if (current_iso_offset[s] < 0) {
        int cs = s + current_iso_offset[s];
        mapped_suits[cs][mapped_suits_count[cs]++] = s;
      }
    }

    const double possible_deals = (num_available > 4)
                                      ? static_cast<double>(num_available - 4)
                                      : 1.0;
    const double inv_deals = 1.0 / possible_deals;
    const size_t hands_0 = phm_->num_hands(0);
    const size_t hands_1 = phm_->num_hands(1);
    const uint64_t *masks_0 = phm_->hand_masks(0);
    const uint64_t *masks_1 = phm_->hand_masks(1);

    auto process_card = [&](int valid_ind, double *thread_utility, double *card_util) {
      int card_int = available_cards[valid_card_indices[valid_ind]];
      uint64_t outcome_board_mask = 1ULL << card_int;
      uint64_t next_board_mask = core::encode_next_board_mask(
          current_board_mask, round_after_chance, card_int);

      double next_reach_0[kMaxHands];
      double next_reach_1[kMaxHands];
      double sum_0 = 0.0;
      double sum_1 = 0.0;
      for (size_t h = 0; h < hands_0; ++h) {
        double nr = ((masks_0[h] & outcome_board_mask) != 0ULL)
                        ? 0.0
                        : reach_probs_0[h];
        next_reach_0[h] = nr;
        sum_0 += nr;
      }
      for (size_t h = 0; h < hands_1; ++h) {
        double nr = ((masks_1[h] & outcome_board_mask) != 0ULL)
                        ? 0.0
                        : reach_probs_1[h];
        next_reach_1[h] = nr;
        sum_1 += nr;
      }

      if (sum_0 > 0.0 || sum_1 > 0.0) {
        cfr_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                    next_board_mask, false, use_average_strategy, card_util);

        for (size_t u = 0; u < traverser_num_hands; ++u) {
          thread_utility[u] += card_util[u];
        }

        int cs = card_int % 4;
        int count_m = mapped_suits_count[cs];
        for (int m = 0; m < count_m; ++m) {
          int ms = mapped_suits[cs][m];
          const auto &swap_indices = phm_->GetSuitSwapIndices(traverser, cs, ms);
          for (size_t u = 0; u < traverser_num_hands; ++u) {
            int idx = swap_indices[u];
            if (idx != -1) {
              thread_utility[u] += card_util[idx];
            }
          }
        }
      }
    };

    if (is_top_chance && config_.num_threads > 1 && num_valid > 1) {
#pragma omp parallel
      {
        double thread_utility[kMaxHands];
        std::fill_n(thread_utility, traverser_num_hands, 0.0);
        double card_util[kMaxHands];

#pragma omp for schedule(dynamic) nowait
        for (int valid_ind = 0; valid_ind < num_valid; ++valid_ind) {
          process_card(valid_ind, thread_utility, card_util);
        }

#pragma omp critical
        {
          for (size_t u = 0; u < traverser_num_hands; ++u) {
            out_utility[u] += thread_utility[u];
          }
        }
      }
    } else {
      double card_util[kMaxHands];
      for (int valid_ind = 0; valid_ind < num_valid; ++valid_ind) {
        process_card(valid_ind, out_utility, card_util);
      }
    }

    for (size_t u = 0; u < traverser_num_hands; ++u) {
      out_utility[u] *= inv_deals;
    }
  }
}

void CfrPlusSolver::cfr_showdown_node(uint32_t node_idx,
                                   const double *reach_probs_0,
                                   const double *reach_probs_1, int traverser,
                                   uint64_t final_board_mask,
                                   double *out_utility) {

  int opponent_player = 1 - traverser;
  const auto &traverser_range = phm_->GetPlayerRange(traverser);
  const auto &opponent_range = phm_->GetPlayerRange(opponent_player);
  size_t traverser_hands = traverser_range.size();

  std::fill_n(out_utility, traverser_hands, 0.0);

  const auto &traverser_combos =
      rrm_->get_compact_river_combos(traverser, traverser_range, final_board_mask);
  const auto &opponent_combos =
      rrm_->get_compact_river_combos(opponent_player, opponent_range, final_board_mask);

  const ranges::CompactRiverCombo * __restrict__ trav_ptr = traverser_combos.data();
  const size_t trav_n = traverser_combos.size();
  const ranges::CompactRiverCombo * __restrict__ oppo_ptr = opponent_combos.data();
  const size_t oppo_n = opponent_combos.size();
  if (trav_n == 0 || oppo_n == 0) {
    return;
  }

  const double *oppo_reach =
      (opponent_player == 0) ? reach_probs_0 : reach_probs_1;

  auto payoffs = game_tree_->GetShowdownPayoffs(node_idx);
  double win_payoff = payoffs[opponent_player];
  double lose_payoff = -payoffs[traverser];

  if (__builtin_expect(win_payoff == -lose_payoff, 1)) {
    double diff_sum = 0.0;
    double card_diff[52] = {0.0};
    for (size_t k = 0; k < oppo_n; ++k) {
      const auto &oc = oppo_ptr[k];
      double p = oppo_reach[oc.range_index];
      diff_sum -= p;
      card_diff[oc.card1] -= p;
      card_diff[oc.card2] -= p;
    }
    if (diff_sum == 0.0) {
      return;
    }

    int prev_rank = -1;
    size_t j_win = 0;
    size_t j_tie = 0;
    for (size_t i = 0; i < trav_n; ++i) {
      const auto &tc = trav_ptr[i];
      const uint16_t trank = tc.rank;
      if (static_cast<int>(trank) != prev_rank) {
        prev_rank = static_cast<int>(trank);
        while (j_win < j_tie) {
          const auto &oc = oppo_ptr[j_win];
          double p = oppo_reach[oc.range_index];
          diff_sum += p;
          card_diff[oc.card1] += p;
          card_diff[oc.card2] += p;
          ++j_win;
        }
        while (j_tie < oppo_n && trank < oppo_ptr[j_tie].rank) {
          const auto &oc = oppo_ptr[j_tie];
          double p2 = 2.0 * oppo_reach[oc.range_index];
          diff_sum += p2;
          card_diff[oc.card1] += p2;
          card_diff[oc.card2] += p2;
          ++j_tie;
        }
        j_win = j_tie;
        while (j_tie < oppo_n && trank == oppo_ptr[j_tie].rank) {
          const auto &oc = oppo_ptr[j_tie];
          double p = oppo_reach[oc.range_index];
          diff_sum += p;
          card_diff[oc.card1] += p;
          card_diff[oc.card2] += p;
          ++j_tie;
        }
      }
      double net_mass = diff_sum - card_diff[tc.card1] - card_diff[tc.card2];
      out_utility[tc.range_index] = net_mass * win_payoff;
    }
    return;
  }

  double winsum = 0.0;
  double card_winsum[52] = {0.0};
  size_t j = 0;

  for (size_t i = 0; i < trav_n; ++i) {
    const auto &trav_comb = trav_ptr[i];
    while (j < oppo_n && trav_comb.rank < oppo_ptr[j].rank) {
      const auto &oppo_comb = oppo_ptr[j];
      double prob = oppo_reach[oppo_comb.range_index];
      winsum += prob;
      card_winsum[oppo_comb.card1] += prob;
      card_winsum[oppo_comb.card2] += prob;
      ++j;
    }
    double actual_win_mass =
        winsum - card_winsum[trav_comb.card1] - card_winsum[trav_comb.card2];
    out_utility[trav_comb.range_index] = actual_win_mass * win_payoff;
  }

  double losssum = 0.0;
  double card_losssum[52] = {0.0};
  int j_signed = static_cast<int>(oppo_n) - 1;

  for (int i = static_cast<int>(trav_n) - 1; i >= 0; --i) {
    const auto &trav_comb = trav_ptr[i];
    while (j_signed >= 0 && trav_comb.rank > oppo_ptr[j_signed].rank) {
      const auto &oppo_comb = oppo_ptr[j_signed];
      double prob = oppo_reach[oppo_comb.range_index];
      losssum += prob;
      card_losssum[oppo_comb.card1] += prob;
      card_losssum[oppo_comb.card2] += prob;
      --j_signed;
    }
    double actual_loss_mass =
        losssum - card_losssum[trav_comb.card1] - card_losssum[trav_comb.card2];
    out_utility[trav_comb.range_index] += actual_loss_mass * lose_payoff;
  }
}

void CfrPlusSolver::cfr_terminal_node(uint32_t node_idx,
                                   const double *reach_probs_0,
                                   const double *reach_probs_1, int traverser,
                                   uint64_t current_board_mask,
                                   double *out_utility) {

  auto payoffs = game_tree_->GetTerminalPayoffs(node_idx);
  double payoff_for_traverser = payoffs[traverser];

  int opponent_player = 1 - traverser;
  size_t traverser_hands = phm_->num_hands(traverser);
  size_t opponent_hands = phm_->num_hands(opponent_player);

  const double *oppo_reach =
      (opponent_player == 0) ? reach_probs_0 : reach_probs_1;
  const uint64_t *oppo_masks = phm_->hand_masks(opponent_player);
  const uint8_t *oppo_c1 = phm_->hand_card1(opponent_player);
  const uint8_t *oppo_c2 = phm_->hand_card2(opponent_player);

  const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
  double oppo_prob_sum = 0.0;
  double oppo_card_sum[52] = {0.0};

  for (size_t h_j = 0; h_j < opponent_hands; ++h_j) {
    double p = ((oppo_masks[h_j] & clean_board) == 0ULL) ? oppo_reach[h_j] : 0.0;
    oppo_prob_sum += p;
    oppo_card_sum[oppo_c1[h_j]] += p;
    oppo_card_sum[oppo_c2[h_j]] += p;
  }

  if (oppo_prob_sum == 0.0) {
    std::fill_n(out_utility, traverser_hands, 0.0);
    return;
  }

  const uint64_t *trav_masks = phm_->hand_masks(traverser);
  const uint8_t *trav_c1 = phm_->hand_card1(traverser);
  const uint8_t *trav_c2 = phm_->hand_card2(traverser);
  const int *same_opp = phm_->same_hand_opp_indices(traverser);

  for (size_t h_i = 0; h_i < traverser_hands; ++h_i) {
    int opp_idx = same_opp[h_i];
    int safe_idx = (opp_idx >= 0) ? opp_idx : 0;
    double self_mass = (opp_idx >= 0) ? oppo_reach[safe_idx] : 0.0;
    double compat = oppo_prob_sum - oppo_card_sum[trav_c1[h_i]] -
                    oppo_card_sum[trav_c2[h_i]] + self_mass;
    double mult = ((trav_masks[h_i] & clean_board) == 0ULL) ? payoff_for_traverser : 0.0;
    out_utility[h_i] = mult * compat;
  }
}

void CfrPlusSolver::cfr_train_utility(core::NodeRef node, const float *reach_probs_0,
                                      const float *reach_probs_1, int traverser,
                                      int iteration, uint64_t current_board_mask,
                                      bool is_top_chance, float *out_utility) {
  if (node == core::kNullNode) {
    std::fill_n(out_utility, phm_->num_hands(traverser), 0.0f);
    return;
  }
  switch (node.type) {
  case core::GameTreeNodeType::kTerminal:
    cfr_train_terminal_node(node.index, reach_probs_0, reach_probs_1, traverser,
                            current_board_mask, out_utility);
    break;
  case core::GameTreeNodeType::kShowdown:
    cfr_train_showdown_node(node.index, reach_probs_0, reach_probs_1, traverser,
                            current_board_mask, out_utility);
    break;
  case core::GameTreeNodeType::kChance:
    cfr_train_chance_node(node.index, reach_probs_0, reach_probs_1, traverser,
                          iteration, current_board_mask, is_top_chance,
                          out_utility);
    break;
  case core::GameTreeNodeType::kAction:
    cfr_train_action_node(node.index, reach_probs_0, reach_probs_1, traverser,
                          iteration, current_board_mask, is_top_chance,
                          out_utility);
    break;
  }
}

void CfrPlusSolver::cfr_train_action_node(uint32_t node_idx,
                                          const float *reach_probs_0,
                                          const float *reach_probs_1,
                                          int traverser, int iteration,
                                          uint64_t current_board_mask,
                                          bool is_top_chance,
                                          float *out_utility) {
  size_t acting_player = game_tree_->GetActionPlayer(node_idx);
  auto edges = game_tree_->GetActionEdges(node_idx);
  size_t num_actions = edges.size();

  size_t traverser_num_hands = phm_->num_hands(traverser);
  size_t acting_player_num_hands = phm_->num_hands(acting_player);
  if (num_actions == 0 || acting_player_num_hands == 0) {
    std::fill_n(out_utility, traverser_num_hands, 0.0f);
    return;
  }

  if (__builtin_expect(num_actions > kMaxActions, 0)) {
    throw std::runtime_error("Exceeded kMaxActions limit in cfr_train_action_node!");
  }

  auto trainable = game_tree_->get_trainable_fast(
      node_idx, current_board_mask, num_actions, acting_player_num_hands);

  float strat_soa[kMaxActions * kMaxHands];
  const bool is_dcfr_trainable = trainable->is_discounted_cfr();
  const bool use_prediction = (effective_algorithm_ == SolverAlgorithm::kPcfrPlus);
  const std::vector<double> *legacy_strat_ptr = nullptr;
  if (is_dcfr_trainable) {
    auto *dcfr = static_cast<DiscountedCfrTrainable *>(trainable);
    dcfr->compute_current_strategy_soa_f(strat_soa, use_prediction);
  } else {
    const std::vector<double> &legacy_strat = trainable->GetCurrentStrategy();
    legacy_strat_ptr = &legacy_strat;
    for (size_t h = 0; h < acting_player_num_hands; ++h) {
      for (size_t a = 0; a < num_actions; ++a) {
        strat_soa[a * acting_player_num_hands + h] =
            static_cast<float>(legacy_strat[h * num_actions + a]);
      }
    }
  }

  const float *actor_reach =
      (acting_player == 0) ? reach_probs_0 : reach_probs_1;
  const float *non_actor_reach =
      (acting_player == 0) ? reach_probs_1 : reach_probs_0;

  bool non_actor_checked = false;
  float non_actor_reach_max = 0.0f;
  auto has_non_actor_reach = [&]() -> bool {
    if (!non_actor_checked) {
      const size_t non_actor_hands = phm_->num_hands(1 - acting_player);
      non_actor_reach_max = array_max_f(non_actor_reach, non_actor_hands);
      non_actor_checked = true;
    }
    return non_actor_reach_max > 0.0f;
  };

  const bool allow_rbp_this_iter =
      effective_enable_rbp_ &&
      iteration > config_.rbp_warmup_iterations &&
      (config_.rbp_full_interval <= 0 || (iteration % config_.rbp_full_interval) != 0) &&
      iteration < config_.iteration_limit;

  if (acting_player != static_cast<size_t>(traverser)) {
    float child_util[kMaxHands];
    float next_reach_acting[kMaxHands];
    bool first_accum = true;
    for (size_t a = 0; a < num_actions; ++a) {
      if (edges[a].child == core::kNullNode) {
        continue;
      }
      const float *strat_a = strat_soa + a * acting_player_num_hands;
      float acting_reach_max = mul_reach_and_max(
          actor_reach, strat_a, next_reach_acting, acting_player_num_hands);
      if (acting_reach_max == 0.0f && (allow_rbp_this_iter || !has_non_actor_reach())) {
        continue;
      }
      const float *next_r0 = (acting_player == 0) ? next_reach_acting : reach_probs_0;
      const float *next_r1 = (acting_player == 1) ? next_reach_acting : reach_probs_1;
      if (first_accum) {
        cfr_train_utility(edges[a].child, next_r0, next_r1, traverser, iteration,
                          current_board_mask, is_top_chance, out_utility);
        first_accum = false;
      } else {
        cfr_train_utility(edges[a].child, next_r0, next_r1, traverser, iteration,
                          current_board_mask, is_top_chance, child_util);
        for (size_t h = 0; h < traverser_num_hands; ++h) {
          out_utility[h] += child_util[h];
        }
      }
    }
    if (first_accum) {
      std::fill_n(out_utility, traverser_num_hands, 0.0f);
    }
    return;
  }

  const float *dcfr_regrets_f = nullptr;
  const uint64_t *act_masks = nullptr;
  const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
  if (allow_rbp_this_iter && effective_algorithm_ == SolverAlgorithm::kDcfr && is_dcfr_trainable) {
    auto *dcfr = static_cast<DiscountedCfrTrainable *>(trainable);
    if (dcfr->has_float_storage()) {
      dcfr_regrets_f = dcfr->regrets_f_ptr();
      act_masks = phm_->hand_masks(acting_player);
    }
  }

  float child_utils[kMaxActions * kMaxHands];
  float next_reach_acting[kMaxHands];
  uint16_t updated_action_mask = 0;
  float actor_reach_max_total = 0.0f;
  bool first_accum = true;

  for (size_t a = 0; a < num_actions; ++a) {
    float *cu = child_utils + a * traverser_num_hands;
    if (edges[a].child == core::kNullNode) {
      continue;
    }
    const float *strat_a = strat_soa + a * acting_player_num_hands;

    if (dcfr_regrets_f != nullptr) {
      const float *reg_a = dcfr_regrets_f + a * acting_player_num_hands;
      bool any_unblocked = false;
      bool can_prune = true;
      for (size_t h = 0; h < acting_player_num_hands; ++h) {
        if ((act_masks[h] & clean_board) != 0ULL) continue;
        any_unblocked = true;
        if (strat_a[h] != 0.0f || reg_a[h] >= config_.rbp_threshold) {
          can_prune = false;
          break;
        }
      }
      if (any_unblocked && can_prune) {
        continue;
      }
    }

    float acting_reach_max = mul_reach_and_max(
        actor_reach, strat_a, next_reach_acting, acting_player_num_hands);
    if (acting_reach_max > actor_reach_max_total) {
      actor_reach_max_total = acting_reach_max;
    }
    if (acting_reach_max == 0.0f && !has_non_actor_reach()) {
      std::fill_n(cu, traverser_num_hands, 0.0f);
      updated_action_mask |= static_cast<uint16_t>(1u << a);
      continue;
    }
    const float *next_r0 = (acting_player == 0) ? next_reach_acting : reach_probs_0;
    const float *next_r1 = (acting_player == 1) ? next_reach_acting : reach_probs_1;
    cfr_train_utility(edges[a].child, next_r0, next_r1, traverser, iteration,
                      current_board_mask, is_top_chance, cu);
    updated_action_mask |= static_cast<uint16_t>(1u << a);

    if (first_accum) {
      for (size_t h = 0; h < traverser_num_hands; ++h) {
        out_utility[h] = strat_a[h] * cu[h];
      }
      first_accum = false;
    } else {
      for (size_t h = 0; h < traverser_num_hands; ++h) {
        out_utility[h] += strat_a[h] * cu[h];
      }
    }
  }

  if (first_accum) {
    std::fill_n(out_utility, traverser_num_hands, 0.0f);
  }

  if (is_dcfr_trainable) {
    static_cast<DiscountedCfrTrainable *>(trainable)->accumulate_and_update_soa_f(
        strat_soa, actor_reach, actor_reach_max_total, child_utils, out_utility,
        iteration, static_cast<int>(effective_algorithm_), updated_action_mask);
  } else {
    size_t total_regrets = num_actions * acting_player_num_hands;
    double weighted_regrets[kMaxActions * kMaxHands];
    double actor_reach_d[kMaxHands];
    for (size_t h = 0; h < acting_player_num_hands; ++h) {
      actor_reach_d[h] = static_cast<double>(actor_reach[h]);
      for (size_t a = 0; a < num_actions; ++a) {
        weighted_regrets[h * num_actions + a] =
            ((updated_action_mask & (1u << a)) != 0)
                ? static_cast<double>(child_utils[a * acting_player_num_hands + h] - out_utility[h])
                : 0.0;
      }
    }
    trainable->AccumulateAverageStrategy(*legacy_strat_ptr, actor_reach_d, iteration);
    trainable->UpdateRegrets(weighted_regrets, total_regrets, iteration);
  }
}

void CfrPlusSolver::cfr_train_chance_node(uint32_t node_idx,
                                          const float *reach_probs_0,
                                          const float *reach_probs_1,
                                          int traverser, int iteration,
                                          uint64_t current_board_mask,
                                          bool is_top_chance,
                                          float *out_utility) {
  core::NodeRef child = game_tree_->GetChanceChild(node_idx);
  core::GameRound round_after_chance = game_tree_->GetChanceRound(node_idx);
  int num_cards_to_deal =
      (round_after_chance == core::GameRound::kFlop) ? 3 : 1;

  size_t traverser_num_hands = phm_->num_hands(traverser);
  std::fill_n(out_utility, traverser_num_hands, 0.0f);
  if (child == core::kNullNode || traverser_num_hands == 0) {
    return;
  }

  const bool allow_rbp_this_iter =
      effective_enable_rbp_ &&
      iteration > config_.rbp_warmup_iterations &&
      (config_.rbp_full_interval <= 0 || (iteration % config_.rbp_full_interval) != 0) &&
      iteration < config_.iteration_limit;

  if (num_cards_to_deal == 3) {
    const bool no_flop_iso = (std::getenv("NO_FLOP_ISO") != nullptr);
    const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
    const bool use_flop_iso =
        !no_flop_iso && (clean_board == 0ULL) && phm_->IsAllSuitsSymmetric();

    if (use_flop_iso) {
      const auto &canonical_flops = utils::FlopIsomorphism::GetCanonicalFlops();
      const auto &flop_perm_counts =
          utils::FlopIsomorphism::GetCanonicalFlopPermCounts();

      const auto &traverser_range = phm_->GetPlayerRange(traverser);
      int card_pair_to_index[52 * 52];
      std::fill_n(card_pair_to_index, 52 * 52, -1);
      for (size_t h = 0; h < traverser_num_hands; ++h) {
        int c1 = traverser_range[h].Card1Int();
        int c2 = traverser_range[h].Card2Int();
        if (c1 > c2) std::swap(c1, c2);
        card_pair_to_index[c1 * 52 + c2] = static_cast<int>(h);
      }

      int mapped_hands[24][kMaxHands];
      for (int p = 0; p < 24; ++p) {
        const auto &perm = utils::FlopIsomorphism::get_permutation_by_index(p);
        for (size_t h = 0; h < traverser_num_hands; ++h) {
          int c1 = traverser_range[h].Card1Int();
          int c2 = traverser_range[h].Card2Int();
          int mc1 = (c1 / 4) * 4 + perm[c1 % 4];
          int mc2 = (c2 / 4) * 4 + perm[c2 % 4];
          if (mc1 > mc2) std::swap(mc1, mc2);
          mapped_hands[p][h] = card_pair_to_index[mc1 * 52 + mc2];
        }
      }

      auto process_iso_flop = [&](size_t i, float *thread_utility, float *child_ev) {
        uint64_t outcome_board_mask = canonical_flops[i].first;
        uint64_t next_board_mask = current_board_mask | outcome_board_mask;

        float next_reach_0[kMaxHands];
        float next_reach_1[kMaxHands];

        bool can_reach = false;
        for (size_t p = 0; p < num_players_; ++p) {
          const size_t num_h = phm_->num_hands(p);
          const uint64_t *masks = phm_->hand_masks(p);
          const float *current_reach = (p == 0) ? reach_probs_0 : reach_probs_1;
          float *next_reach = (p == 0) ? next_reach_0 : next_reach_1;

          float current_reach_sum = 0.0f;
          for (size_t h = 0; h < num_h; ++h) {
            float nr = ((masks[h] & outcome_board_mask) != 0ULL) ? 0.0f : current_reach[h];
            next_reach[h] = nr;
            current_reach_sum += nr;
          }
          if (current_reach_sum > 0.0f) can_reach = true;
        }

        if (can_reach) {
          cfr_train_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                            next_board_mask, false, child_ev);

          for (size_t h = 0; h < traverser_num_hands; ++h) {
            float h_utility = 0.0f;
            for (int p = 0; p < 24; ++p) {
              int count = flop_perm_counts[i][p];
              if (count == 0) continue;
              int mh = mapped_hands[p][h];
              if (mh >= 0) {
                h_utility += child_ev[mh] * static_cast<float>(count);
              }
            }
            thread_utility[h] += h_utility;
          }
        }
      };

      if (is_top_chance && config_.num_threads > 1 && canonical_flops.size() > 1) {
#pragma omp parallel
        {
          float thread_utility[kMaxHands];
          std::fill_n(thread_utility, traverser_num_hands, 0.0f);
          float child_ev[kMaxHands];

#pragma omp for schedule(dynamic) nowait
          for (size_t i = 0; i < canonical_flops.size(); ++i) {
            process_iso_flop(i, thread_utility, child_ev);
          }

#pragma omp critical
          {
            for (size_t u = 0; u < traverser_num_hands; ++u) {
              out_utility[u] += thread_utility[u];
            }
          }
        }
      } else {
        float child_ev[kMaxHands];
        for (size_t i = 0; i < canonical_flops.size(); ++i) {
          process_iso_flop(i, out_utility, child_ev);
        }
      }
      constexpr float kInvFlopDeals = static_cast<float>(1.0 / 17296.0);
      for (size_t u = 0; u < traverser_num_hands; ++u) {
        out_utility[u] *= kInvFlopDeals;
      }
    } else {
      double possible_deals = 17296.0;
      std::vector<uint64_t> local_flops;
      if (clean_board != 0ULL) {
        local_flops = build_raw_flops_for_board(clean_board, possible_deals);
      }
      const std::vector<uint64_t> &raw_flops =
          (clean_board == 0ULL) ? get_all_raw_flops() : local_flops;

      auto process_raw_flop = [&](size_t i, float *thread_utility, float *child_ev) {
        uint64_t outcome_board_mask = raw_flops[i];
        if ((outcome_board_mask & clean_board) != 0ULL) return;
        uint64_t next_board_mask = current_board_mask | outcome_board_mask;

        float next_reach_0[kMaxHands];
        float next_reach_1[kMaxHands];

        bool can_reach = false;
        bool traverser_has_unblocked = false;
        for (size_t p = 0; p < num_players_; ++p) {
          const size_t num_h = phm_->num_hands(p);
          const uint64_t *masks = phm_->hand_masks(p);
          const float *current_reach = (p == 0) ? reach_probs_0 : reach_probs_1;
          float *next_reach = (p == 0) ? next_reach_0 : next_reach_1;

          float current_reach_sum = 0.0f;
          for (size_t h = 0; h < num_h; ++h) {
            if ((masks[h] & outcome_board_mask) != 0ULL) {
              next_reach[h] = 0.0f;
            } else {
              next_reach[h] = current_reach[h];
              if (static_cast<int>(p) == traverser) {
                traverser_has_unblocked = true;
              }
            }
            current_reach_sum += next_reach[h];
          }
          if (current_reach_sum > 0.0f) can_reach = true;
        }

        if (can_reach && traverser_has_unblocked) {
          cfr_train_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                            next_board_mask, false, child_ev);

          for (size_t h = 0; h < traverser_num_hands; ++h) {
            thread_utility[h] += child_ev[h];
          }
        }
      };

      if (is_top_chance && config_.num_threads > 1 && raw_flops.size() > 1) {
#pragma omp parallel
        {
          float thread_utility[kMaxHands];
          std::fill_n(thread_utility, traverser_num_hands, 0.0f);
          float child_ev[kMaxHands];

#pragma omp for schedule(dynamic) nowait
          for (size_t i = 0; i < raw_flops.size(); ++i) {
            process_raw_flop(i, thread_utility, child_ev);
          }

#pragma omp critical
          {
            for (size_t u = 0; u < traverser_num_hands; ++u) {
              out_utility[u] += thread_utility[u];
            }
          }
        }
      } else {
        float child_ev[kMaxHands];
        for (size_t i = 0; i < raw_flops.size(); ++i) {
          process_raw_flop(i, out_utility, child_ev);
        }
      }
      const float inv_deals = static_cast<float>(1.0 / possible_deals);
      for (size_t u = 0; u < traverser_num_hands; ++u) {
        out_utility[u] *= inv_deals;
      }
    }
  } else {
    int available_cards[52];
    int num_available = 0;
    for (int i = 0; i < 52; ++i) {
      if (!core::Card::DoBoardsOverlap(1ULL << i, current_board_mask)) {
        available_cards[num_available++] = i;
      }
    }

    if (num_available < num_cards_to_deal)
      return;

    static bool no_turn_iso = (std::getenv("NO_TURN_ISO") != nullptr);
    uint64_t turn_card_code = (current_board_mask >> 52) & 0x3FULL;
    uint64_t prior_street_mask =
        (turn_card_code > 0)
            ? ((current_board_mask & 0x000FFFFFFFFFFFFFULL) &
               ~(1ULL << (turn_card_code - 1)))
            : initial_board_mask_;
    std::array<int, 4> initial_iso =
        utils::FlopIsomorphism::GetSuitIsoOffset(prior_street_mask);
    std::array<int, 4> current_iso_offset =
        no_turn_iso ? std::array<int, 4>{0, 0, 0, 0}
                    : utils::FlopIsomorphism::GetSuitIsoOffset(current_board_mask);
    for (int s = 0; s < 4; ++s) {
      if (current_iso_offset[s] < 0) {
        int canon = s + current_iso_offset[s];
        int initial_canon = (initial_iso[s] < 0) ? (s + initial_iso[s]) : s;
        int initial_canon_target =
            (initial_iso[canon] < 0) ? (canon + initial_iso[canon]) : canon;
        if (initial_canon != initial_canon_target ||
            !phm_->IsSuitPairSymmetric(canon, s)) {
          current_iso_offset[s] = 0;
        }
      }
    }

    int valid_card_indices[52];
    int num_valid = 0;
    for (int i = 0; i < num_available; ++i) {
      int card_int = available_cards[i];
      int suit = card_int % 4;
      if (current_iso_offset[suit] >= 0) {
        valid_card_indices[num_valid++] = i;
      }
    }

    int mapped_suits_count[4] = {0, 0, 0, 0};
    int mapped_suits[4][4] = {{0}};
    for (int s = 0; s < 4; ++s) {
      if (current_iso_offset[s] < 0) {
        int cs = s + current_iso_offset[s];
        mapped_suits[cs][mapped_suits_count[cs]++] = s;
      }
    }

    const double possible_deals = (num_available > 4)
                                      ? static_cast<double>(num_available - 4)
                                      : 1.0;
    const float inv_deals = static_cast<float>(1.0 / possible_deals);
    const size_t hands_0 = phm_->num_hands(0);
    const size_t hands_1 = phm_->num_hands(1);
    const uint64_t *masks_0 = phm_->hand_masks(0);
    const uint64_t *masks_1 = phm_->hand_masks(1);

    auto process_card = [&](int valid_ind, float *thread_utility, float *card_util) {
      int card_int = available_cards[valid_card_indices[valid_ind]];
      uint64_t outcome_board_mask = 1ULL << card_int;
      uint64_t next_board_mask = core::encode_next_board_mask(
          current_board_mask, round_after_chance, card_int);

      float next_reach_0[kMaxHands];
      float next_reach_1[kMaxHands];
      float max_0 = mask_reach_and_max(reach_probs_0, masks_0, outcome_board_mask, next_reach_0, hands_0);
      float max_1 = mask_reach_and_max(reach_probs_1, masks_1, outcome_board_mask, next_reach_1, hands_1);

      const float oppo_max = (traverser == 0) ? max_1 : max_0;
      if (allow_rbp_this_iter ? (oppo_max == 0.0f) : (max_0 == 0.0f && max_1 == 0.0f)) {
        return;
      }

      cfr_train_utility(child, next_reach_0, next_reach_1, traverser, iteration,
                        next_board_mask, false, card_util);

      for (size_t u = 0; u < traverser_num_hands; ++u) {
        thread_utility[u] += card_util[u];
      }

      int cs = card_int % 4;
      int count_m = mapped_suits_count[cs];
      for (int m = 0; m < count_m; ++m) {
        int ms = mapped_suits[cs][m];
        const auto &swap_indices = phm_->GetSuitSwapIndices(traverser, cs, ms);
        const int * __restrict__ sw = swap_indices.data();
        for (size_t u = 0; u < traverser_num_hands; ++u) {
          int idx = sw[u];
          if (idx != -1) {
            thread_utility[u] += card_util[idx];
          }
        }
      }
    };

    if (is_top_chance && config_.num_threads > 1 && num_valid > 1) {
#pragma omp parallel
      {
        float thread_utility[kMaxHands];
        std::fill_n(thread_utility, traverser_num_hands, 0.0f);
        float card_util[kMaxHands];

#pragma omp for schedule(dynamic) nowait
        for (int valid_ind = 0; valid_ind < num_valid; ++valid_ind) {
          process_card(valid_ind, thread_utility, card_util);
        }

#pragma omp critical
        {
          for (size_t u = 0; u < traverser_num_hands; ++u) {
            out_utility[u] += thread_utility[u];
          }
        }
      }
    } else {
      float card_util[kMaxHands];
      for (int valid_ind = 0; valid_ind < num_valid; ++valid_ind) {
        process_card(valid_ind, out_utility, card_util);
      }
    }

    for (size_t u = 0; u < traverser_num_hands; ++u) {
      out_utility[u] *= inv_deals;
    }
  }
}

void CfrPlusSolver::cfr_train_showdown_node(uint32_t node_idx,
                                            const float *reach_probs_0,
                                            const float *reach_probs_1,
                                            int traverser,
                                            uint64_t final_board_mask,
                                            float *out_utility) {
  int opponent_player = 1 - traverser;
  const auto &traverser_range = phm_->GetPlayerRange(traverser);
  const auto &opponent_range = phm_->GetPlayerRange(opponent_player);
  size_t traverser_hands = traverser_range.size();

  std::fill_n(out_utility, traverser_hands, 0.0f);

  const auto &traverser_combos =
      rrm_->get_compact_river_combos(traverser, traverser_range, final_board_mask);
  const auto &opponent_combos =
      rrm_->get_compact_river_combos(opponent_player, opponent_range, final_board_mask);

  const ranges::CompactRiverCombo * __restrict__ trav_ptr = traverser_combos.data();
  const size_t trav_n = traverser_combos.size();
  const ranges::CompactRiverCombo * __restrict__ oppo_ptr = opponent_combos.data();
  const size_t oppo_n = opponent_combos.size();
  if (trav_n == 0 || oppo_n == 0) {
    return;
  }

  const float *oppo_reach =
      (opponent_player == 0) ? reach_probs_0 : reach_probs_1;

  auto payoffs = game_tree_->GetShowdownPayoffs(node_idx);
  double win_payoff_d = payoffs[opponent_player];
  double lose_payoff_d = -payoffs[traverser];

  if (__builtin_expect(win_payoff_d == -lose_payoff_d, 1)) {
    double diff_sum = 0.0;
    double card_diff[52] = {0.0};
    for (size_t k = 0; k < oppo_n; ++k) {
      const auto &oc = oppo_ptr[k];
      double p = static_cast<double>(oppo_reach[oc.range_index]);
      diff_sum -= p;
      card_diff[oc.card1] -= p;
      card_diff[oc.card2] -= p;
    }
    if (diff_sum == 0.0) {
      return;
    }

    int prev_rank = -1;
    size_t j_win = 0;
    size_t j_tie = 0;
    for (size_t i = 0; i < trav_n; ++i) {
      const auto &tc = trav_ptr[i];
      const uint16_t trank = tc.rank;
      if (static_cast<int>(trank) != prev_rank) {
        prev_rank = static_cast<int>(trank);
        while (j_win < j_tie) {
          const auto &oc = oppo_ptr[j_win];
          double p = static_cast<double>(oppo_reach[oc.range_index]);
          diff_sum += p;
          card_diff[oc.card1] += p;
          card_diff[oc.card2] += p;
          ++j_win;
        }
        while (j_tie < oppo_n && trank < oppo_ptr[j_tie].rank) {
          const auto &oc = oppo_ptr[j_tie];
          double p2 = 2.0 * static_cast<double>(oppo_reach[oc.range_index]);
          diff_sum += p2;
          card_diff[oc.card1] += p2;
          card_diff[oc.card2] += p2;
          ++j_tie;
        }
        j_win = j_tie;
        while (j_tie < oppo_n && trank == oppo_ptr[j_tie].rank) {
          const auto &oc = oppo_ptr[j_tie];
          double p = static_cast<double>(oppo_reach[oc.range_index]);
          diff_sum += p;
          card_diff[oc.card1] += p;
          card_diff[oc.card2] += p;
          ++j_tie;
        }
      }
      double net_mass = diff_sum - card_diff[tc.card1] - card_diff[tc.card2];
      out_utility[tc.range_index] = static_cast<float>(net_mass * win_payoff_d);
    }
    return;
  }

  float win_payoff = static_cast<float>(win_payoff_d);
  float lose_payoff = static_cast<float>(lose_payoff_d);

  float winsum = 0.0f;
  float card_winsum[52] = {0.0f};
  size_t j = 0;

  for (size_t i = 0; i < trav_n; ++i) {
    const auto &trav_comb = trav_ptr[i];
    while (j < oppo_n && trav_comb.rank < oppo_ptr[j].rank) {
      const auto &oppo_comb = oppo_ptr[j];
      float prob = oppo_reach[oppo_comb.range_index];
      winsum += prob;
      card_winsum[oppo_comb.card1] += prob;
      card_winsum[oppo_comb.card2] += prob;
      ++j;
    }
    float actual_win_mass =
        winsum - card_winsum[trav_comb.card1] - card_winsum[trav_comb.card2];
    out_utility[trav_comb.range_index] = actual_win_mass * win_payoff;
  }

  float losssum = 0.0f;
  float card_losssum[52] = {0.0f};
  int j_signed = static_cast<int>(oppo_n) - 1;

  for (int i = static_cast<int>(trav_n) - 1; i >= 0; --i) {
    const auto &trav_comb = trav_ptr[i];
    while (j_signed >= 0 && trav_comb.rank > oppo_ptr[j_signed].rank) {
      const auto &oppo_comb = oppo_ptr[j_signed];
      float prob = oppo_reach[oppo_comb.range_index];
      losssum += prob;
      card_losssum[oppo_comb.card1] += prob;
      card_losssum[oppo_comb.card2] += prob;
      --j_signed;
    }
    float actual_loss_mass =
        losssum - card_losssum[trav_comb.card1] - card_losssum[trav_comb.card2];
    out_utility[trav_comb.range_index] += actual_loss_mass * lose_payoff;
  }
}

void CfrPlusSolver::cfr_train_terminal_node(uint32_t node_idx,
                                            const float *reach_probs_0,
                                            const float *reach_probs_1,
                                            int traverser,
                                            uint64_t current_board_mask,
                                            float *out_utility) {
  auto payoffs = game_tree_->GetTerminalPayoffs(node_idx);
  float payoff_for_traverser = static_cast<float>(payoffs[traverser]);

  int opponent_player = 1 - traverser;
  size_t traverser_hands = phm_->num_hands(traverser);
  size_t opponent_hands = phm_->num_hands(opponent_player);

  const float *oppo_reach =
      (opponent_player == 0) ? reach_probs_0 : reach_probs_1;
  const uint8_t *oppo_c1 = phm_->hand_card1(opponent_player);
  const uint8_t *oppo_c2 = phm_->hand_card2(opponent_player);

  float oppo_prob_sum = 0.0f;
  float oppo_card_sum[52] = {0.0f};

  for (size_t h_j = 0; h_j < opponent_hands; ++h_j) {
    float p = oppo_reach[h_j];
    oppo_prob_sum += p;
    oppo_card_sum[oppo_c1[h_j]] += p;
    oppo_card_sum[oppo_c2[h_j]] += p;
  }

  if (oppo_prob_sum == 0.0f) {
    std::fill_n(out_utility, traverser_hands, 0.0f);
    return;
  }

  const uint64_t *trav_masks = phm_->hand_masks(traverser);
  const uint8_t *trav_c1 = phm_->hand_card1(traverser);
  const uint8_t *trav_c2 = phm_->hand_card2(traverser);
  const int *same_opp = phm_->same_hand_opp_indices(traverser);

  const uint64_t clean_board = current_board_mask & 0x000FFFFFFFFFFFFFULL;
  for (size_t h_i = 0; h_i < traverser_hands; ++h_i) {
    int opp_idx = same_opp[h_i];
    int safe_idx = (opp_idx >= 0) ? opp_idx : 0;
    float self_mass = (opp_idx >= 0) ? oppo_reach[safe_idx] : 0.0f;
    float compat = oppo_prob_sum - oppo_card_sum[trav_c1[h_i]] -
                   oppo_card_sum[trav_c2[h_i]] + self_mass;
    float mult = ((trav_masks[h_i] & clean_board) == 0ULL) ? payoff_for_traverser : 0.0f;
    out_utility[h_i] = mult * compat;
  }
}

} // namespace solver
} // namespace poker_solver
