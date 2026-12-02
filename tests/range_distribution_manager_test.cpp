#include "gtest/gtest.h"
#include "poker_solver/ranges/range_distribution_manager.h" // Adjust path
#include "poker_solver/ranges/hole_card_combination.h"           // Adjust path
#include "poker_solver/core/poker_card.h"                    // Adjust path
#include <vector>
#include <memory>
#include <stdexcept>
#include <optional>
#include <numeric> // For std::accumulate
#include <cmath>   // For std::abs
#include <iostream> // For debug/warning output
#include <iomanip>  // For std::fixed, std::setprecision
#include <sstream>  // For HandVectorToString helper

// Use namespaces
using namespace poker_solver::core;
using namespace poker_solver::ranges;

// Test fixture for PrivateHandManager tests
class PrivateHandManagerTest : public ::testing::Test {
 protected:
  // Sample ranges (very small for manual probability calculation)
  // P0: AA, KK, AKs
  // P1: QQ, AKo
  std::vector<PrivateHand> range_p0_;
  std::vector<PrivateHand> range_p1_;

  // Card integers for convenience
  int ac_, ad_, ah_, as_, kc_, kd_, kh_, ks_, qc_, qd_, qh_, qs_;
  int h5_; // For board
  int qc_int_; // Specific int needed for test

  void SetUp() override {
    try {
      // Initialize card integers
      ac_ = Card::StringToInt("Ac").value(); ad_ = Card::StringToInt("Ad").value();
      ah_ = Card::StringToInt("Ah").value(); as_ = Card::StringToInt("As").value();
      kc_ = Card::StringToInt("Kc").value(); kd_ = Card::StringToInt("Kd").value();
      kh_ = Card::StringToInt("Kh").value(); ks_ = Card::StringToInt("Ks").value();
      qc_ = Card::StringToInt("Qc").value(); qd_ = Card::StringToInt("Qd").value();
      qh_ = Card::StringToInt("Qh").value(); qs_ = Card::StringToInt("Qs").value();
      h5_ = Card::StringToInt("5h").value();
      qc_int_ = Card::StringToInt("Qc").value(); // Store Qc int

      // Player 0 Range (6 AA combos, 6 KK combos, 4 AKs combos = 16 total)
      range_p0_.emplace_back(ac_, ad_); range_p0_.emplace_back(ac_, ah_); // Indices 0, 1
      range_p0_.emplace_back(ac_, as_); range_p0_.emplace_back(ad_, ah_); // Indices 2, 3
      range_p0_.emplace_back(ad_, as_); range_p0_.emplace_back(ah_, as_); // Indices 4, 5 (AA done)
      range_p0_.emplace_back(kc_, kd_); range_p0_.emplace_back(kc_, kh_); // Indices 6, 7
      range_p0_.emplace_back(kc_, ks_); range_p0_.emplace_back(kd_, kh_); // Indices 8, 9
      range_p0_.emplace_back(kd_, ks_); range_p0_.emplace_back(kh_, ks_); // Indices 10, 11 (KK done)
      range_p0_.emplace_back(ac_, kc_); range_p0_.emplace_back(ad_, kd_); // Indices 12, 13
      range_p0_.emplace_back(ah_, kh_); range_p0_.emplace_back(as_, ks_); // Indices 14, 15 (AKs done)

      // Player 1 Range (6 QQ combos, 12 AKo combos = 18 total)
      range_p1_.emplace_back(qc_, qd_); range_p1_.emplace_back(qc_, qh_); // Indices 0, 1
      range_p1_.emplace_back(qc_, qs_); range_p1_.emplace_back(qd_, qh_); // Indices 2, 3
      range_p1_.emplace_back(qd_, qs_); range_p1_.emplace_back(qh_, qs_); // Indices 4, 5 (QQ done)
      range_p1_.emplace_back(ac_, kd_); range_p1_.emplace_back(ac_, kh_); range_p1_.emplace_back(ac_, ks_); // Indices 6, 7, 8
      range_p1_.emplace_back(ad_, kc_); range_p1_.emplace_back(ad_, kh_); range_p1_.emplace_back(ad_, ks_); // Indices 9, 10, 11
      range_p1_.emplace_back(ah_, kc_); range_p1_.emplace_back(ah_, kd_); range_p1_.emplace_back(ah_, ks_); // Indices 12, 13, 14
      range_p1_.emplace_back(as_, kc_); range_p1_.emplace_back(as_, kd_); range_p1_.emplace_back(as_, kh_); // Indices 15, 16, 17 (AKo done)

    } catch (const std::exception& e) {
      FAIL() << "Setup failed: " << e.what();
    }
  }

