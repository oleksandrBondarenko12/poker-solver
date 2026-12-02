#ifndef POKER_SOLVER_CORE_GAME_TREE_NODE_H_
#define POKER_SOLVER_CORE_GAME_TREE_NODE_H_

#include <cstdint>
#include <string>
#include <stdexcept>

namespace poker_solver {
namespace core {

// Enum representing the different betting rounds in Hold'em.
enum class GameRound { kPreflop = 0, kFlop = 1, kTurn = 2, kRiver = 3 };

// Enum representing the possible types of nodes in the game tree.
enum class GameTreeNodeType : uint8_t { kAction = 0, kChance = 1, kShowdown = 2, kTerminal = 3 };

// Enum representing the possible actions a player can take, plus game states.
enum class PokerAction {
  kBegin,      // Represents the absolute start of the game/tree
  kRoundBegin, // Represents the start of a betting round
  kBet,
  kRaise,
  kCheck,
  kFold,
  kCall
};

// Flat index referencing a specific node inside GameTree's SoA arrays.
struct NodeRef {
    GameTreeNodeType type;
    uint32_t index;

    // Helper for debugging/comparisons
    bool operator==(const NodeRef& other) const {
        return type == other.type && index == other.index;
    }
};
constexpr NodeRef kNullNode = {GameTreeNodeType::kTerminal, 0xFFFFFFFF};

class GameTreeNode {
public:
  // Modern snake_case static helpers
  static GameRound int_to_game_round(int round_int) {
    if (round_int < 0 || round_int > 3) throw std::out_of_range("Invalid round int");
    return static_cast<GameRound>(round_int);
  }
  static int game_round_to_int(GameRound game_round) {
    return static_cast<int>(game_round);
  }
  static std::string game_round_to_string(GameRound game_round) {
    switch (game_round) {
      case GameRound::kPreflop: return "Preflop";
      case GameRound::kFlop:    return "Flop";
      case GameRound::kTurn:    return "Turn";
      case GameRound::kRiver:   return "River";
      default: return "Unknown";
    }
  }

  // Backward-compatibility wrappers
  static GameRound IntToGameRound(int round_int) { return int_to_game_round(round_int); }
  static int GameRoundToInt(GameRound game_round) { return game_round_to_int(game_round); }
  static std::string GameRoundToString(GameRound game_round) { return game_round_to_string(game_round); }
};

inline uint64_t encode_next_board_mask(uint64_t current_board_mask,
                                       GameRound round_after_chance,
                                       int card_int) {
  uint64_t outcome_board_mask = 1ULL << card_int;
  uint64_t base_cards = current_board_mask & 0x000FFFFFFFFFFFFFULL;
  if (round_after_chance == GameRound::kTurn) {
    return base_cards | outcome_board_mask |
           (static_cast<uint64_t>(card_int + 1) << 52);
  }
  if (round_after_chance == GameRound::kRiver) {
    uint64_t turn_card_bits = current_board_mask & (0x3FULL << 52);
    return base_cards | outcome_board_mask | turn_card_bits |
           (static_cast<uint64_t>(card_int + 1) << 58);
  }
  return current_board_mask | outcome_board_mask;
}

} // namespace core
} // namespace poker_solver

#endif // POKER_SOLVER_CORE_GAME_TREE_NODE_H_
