#ifndef POKER_SOLVER_RANGES_RANGE_DISTRIBUTION_MANAGER_H_
#define POKER_SOLVER_RANGES_RANGE_DISTRIBUTION_MANAGER_H_

#include "poker_solver/ranges/hole_card_combination.h"
#include "poker_solver/core/poker_card.h"
#include <array>
#include <vector>
#include <cstdint>
#include <unordered_map>
#include <optional>
#include <stdexcept>
#include <string>

namespace poker_solver {
namespace ranges {

// Manages initial private hand ranges for multiple players.
class PrivateHandManager {
 public:
  PrivateHandManager(
      std::vector<std::vector<core::PrivateHand>> initial_ranges,
      uint64_t initial_board_mask);

  // Modern snake_case methods
  size_t get_num_players() const { return num_players_; }
  size_t GetNumPlayers() const { return get_num_players(); }

  size_t num_hands(size_t p) const { return player_ranges_[p].size(); }
  const int* same_hand_opp_indices(size_t p) const { return same_hand_opp_idx_[p].data(); }
  const uint8_t* hand_card1(size_t p) const { return hand_card1_[p].data(); }
  const uint8_t* hand_card2(size_t p) const { return hand_card2_[p].data(); }
  const uint64_t* hand_masks(size_t p) const { return hand_masks_[p].data(); }

  const std::vector<core::PrivateHand>& get_player_range(size_t player_index) const {
    if (__builtin_expect(player_index >= num_players_, 0)) {
      throw std::out_of_range("Invalid player index in get_player_range: " +
                              std::to_string(player_index));
    }
    return player_ranges_[player_index];
  }
  const std::vector<core::PrivateHand>& GetPlayerRange(size_t player_index) const {
    return get_player_range(player_index);
  }

  std::optional<size_t> get_opponent_hand_index(size_t from_player_index,
                                               size_t to_player_index,
                                               size_t from_hand_index) const;
  std::optional<size_t> GetOpponentHandIndex(size_t from_player_index,
                                             size_t to_player_index,
                                             size_t from_hand_index) const {
    return get_opponent_hand_index(from_player_index, to_player_index, from_hand_index);
  }

  const std::vector<double>& get_initial_reach_probs(size_t player_index) const;
  const std::vector<double>& GetInitialReachProbs(size_t player_index) const {
    return get_initial_reach_probs(player_index);
  }

  void set_relative_probs(uint64_t initial_board_mask);
  void SetRelativeProbs(uint64_t initial_board_mask) {
    set_relative_probs(initial_board_mask);
  }

  bool is_suit_pair_symmetric(int suit1, int suit2) const {
    if (suit1 == suit2) return true;
    if (suit1 < 0 || suit1 >= 4 || suit2 < 0 || suit2 >= 4) return false;
    return suit_pair_symmetric_[suit1][suit2];
  }
  bool IsSuitPairSymmetric(int suit1, int suit2) const {
    return is_suit_pair_symmetric(suit1, suit2);
  }

  bool is_all_suits_symmetric() const {
    return suit_pair_symmetric_[0][1] && suit_pair_symmetric_[0][2] &&
           suit_pair_symmetric_[0][3] && suit_pair_symmetric_[1][2] &&
           suit_pair_symmetric_[1][3] && suit_pair_symmetric_[2][3];
  }
  bool IsAllSuitsSymmetric() const {
    return is_all_suits_symmetric();
  }

  const std::vector<int>& get_suit_swap_indices(size_t player_index, int suit1, int suit2) const {
    return suit_swap_indices_[player_index][suit1][suit2];
  }
  const std::vector<int>& GetSuitSwapIndices(size_t player_index, int suit1, int suit2) const {
    return get_suit_swap_indices(player_index, suit1, suit2);
  }

  double calculate_valid_deal_mass(
      const std::vector<std::vector<double>> &reach_probs) const;
  double CalculateValidDealMass(
      const std::vector<std::vector<double>> &reach_probs) const {
    return calculate_valid_deal_mass(reach_probs);
  }

  double get_valid_deal_mass() const { return valid_deal_mass_; }
  double GetValidDealMass() const { return get_valid_deal_mass(); }

 private:
  void calculate_initial_reach_probs();
  bool compute_suit_pair_symmetry(int suit1, int suit2) const;
  void compute_suit_swap_indices();

  size_t num_players_;
  uint64_t initial_board_mask_;
  std::vector<std::vector<core::PrivateHand>> player_ranges_;
  std::unordered_map<std::size_t, std::vector<std::optional<size_t>>> hand_hash_to_indices_;
  std::vector<std::vector<double>> initial_reach_probs_;
  double valid_deal_mass_ = 1.0;
  std::array<std::array<bool, 4>, 4> suit_pair_symmetric_{};
  std::vector<std::array<std::array<std::vector<int>, 4>, 4>> suit_swap_indices_;
  std::array<std::vector<int>, 2> same_hand_opp_idx_;
  std::array<std::vector<uint8_t>, 2> hand_card1_;
  std::array<std::vector<uint8_t>, 2> hand_card2_;
  std::array<std::vector<uint64_t>, 2> hand_masks_;
};

using RangeDistributionManager = PrivateHandManager;

} // namespace ranges
} // namespace poker_solver

#endif // POKER_SOLVER_RANGES_RANGE_DISTRIBUTION_MANAGER_H_