  // Helper to calculate opponent weight sum for a given hand and board
  double CalculateOpponentWeightSum(
      const PrivateHand& player_hand,
      const std::vector<PrivateHand>& oppo_range,
      uint64_t board_mask) {
      uint64_t player_mask = player_hand.GetBoardMask();
      double opponent_weight_sum = 0.0;
      // std::cout << "      Calculating oppo sum for " << player_hand.ToString() << std::endl; // DEBUG
      for (const auto& oppo_hand : oppo_range) {
          uint64_t oppo_mask = oppo_hand.GetBoardMask();
          bool blocked_by_board = Card::DoBoardsOverlap(oppo_mask, board_mask);
          bool blocked_by_player = Card::DoBoardsOverlap(oppo_mask, player_mask);
          if (!blocked_by_board && !blocked_by_player) {
              opponent_weight_sum += oppo_hand.Weight();
              // std::cout << "        Adding weight for " << oppo_hand.ToString() << std::endl; // DEBUG
          } else {
              // std::cout << "        Skipping " << oppo_hand.ToString() << " (Board: " << blocked_by_board << ", Player: " << blocked_by_player << ")" << std::endl; // DEBUG
          }
      }
      // std::cout << "      Result = " << opponent_weight_sum << std::endl; // DEBUG
      return opponent_weight_sum;
  }

   // Helper to convert hand vector back to string for messages
    std::string HandVectorToString(const std::vector<std::string>& hand_strs) {
        std::ostringstream oss; // Use ostringstream
        oss << "{";
        for(size_t i = 0; i < hand_strs.size(); ++i) {
            oss << hand_strs[i] << (i == hand_strs.size() - 1 ? "" : ", ");
        }
        oss << "}";
        return oss.str();
    }
};

// --- Tests ---

TEST(PrivateHandManagerConstructorValidation, InvalidInputs) {
    // Empty ranges
    EXPECT_THROW(PrivateHandManager({}, 0), std::invalid_argument);
    // Mismatched player count (currently restricted to 2)
    std::vector<PrivateHand> r1 = {PrivateHand(0,1)};
    std::vector<PrivateHand> r2 = {PrivateHand(2,3)};
    std::vector<PrivateHand> r3 = {PrivateHand(4,5)};
    EXPECT_THROW(PrivateHandManager({r1}, 0), std::invalid_argument); // 1 player
    EXPECT_THROW(PrivateHandManager({r1, r2, r3}, 0), std::invalid_argument); // 3 players
}

TEST_F(PrivateHandManagerTest, Getters) {
    std::vector<std::vector<PrivateHand>> ranges = {range_p0_, range_p1_};
    PrivateHandManager phm(ranges, 0ULL); // Empty board

    EXPECT_EQ(phm.GetNumPlayers(), 2);
    EXPECT_EQ(phm.GetPlayerRange(0).size(), 16);
    EXPECT_EQ(phm.GetPlayerRange(1).size(), 18);
    EXPECT_THROW(phm.GetPlayerRange(2), std::out_of_range);
}

TEST_F(PrivateHandManagerTest, GetOpponentHandIndex) {
     std::vector<std::vector<PrivateHand>> ranges = {range_p0_, range_p1_};
     PrivateHandManager phm(ranges, 0ULL); // Empty board

     // Find P1's index for AcKd (which is index 6 in range_p1_)
     // starting from P0's AcKc (index 12 in range_p0_) - should fail
     EXPECT_FALSE(phm.GetOpponentHandIndex(0, 1, 12).has_value());

     // Find P1's index for AcKd (index 6) starting from P1's AcKd (index 6)
     EXPECT_EQ(phm.GetOpponentHandIndex(1, 1, 6).value(), 6);

     // Find P0's index for AcAd (index 0) starting from P1's AcKd (index 6) - should fail
     EXPECT_FALSE(phm.GetOpponentHandIndex(1, 0, 6).has_value());

     // Find P1's index for QQ (e.g., QcQd, index 0) starting from P0's AA (index 0) - should fail
     EXPECT_FALSE(phm.GetOpponentHandIndex(0, 1, 0).has_value());

     // Test invalid inputs
     EXPECT_FALSE(phm.GetOpponentHandIndex(0, 1, 99).has_value()); // Invalid hand index
     EXPECT_FALSE(phm.GetOpponentHandIndex(2, 1, 0).has_value()); // Invalid player index
     EXPECT_FALSE(phm.GetOpponentHandIndex(0, 2, 0).has_value()); // Invalid player index
}

