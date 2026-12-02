#include "gtest/gtest.h"
#include "poker_solver/core/canonical_flop_isomorphism.h"
#include "poker_solver/core/poker_card.h"
#include "poker_solver/tree/game_tree_node_types.h"
#include <numeric>
#include <set>
#include <unordered_set>
#include <array>

namespace poker_solver {
namespace utils {

class CanonicalFlopIsomorphismTest : public ::testing::Test {
protected:
    void SetUp() override {}
};

// 1. Total number of canonical flops must be exactly 1,755
TEST_F(CanonicalFlopIsomorphismTest, CanonicalFlopCount) {
    const auto& canonical_flops = FlopIsomorphism::GetCanonicalFlops();
    EXPECT_EQ(canonical_flops.size(), 1755u);
}

// 2. Sum of weights across all canonical flops must be exactly 22,100 (C(52, 3))
TEST_F(CanonicalFlopIsomorphismTest, TotalWeightSum) {
    const auto& canonical_flops = FlopIsomorphism::GetCanonicalFlops();
    double total_weight = 0.0;
    for (const auto& flop : canonical_flops) {
        total_weight += flop.second;
    }
    EXPECT_DOUBLE_EQ(total_weight, 22100.0);
}

// 3. Permutation counts: sum of counts per canonical flop equals its weight,
// and grand total equals 22,100.
TEST_F(CanonicalFlopIsomorphismTest, PermutationCountsConsistency) {
    const auto& canonical_flops = FlopIsomorphism::GetCanonicalFlops();
    const auto& perm_counts = FlopIsomorphism::GetCanonicalFlopPermCounts();

    ASSERT_EQ(canonical_flops.size(), perm_counts.size());

    int grand_total = 0;
    for (size_t i = 0; i < canonical_flops.size(); ++i) {
        int sum_counts = 0;
        for (int p = 0; p < 24; ++p) {
            EXPECT_GE(perm_counts[i][p], 0);
            sum_counts += perm_counts[i][p];
        }
        EXPECT_EQ(sum_counts, static_cast<int>(canonical_flops[i].second));
        grand_total += sum_counts;
    }
    EXPECT_EQ(grand_total, 22100);
}

// 4. All 24 permutations are valid permutations of {0, 1, 2, 3}
TEST_F(CanonicalFlopIsomorphismTest, AllPermutationsAreValidBijection) {
    std::set<std::array<int, 4>> unique_perms;
    for (int p = 0; p < 24; ++p) {
        const auto& perm = FlopIsomorphism::GetPermutationByIndex(p);
        std::set<int> elements(perm.begin(), perm.end());
        EXPECT_EQ(elements.size(), 4u);
        for (int s = 0; s < 4; ++s) {
            EXPECT_TRUE(elements.count(s) > 0);
        }
        unique_perms.insert(perm);
    }
    EXPECT_EQ(unique_perms.size(), 24u);
}

// 5. Canonical board transformation is idempotent
TEST_F(CanonicalFlopIsomorphismTest, CanonicalBoardIsIdempotent) {
    const auto& canonical_flops = FlopIsomorphism::GetCanonicalFlops();
    for (const auto& flop : canonical_flops) {
        uint64_t canon_again = FlopIsomorphism::GetCanonicalBoard(flop.first);
        EXPECT_EQ(canon_again, flop.first);
    }
}

// 6. River board mask keys remain unique across different (flop, turn, river) histories
TEST_F(CanonicalFlopIsomorphismTest, RiverBoardMaskKeyUniqueness) {
    int as = core::Card::StringToInt("As").value();
    int ks = core::Card::StringToInt("Ks").value();
    int c2s = core::Card::StringToInt("2s").value();
    int c3s = core::Card::StringToInt("3s").value();
    int c2c = core::Card::StringToInt("2c").value();

    uint64_t flop_a = (1ULL << as) | (1ULL << ks) | (1ULL << c2s);
    uint64_t turn_a = core::encode_next_board_mask(flop_a, core::GameRound::kTurn, c2c);
    uint64_t river_a = core::encode_next_board_mask(turn_a, core::GameRound::kRiver, c3s);

    uint64_t flop_b = (1ULL << as) | (1ULL << ks) | (1ULL << c3s);
    uint64_t turn_b = core::encode_next_board_mask(flop_b, core::GameRound::kTurn, c2c);
    uint64_t river_b = core::encode_next_board_mask(turn_b, core::GameRound::kRiver, c2s);

    EXPECT_NE(river_a, river_b);
    EXPECT_EQ(core::Card::Uint64ToCardInts(river_a), core::Card::Uint64ToCardInts(river_b));
    for (int c = 0; c < 52; ++c) {
        uint64_t card_mask = 1ULL << c;
        EXPECT_EQ(core::Card::DoBoardsOverlap(card_mask, river_a),
                  core::Card::DoBoardsOverlap(card_mask, river_b));
    }

    const auto& canonical_flops = FlopIsomorphism::GetCanonicalFlops();
    uint64_t as_ks_mask = (1ULL << as) | (1ULL << ks);
    std::unordered_set<uint64_t> river_keys;
    size_t total_paths = 0;

    for (const auto& flop : canonical_flops) {
        uint64_t cmask = flop.first;
        if ((cmask & as_ks_mask) != as_ks_mask) continue;

        auto flop_iso = FlopIsomorphism::GetSuitIsoOffset(cmask);
        for (int t = 0; t < 52; ++t) {
            if (core::Card::DoBoardsOverlap(1ULL << t, cmask)) continue;
            if (flop_iso[t % 4] < 0) continue;

            uint64_t tmask = core::encode_next_board_mask(cmask, core::GameRound::kTurn, t);
            uint64_t turn_card_code = (tmask >> 52) & 0x3FULL;
            ASSERT_EQ(turn_card_code, static_cast<uint64_t>(t + 1));
            uint64_t prior_street_mask =
                (tmask & 0x000FFFFFFFFFFFFFULL) & ~(1ULL << (turn_card_code - 1));
            auto initial_iso = FlopIsomorphism::GetSuitIsoOffset(prior_street_mask);
            auto current_iso = FlopIsomorphism::GetSuitIsoOffset(tmask);
            for (int s = 0; s < 4; ++s) {
                if (current_iso[s] < 0) {
                    int canon = s + current_iso[s];
                    int initial_canon = (initial_iso[s] < 0) ? (s + initial_iso[s]) : s;
                    int initial_canon_target =
                        (initial_iso[canon] < 0) ? (canon + initial_iso[canon]) : canon;
                    if (initial_canon != initial_canon_target) {
                        current_iso[s] = 0;
                    }
                }
            }

            for (int r = 0; r < 52; ++r) {
                if (core::Card::DoBoardsOverlap(1ULL << r, tmask)) continue;
                if (current_iso[r % 4] < 0) continue;

                uint64_t rmask = core::encode_next_board_mask(tmask, core::GameRound::kRiver, r);
                river_keys.insert(rmask);
                ++total_paths;
            }
        }
    }

    EXPECT_GT(total_paths, 0u);
    EXPECT_EQ(river_keys.size(), total_paths);
}

} // namespace utils
} // namespace poker_solver
