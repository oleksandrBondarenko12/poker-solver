#include "poker_solver/ranges/river_evaluation_cache.h" // Adjust path if necessary
#include "poker_solver/core/poker_card.h"                     // For Card utilities
#include "poker_solver/evaluator/table_hand_evaluator.h"  // For kInvalidRank

#include <algorithm> // For std::sort
#include <atomic>
#include <bit>       // For std::popcount, std::countr_zero (C++20)
#include <iostream>  // For std::cout, std::cerr
#include <limits>
#include <omp.h>
#include <sstream>
#include <stdexcept>
#include <utility> // For std::move
#include <vector>

// Use aliases for namespaces
namespace core = poker_solver::core;
namespace eval = poker_solver::eval; // For kInvalidRank

namespace poker_solver {
namespace ranges {

namespace {
static std::atomic<uint64_t> g_rrm_instance_counter{1};

struct CacheKey {
  uint64_t instance_id;
  uint64_t board_mask;
  bool operator==(const CacheKey &other) const {
    return instance_id == other.instance_id && board_mask == other.board_mask;
  }
};

struct CacheKeyHash {
  std::size_t operator()(const CacheKey &k) const {
    return std::hash<uint64_t>()(k.board_mask ^ (k.instance_id * 0x9e3779b97f4a7c15ULL));
  }
};

// Thread-local caches to completely eliminate lock contention
static thread_local std::unordered_map<CacheKey, std::vector<EvaluatedRiverCombo>, CacheKeyHash> tl_player_0_cache;
static thread_local std::unordered_map<CacheKey, std::vector<EvaluatedRiverCombo>, CacheKeyHash> tl_player_1_cache;
static thread_local std::unordered_map<CacheKey, std::vector<CompactRiverCombo>, CacheKeyHash> tl_compact_player_0_cache;
static thread_local std::unordered_map<CacheKey, std::vector<CompactRiverCombo>, CacheKeyHash> tl_compact_player_1_cache;
} // namespace

// --- Constructor ---

RiverRangeManager::RiverRangeManager(std::shared_ptr<core::HandStrengthEvaluator> evaluator)
    : evaluator_(std::move(evaluator)),
      instance_id_(g_rrm_instance_counter.fetch_add(1)) {
  if (!evaluator_) {
    throw std::invalid_argument("Hand evaluator cannot be null.");
  }
}

// --- Public Methods ---

const std::vector<EvaluatedRiverCombo> &RiverRangeManager::get_river_combos(
    size_t player_index,
    const std::vector<core::PrivateHand> &initial_player_range,
    uint64_t river_board_mask) {

  river_board_mask &= 0x000FFFFFFFFFFFFFULL;

  // Select the appropriate cache based on player index
  auto &cache = (player_index == 0) ? tl_player_0_cache : tl_player_1_cache;

  if (player_index > 1) { // Basic check for 2 players
    std::ostringstream oss;
    oss << "Invalid player index for RiverRangeManager: " << player_index;
    throw std::out_of_range(oss.str());
  }

  // --- Cache Lookup (Lock-Free Thread-Local) ---
  CacheKey key{instance_id_, river_board_mask};
  auto it = cache.find(key);
  if (it != cache.end()) {
    return it->second;
  }

  // --- DEBUG LOGGING ---
  // std::cout << "[RRM_GET] Cache MISS. Board: 0x" << std::hex <<
  // river_board_mask << std::dec << ". Calculating..." << std::endl;
  // --- END DEBUG ---

  // --- Not found in cache, calculate it ---
  // Call the private method to do the calculation and caching
  return calculate_and_cache_river_combos(player_index, initial_player_range,
                                      river_board_mask);
}

// Overload for vector<int> board input
const std::vector<EvaluatedRiverCombo> &RiverRangeManager::get_river_combos(
    size_t player_index,
    const std::vector<core::PrivateHand> &initial_player_range,
    const std::vector<int> &river_board_ints) {

  // Convert board vector to mask, includes validation via CardIntsToUint64
  uint64_t river_board_mask;
  try {
    river_board_mask = core::Card::CardIntsToUint64(river_board_ints);
  } catch (const std::out_of_range &e) {
    std::ostringstream oss;
    oss << "Invalid card integer in river board vector: " << e.what();
    throw std::invalid_argument(oss.str());
  }
  // Delegate to the mask version
  return get_river_combos(player_index, initial_player_range, river_board_mask);
}

// --- Private Calculation and Caching Method ---

const std::vector<EvaluatedRiverCombo> &RiverRangeManager::calculate_and_cache_river_combos(
    size_t player_index,
    const std::vector<core::PrivateHand> &initial_player_range,
    uint64_t river_board_mask) {

  // --- DEBUG LOGGING ---
  // std::cout << "[RRM_CALC] P" << player_index << " Board: 0x" << std::hex <<
  // river_board_mask << std::dec
  //       << " InitialRangeSize: " << initial_player_range.size() << std::endl;
  // --- END DEBUG ---

  // Validate board mask represents 5 cards
  int pop_count = 0;
#if defined(__cpp_lib_bitops) && __cpp_lib_bitops >= 201907L
  pop_count = std::popcount(river_board_mask);
#elif defined(__GNUC__) || defined(__clang__)
  pop_count = __builtin_popcountll(river_board_mask);
#else
  // Fallback popcount for older compilers
  uint64_t temp_mask = river_board_mask;
  while (temp_mask > 0) {
    temp_mask &= (temp_mask - 1);
    pop_count++;
  }
#endif

  if (pop_count != 5) {
    std::ostringstream oss;
    oss << "River board mask must represent exactly 5 cards. Mask: 0x"
        << std::hex << river_board_mask << " has " << std::dec << pop_count
        << " cards.";
    throw std::invalid_argument(oss.str());
  }

  std::vector<EvaluatedRiverCombo> calculated_combos;
  calculated_combos.reserve(
      initial_player_range.size()); // Pre-allocate approx size

  for (size_t i = 0; i < initial_player_range.size(); ++i) {
    const core::PrivateHand &hand = initial_player_range[i];
    uint64_t private_mask = hand.GetBoardMask();

    // Skip hands that conflict with the river board
    if (core::Card::DoBoardsOverlap(private_mask, river_board_mask)) {
      // --- DEBUG LOGGING ---
      // std::cout << "[RRM_CALC] Skipping hand " << hand.ToString()
      //           << " (Idx " << i << ") due to board conflict with 0x" <<
      //           std::hex << river_board_mask << std::dec << std::endl;
      // --- END DEBUG ---
      continue;
    }

    // Evaluate the 7-card hand rank using the injected evaluator
    int rank = evaluator_->GetHandRank(private_mask, river_board_mask);

    // --- DEBUG LOGGING ---
    // std::cout << "[RRM_CALC] Hand: " << hand.ToString()
    //           << " (Orig Idx " << i << "), Rank: " << rank << std::endl;
    // --- END DEBUG ---

    calculated_combos.emplace_back(hand, rank, i);
  }

  // --- DEBUG LOGGING ---
  // std::cout << "[RRM_CALC] Calculated combos size before sort: "
  //           << calculated_combos.size() << " for Board: 0x" << std::hex <<
  //           river_board_mask << std::dec << std::endl;
  // --- END DEBUG ---

  // Sort the results by rank.
  // NOTE: Sorting descending by rank number (worst hand first).
  std::sort(
      calculated_combos.begin(), calculated_combos.end(),
      [](const EvaluatedRiverCombo &lhs, const EvaluatedRiverCombo &rhs) {
        // Treat invalid ranks as the absolute worst
        bool lhs_invalid =
            (lhs.rank == eval::TableHandEvaluator::kInvalidRank || lhs.rank == -1);
        bool rhs_invalid =
            (rhs.rank == eval::TableHandEvaluator::kInvalidRank || rhs.rank == -1);

        if (lhs_invalid && rhs_invalid)
          return false; // Equal (both invalid)
        if (lhs_invalid)
          return true; // Invalid is "greater" (worse) than valid
        if (rhs_invalid)
          return false; // Valid is "less" (better) than invalid

        // Both valid, sort descending by rank number (worst first)
        return lhs.rank > rhs.rank;
      });

  // --- Cache Insertion (Lock-Free Thread-Local) ---
  // Select cache again
  auto &cache = (player_index == 0) ? tl_player_0_cache : tl_player_1_cache;
  CacheKey key{instance_id_, river_board_mask};
  auto result = cache.emplace(key, std::move(calculated_combos));
  return result.first->second;
}

std::vector<CompactRiverCombo> RiverRangeManager::build_compact_combos(
    const std::vector<core::PrivateHand> &initial_player_range,
    uint64_t clean_board_mask) const {
  std::vector<CompactRiverCombo> combos;
  combos.reserve(initial_player_range.size());

  for (size_t i = 0; i < initial_player_range.size(); ++i) {
    const core::PrivateHand &hand = initial_player_range[i];
    uint64_t private_mask = hand.GetBoardMask();
    if (core::Card::DoBoardsOverlap(private_mask, clean_board_mask)) {
      continue;
    }
    int raw_rank = evaluator_->GetHandRank(private_mask, clean_board_mask);
    uint16_t packed_rank =
        (raw_rank == eval::TableHandEvaluator::kInvalidRank || raw_rank < 0 ||
         raw_rank > static_cast<int>(std::numeric_limits<uint16_t>::max()))
            ? std::numeric_limits<uint16_t>::max()
            : static_cast<uint16_t>(raw_rank);
    combos.push_back(CompactRiverCombo{
        packed_rank,
        static_cast<uint16_t>(i),
        static_cast<uint8_t>(hand.Card1Int()),
        static_cast<uint8_t>(hand.Card2Int()),
        0});
  }

  std::sort(combos.begin(), combos.end(),
            [](const CompactRiverCombo &lhs, const CompactRiverCombo &rhs) {
              return lhs.rank > rhs.rank;
            });
  return combos;
}

void RiverRangeManager::precompute_compact_river_cache(
    uint64_t initial_board_mask,
    const std::vector<core::PrivateHand> &range_0,
    const std::vector<core::PrivateHand> &range_1) {
  uint64_t clean_init = initial_board_mask & 0x000FFFFFFFFFFFFFULL;
  int board_cards = std::popcount(clean_init);

  if (precomputed_board_cards_ == board_cards &&
      precomputed_initial_board_ == clean_init &&
      precomputed_range_sizes_[0] == range_0.size() &&
      precomputed_range_sizes_[1] == range_1.size()) {
    return;
  }

  precomputed_initial_board_ = clean_init;
  precomputed_range_sizes_[0] = range_0.size();
  precomputed_range_sizes_[1] = range_1.size();

  if (board_cards < 3 || board_cards > 5) {
    precomputed_board_cards_ = 0;
    flat_compact_cache_[0].clear();
    flat_compact_cache_[1].clear();
    return;
  }

  precomputed_board_cards_ = board_cards;
  if (board_cards == 5) {
    flat_compact_cache_[0].assign(1, {});
    flat_compact_cache_[1].assign(1, {});
    flat_compact_cache_[0][0] = build_compact_combos(range_0, clean_init);
    flat_compact_cache_[1][0] = build_compact_combos(range_1, clean_init);
  } else if (board_cards == 4) {
    flat_compact_cache_[0].assign(52, {});
    flat_compact_cache_[1].assign(52, {});
#pragma omp parallel for schedule(dynamic)
    for (int r = 0; r < 52; ++r) {
      uint64_t r_bit = 1ULL << r;
      if ((clean_init & r_bit) != 0)
        continue;
      uint64_t final_mask = clean_init | r_bit;
      flat_compact_cache_[0][r] = build_compact_combos(range_0, final_mask);
      flat_compact_cache_[1][r] = build_compact_combos(range_1, final_mask);
    }
  } else {
    flat_compact_cache_[0].assign(52 * 52, {});
    flat_compact_cache_[1].assign(52 * 52, {});
    std::vector<std::pair<int, int>> pairs;
    pairs.reserve(1176);
    for (int c1 = 0; c1 < 52; ++c1) {
      if ((clean_init & (1ULL << c1)) != 0)
        continue;
      for (int c2 = c1 + 1; c2 < 52; ++c2) {
        if ((clean_init & (1ULL << c2)) != 0)
          continue;
        pairs.emplace_back(c1, c2);
      }
    }
#pragma omp parallel for schedule(dynamic)
    for (size_t idx = 0; idx < pairs.size(); ++idx) {
      int c1 = pairs[idx].first;
      int c2 = pairs[idx].second;
      int slot = c1 * 52 + c2;
      uint64_t final_mask = clean_init | (1ULL << c1) | (1ULL << c2);
      flat_compact_cache_[0][slot] = build_compact_combos(range_0, final_mask);
      flat_compact_cache_[1][slot] = build_compact_combos(range_1, final_mask);
    }
  }
}

const std::vector<CompactRiverCombo> &RiverRangeManager::get_compact_river_combos(
    size_t player_index,
    const std::vector<core::PrivateHand> &initial_player_range,
    uint64_t river_board_mask) {
  if (player_index > 1) {
    throw std::out_of_range("Invalid player index for RiverRangeManager: " +
                            std::to_string(player_index));
  }

  uint64_t clean_final = river_board_mask & 0x000FFFFFFFFFFFFFULL;
  if (precomputed_board_cards_ == 5 &&
      clean_final == precomputed_initial_board_ &&
      initial_player_range.size() == precomputed_range_sizes_[player_index]) {
    return flat_compact_cache_[player_index][0];
  } else if (precomputed_board_cards_ == 4 &&
             initial_player_range.size() == precomputed_range_sizes_[player_index] &&
             (clean_final & precomputed_initial_board_) == precomputed_initial_board_) {
    uint64_t rc_code = (river_board_mask >> 58) & 0x3FULL;
    int r = -1;
    if (rc_code >= 1 && rc_code <= 52) {
      r = static_cast<int>(rc_code - 1);
    } else {
      uint64_t diff = clean_final ^ precomputed_initial_board_;
      if (std::popcount(diff) == 1) {
        r = std::countr_zero(diff);
      }
    }
    if (r >= 0 && r < 52 && !flat_compact_cache_[player_index][r].empty()) {
      return flat_compact_cache_[player_index][r];
    }
  } else if (precomputed_board_cards_ == 3 &&
             initial_player_range.size() == precomputed_range_sizes_[player_index] &&
             (clean_final & precomputed_initial_board_) == precomputed_initial_board_) {
    uint64_t tc_code = (river_board_mask >> 52) & 0x3FULL;
    uint64_t rc_code = (river_board_mask >> 58) & 0x3FULL;
    int c1 = -1, c2 = -1;
    if (tc_code >= 1 && tc_code <= 52 && rc_code >= 1 && rc_code <= 52) {
      c1 = static_cast<int>(tc_code - 1);
      c2 = static_cast<int>(rc_code - 1);
    } else {
      uint64_t diff = clean_final ^ precomputed_initial_board_;
      if (std::popcount(diff) == 2) {
        c1 = std::countr_zero(diff);
        c2 = std::countr_zero(diff & (diff - 1));
      }
    }
    if (c1 >= 0 && c2 >= 0 && c1 != c2) {
      if (c1 > c2)
        std::swap(c1, c2);
      int slot = c1 * 52 + c2;
      if (!flat_compact_cache_[player_index][slot].empty()) {
        return flat_compact_cache_[player_index][slot];
      }
    }
  }

  auto &cache =
      (player_index == 0) ? tl_compact_player_0_cache : tl_compact_player_1_cache;
  CacheKey key{instance_id_, clean_final};
  auto it = cache.find(key);
  if (it != cache.end()) {
    return it->second;
  }

  if (std::popcount(clean_final) != 5) {
    throw std::invalid_argument("River board mask must represent exactly 5 cards.");
  }
  auto result = cache.emplace(key, build_compact_combos(initial_player_range, clean_final));
  return result.first->second;
}

} // namespace ranges
} // namespace poker_solver