TEST_F(PrivateHandManagerTest, GetInitialReachProbsEmptyBoard) {
    std::vector<std::vector<PrivateHand>> ranges = {range_p0_, range_p1_};
    PrivateHandManager phm(ranges, 0ULL); // Empty board

    const auto& probs_p0 = phm.GetInitialReachProbs(0);
    const auto& probs_p1 = phm.GetInitialReachProbs(1);

    EXPECT_EQ(probs_p0.size(), range_p0_.size());
    EXPECT_EQ(probs_p1.size(), range_p1_.size());

    // Manual calculation for a specific hand (e.g., P0's AcAd)
    // Pure hand weight normalized by the sum of unblocked hand weights
    double p0_sum = 0;
    for(size_t i=0; i<range_p0_.size(); ++i) {
        const auto& p0_hand = range_p0_[i];
        p0_sum += p0_hand.Weight();
    }
    ASSERT_GT(p0_sum, 0);
    double expected_prob_acad = range_p0_[0].Weight() / p0_sum;
    EXPECT_NEAR(probs_p0[0], expected_prob_acad, 1e-9); // Check AcAd (index 0)

    // Check sums
    double total_prob_p0 = std::accumulate(probs_p0.begin(), probs_p0.end(), 0.0);
    double total_prob_p1 = std::accumulate(probs_p1.begin(), probs_p1.end(), 0.0);
    EXPECT_NEAR(total_prob_p0, 1.0, 1e-9);
    EXPECT_NEAR(total_prob_p1, 1.0, 1e-9);
}

TEST_F(PrivateHandManagerTest, GetInitialReachProbsWithBoard) {
    // Board: Ac Qd 5h
    std::vector<int> board_ints = {ac_, qd_, h5_};
    uint64_t board_mask = Card::CardIntsToUint64(board_ints);
    std::vector<std::vector<PrivateHand>> ranges = {range_p0_, range_p1_};
    PrivateHandManager phm(ranges, board_mask);

    const auto& probs_p0 = phm.GetInitialReachProbs(0);
    const auto& probs_p1 = phm.GetInitialReachProbs(1);

    EXPECT_EQ(probs_p0.size(), range_p0_.size());
    EXPECT_EQ(probs_p1.size(), range_p1_.size());

    // 1. Check hands blocked DIRECTLY by board have zero probability
    EXPECT_DOUBLE_EQ(probs_p0[0], 0.0) << "AcAd blocked by Ac"; // AcAd index 0
    EXPECT_DOUBLE_EQ(probs_p0[1], 0.0) << "AcAh blocked by Ac"; // AcAh index 1
    EXPECT_DOUBLE_EQ(probs_p0[2], 0.0) << "AcAs blocked by Ac"; // AcAs index 2
    EXPECT_DOUBLE_EQ(probs_p0[12], 0.0) << "AcKc blocked by Ac"; // AcKc index 12
    EXPECT_DOUBLE_EQ(probs_p1[0], 0.0) << "QcQd blocked by Qd"; // QcQd index 0
    EXPECT_DOUBLE_EQ(probs_p1[3], 0.0) << "QdQh blocked by Qd"; // QdQh index 3
    EXPECT_DOUBLE_EQ(probs_p1[4], 0.0) << "QdQs blocked by Qd"; // QdQs index 4
    EXPECT_DOUBLE_EQ(probs_p1[6], 0.0) << "AcKd blocked by Ac"; // AcKd index 6
    // AdKc (Index 9) is NOT blocked by Ac Qd 5h

    // 2. Check hands NOT blocked by board have NON-ZERO probability
    EXPECT_GT(probs_p0[11], 0.0) << "KhKs should be possible"; // KhKs (Index 11)
    EXPECT_GT(probs_p0[15], 0.0) << "AsKs should be possible"; // AsKs (Index 15)
    EXPECT_GT(probs_p1[1], 0.0) << "QcQh should be possible"; // QcQh (Index 1)
    EXPECT_GT(probs_p1[9], 0.0) << "AdKc should be possible"; // AdKc (Index 9)
    EXPECT_GT(probs_p1[10], 0.0) << "AdKh should be possible"; // AdKh (Index 10)


    // 3. Check relative probabilities for two non-blocked hands for P0
    //    Hand A: KhKs (Index 11) vs Hand B: AhAs (Index 5)
    //    Board: Ac Qd 5h
    PrivateHand handA = range_p0_[11]; // KhKs
    PrivateHand handB = range_p0_[5];  // AhAs
    double weight_A = handA.Weight();
    double weight_B = handB.Weight();

    ASSERT_GT(weight_A, 1e-12);
    ASSERT_GT(weight_B, 1e-12);

    double final_prob_A = probs_p0[11];
    double final_prob_B = probs_p0[5];

    // Check if the ratio of final probabilities matches the ratio of hand weights
    if (std::abs(final_prob_B) > 1e-12 && std::abs(weight_B) > 1e-12) {
         EXPECT_NEAR(final_prob_A / final_prob_B, weight_A / weight_B, 1e-9)
             << "Probability ratio mismatch for KhKs vs AhAs";
    } else if (std::abs(final_prob_A) > 1e-12 || std::abs(weight_A) > 1e-12) {
        FAIL() << "Probability B is zero while A is non-zero, cannot compare ratios.";
    } // else both are zero, ratio is undefined but effectively equal (0/0), pass.


    // 4. Check sums == 1.0
    double total_prob_p0 = std::accumulate(probs_p0.begin(), probs_p0.end(), 0.0);
    double total_prob_p1 = std::accumulate(probs_p1.begin(), probs_p1.end(), 0.0);
    EXPECT_NEAR(total_prob_p0, 1.0, 1e-9) << "P0 probabilities do not sum to 1.0";
    EXPECT_NEAR(total_prob_p1, 1.0, 1e-9) << "P1 probabilities do not sum to 1.0";
}

