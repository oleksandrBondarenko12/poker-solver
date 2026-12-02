#ifndef POKER_SOLVER_RANGES_RIVER_EVALUATION_CACHE_H_
#define POKER_SOLVER_RANGES_RIVER_EVALUATION_CACHE_H_

#include "poker_solver/core/poker_card.h"
#include "poker_solver/evaluator/hand_strength_evaluator.h"
#include "poker_solver/ranges/hole_card_combination.h"
#include "poker_solver/ranges/evaluated_river_combo.h"
#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace poker_solver {
namespace ranges {

struct CompactRiverCombo {
  uint16_t rank;
  uint16_t range_index;
  uint8_t card1;
  uint8_t card2;
  uint16_t pad;
};
static_assert(sizeof(CompactRiverCombo) == 8, "CompactRiverCombo must be 8 bytes");

// Manages calculation and caching of evaluated hand strengths for player ranges on river boards.
class RiverRangeManager {
 public:
  explicit RiverRangeManager(std::shared_ptr<core::HandStrengthEvaluator> evaluator);

  void precompute_compact_river_cache(
      uint64_t initial_board_mask,
      const std::vector<core::PrivateHand>& range_0,
      const std::vector<core::PrivateHand>& range_1);

  const std::vector<CompactRiverCombo>& get_compact_river_combos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      uint64_t river_board_mask);

  // Modern snake_case methods
  const std::vector<EvaluatedRiverCombo>& get_river_combos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      uint64_t river_board_mask);

  const std::vector<EvaluatedRiverCombo>& get_river_combos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      const std::vector<int>& river_board_ints);

  // Convenience aliases
  const std::vector<EvaluatedRiverCombo>& GetRiverCombos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      uint64_t river_board_mask) {
    return get_river_combos(player_index, initial_player_range, river_board_mask);
  }

  const std::vector<EvaluatedRiverCombo>& GetRiverCombos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      const std::vector<int>& river_board_ints) {
    return get_river_combos(player_index, initial_player_range, river_board_ints);
  }

 private:
  const std::vector<EvaluatedRiverCombo>& calculate_and_cache_river_combos(
      size_t player_index,
      const std::vector<core::PrivateHand>& initial_player_range,
      uint64_t river_board_mask);

  std::vector<CompactRiverCombo> build_compact_combos(
      const std::vector<core::PrivateHand>& initial_player_range,
      uint64_t clean_board_mask) const;

  std::shared_ptr<core::HandStrengthEvaluator> evaluator_;
  uint64_t instance_id_ = 0;
  uint64_t precomputed_initial_board_ = 0;
  int precomputed_board_cards_ = -1;
  std::array<size_t, 2> precomputed_range_sizes_{0, 0};
  std::array<std::vector<std::vector<CompactRiverCombo>>, 2> flat_compact_cache_;

  RiverRangeManager(const RiverRangeManager&) = delete;
  RiverRangeManager& operator=(const RiverRangeManager&) = delete;
  RiverRangeManager(RiverRangeManager&&) = delete;
  RiverRangeManager& operator=(RiverRangeManager&&) = delete;
};

using RiverEvaluationCache = RiverRangeManager;

} // namespace ranges
} // namespace poker_solver

#endif // POKER_SOLVER_RANGES_RIVER_EVALUATION_CACHE_H_