TEST_F(PrivateHandManagerTest, ValidDealMassCalculation) {
    // 1. Both players hold only AA (6 combos each, each combo is compatible with exactly 1 opponent combo)
    int ac = Card::StringToInt("Ac").value(), ad = Card::StringToInt("Ad").value();
    int ah = Card::StringToInt("Ah").value(), as = Card::StringToInt("As").value();
    std::vector<PrivateHand> aa_range;
    aa_range.emplace_back(ac, ad); aa_range.emplace_back(ac, ah); aa_range.emplace_back(ac, as);
    aa_range.emplace_back(ad, ah); aa_range.emplace_back(ad, as); aa_range.emplace_back(ah, as);

    PrivateHandManager phm_aa({aa_range, aa_range}, 0ULL);
    // True Z = 6 * (1/6) * (1/6) = 1/6
    EXPECT_NEAR(phm_aa.GetValidDealMass(), 1.0 / 6.0, 1e-9);

    // 2. Disjoint ranges: P0 has AA, P1 has KK -> Z = 1.0
    int kc = Card::StringToInt("Kc").value(), kd = Card::StringToInt("Kd").value();
    int kh = Card::StringToInt("Kh").value(), ks = Card::StringToInt("Ks").value();
    std::vector<PrivateHand> kk_range;
    kk_range.emplace_back(kc, kd); kk_range.emplace_back(kc, kh); kk_range.emplace_back(kc, ks);
    kk_range.emplace_back(kd, kh); kk_range.emplace_back(kd, ks); kk_range.emplace_back(kh, ks);

    PrivateHandManager phm_disjoint({aa_range, kk_range}, 0ULL);
    EXPECT_NEAR(phm_disjoint.GetValidDealMass(), 1.0, 1e-9);
}

TEST_F(PrivateHandManagerTest, SuitPairSymmetry) {
    // Full symmetric AA range
    int ac = Card::StringToInt("Ac").value(), ad = Card::StringToInt("Ad").value();
    int ah = Card::StringToInt("Ah").value(), as = Card::StringToInt("As").value();
    std::vector<PrivateHand> aa_range;
    aa_range.emplace_back(ac, ad); aa_range.emplace_back(ac, ah); aa_range.emplace_back(ac, as);
    aa_range.emplace_back(ad, ah); aa_range.emplace_back(ad, as); aa_range.emplace_back(ah, as);

    PrivateHandManager phm_sym({aa_range, aa_range}, 0ULL);
    for (int s1 = 0; s1 < 4; ++s1) {
        for (int s2 = 0; s2 < 4; ++s2) {
            EXPECT_TRUE(phm_sym.IsSuitPairSymmetric(s1, s2));
        }
    }
    EXPECT_TRUE(phm_sym.IsAllSuitsSymmetric());

    // Add asymmetric combo (AdKd without AcKc) to P0
    int kd = Card::StringToInt("Kd").value();
    std::vector<PrivateHand> asym_range = aa_range;
    asym_range.emplace_back(ad, kd);

    PrivateHandManager phm_asym({asym_range, aa_range}, 0ULL);
    // Diamonds (suit 1) and Clubs (suit 0) are NOT symmetric
    EXPECT_FALSE(phm_asym.IsSuitPairSymmetric(0, 1));
    EXPECT_FALSE(phm_asym.IsSuitPairSymmetric(1, 0));
    EXPECT_FALSE(phm_asym.IsAllSuitsSymmetric());
}

