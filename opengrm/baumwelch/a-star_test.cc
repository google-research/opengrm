// Copyright 2026 The OpenGrm Authors.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// Enable --logtostderr --v=1 to see the actual number of states explored.

#include "opengrm/baumwelch/a-star.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "openfst/compat/file_path.h"
#include "gtest/gtest.h"
#include "absl/log/check.h"
#include "openfst/lib/arc-map.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/cache.h"
#include "openfst/lib/equal.h"
#include "openfst/lib/float-weight.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/properties.h"
#include "openfst/lib/shortest-distance.h"
#include "openfst/lib/string-weight.h"
#include "openfst/lib/symbol-table.h"
#include "openfst/lib/vector-fst.h"
#include "openfst/lib/weight.h"

namespace fst {
namespace {

class AStarTest : public ::testing::Test {
 protected:
  void SetUp() final {
    const std::string path =
        fst::JoinPath(std::string("."),
                       "opengrm/baumwelch/testdata/a-star");
    const std::string nfa_name = fst::JoinPath(path, "nfa.fst");
    const std::string shortest_name = fst::JoinPath(path, "shortest.fst");

    nfa_.reset(VectorFst<LogArc>::Read(nfa_name));
    CHECK(nfa_ != nullptr);
    shortest_.reset(VectorFst<LogArc>::Read(shortest_name));
    CHECK(shortest_ != nullptr);
  }

  std::unique_ptr<VectorFst<LogArc>> nfa_;
  std::unique_ptr<VectorFst<LogArc>> shortest_;
};

TEST_F(AStarTest, AStarTest) {
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(*nfa_, &shortest);

  EXPECT_TRUE(Equal(*shortest_, shortest));
}

TEST_F(AStarTest, SupportsInPlaceAliasing) {
  VectorFst<LogArc> fst(*nfa_);
  AStarSingleShortestString(fst, &fst);

  EXPECT_TRUE(Equal(*shortest_, fst));
}

TEST(AStarEdgeCaseTest, ConvertingEstimateOutOfBoundsAndNegativeState) {
  const std::vector<LogWeight> beta = {LogWeight(1.5f), LogWeight(2.5f)};
  const ConvertingAStarEstimate<LogArc::StateId, TropicalWeight, LogWeight>
      estimate(beta);
  EXPECT_EQ(estimate(0), TropicalWeight(1.5f));
  EXPECT_EQ(estimate(1), TropicalWeight(2.5f));
  EXPECT_EQ(estimate(2), TropicalWeight::Zero());
  EXPECT_EQ(estimate(kNoStateId), TropicalWeight::Zero());
}

TEST(AStarEdgeCaseTest, EmptyFstReturnsEmptyWithoutError) {
  VectorFst<LogArc> empty;
  VectorFst<LogArc> shortest;
  // Pre-populate output to ensure stale states are cleared on early return.
  const auto stale = shortest.AddState();
  shortest.SetStart(stale);
  shortest.SetFinal(stale, LogWeight::One());

  AStarSingleShortestString(empty, &shortest);
  EXPECT_EQ(shortest.Start(), kNoStateId);
  EXPECT_EQ(shortest.NumStates(), 0);
  EXPECT_EQ(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, NonCoaccessibleFstReturnsEmptyWithoutError) {
  VectorFst<LogArc> nfa;
  const auto s0 = nfa.AddState();
  const auto s1 = nfa.AddState();
  nfa.SetStart(s0);
  nfa.AddArc(s0, LogArc(1, 1, LogWeight(1.0f), s1));
  // No final state.
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest);
  EXPECT_EQ(shortest.Start(), kNoStateId);
  EXPECT_EQ(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, PropagatesInputError) {
  VectorFst<LogArc> bad;
  bad.SetProperties(kError, kError);
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(bad, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, PropagatesShortestDistanceError) {
  VectorFst<LogArc> bad;
  const auto s0 = bad.AddState();
  const auto s1 = bad.AddState();
  bad.SetStart(s0);
  bad.AddArc(s0, LogArc(1, 1, LogWeight::NoWeight(), s1));
  bad.SetFinal(s1, LogWeight::One());

  VectorFst<LogArc> shortest;
  AStarSingleShortestString(bad, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, HonorsFineDeltaInDeterminization) {
  // Two competing paths sharing prefix label 1 whose residual weights at the
  // NFA subset differ by less than kDelta (1/1024 ~= 9.77e-4). With coarse
  // kDelta quantization, both residuals quantize identically and label-order
  // tie-breaking picks the suboptimal "1 2"; with delta=1e-6, "1 3" wins.
  VectorFst<LogArc> nfa;
  const auto s0 = nfa.AddState();
  const auto s1a = nfa.AddState();
  const auto s1b = nfa.AddState();
  const auto s2 = nfa.AddState();
  nfa.SetStart(s0);
  nfa.AddArc(s0, LogArc(1, 1, LogWeight(1.0002f), s1a));
  nfa.AddArc(s0, LogArc(1, 1, LogWeight(1.0f), s1b));
  nfa.AddArc(s1a, LogArc(2, 2, LogWeight(1.0f), s2));
  nfa.AddArc(s1b, LogArc(3, 3, LogWeight(1.0f), s2));
  nfa.SetFinal(s2, LogWeight::One());

  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest, /*delta=*/1e-6f);
  ASSERT_EQ(shortest.Properties(kError, false), 0);
  ASSERT_NE(shortest.Start(), kNoStateId);
  // SingleShortestPathBacktrace numbers states in reverse (start -> ... -> 0).
  const auto first_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, shortest.Start()).Value();
  EXPECT_EQ(first_arc.ilabel, 1);
  const auto second_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, first_arc.nextstate).Value();
  EXPECT_EQ(second_arc.ilabel, 3);
}

class CountingIdentityMapper {
 public:
  using FromArc = LogArc;
  using ToArc = LogArc;

  explicit CountingIdentityMapper(int* arc_calls) : arc_calls_(arc_calls) {}

  ToArc operator()(const FromArc& arc) const {
    if (arc.nextstate != kNoStateId) ++(*arc_calls_);
    return arc;
  }

  constexpr MapFinalAction FinalAction() const { return MAP_NO_SUPERFINAL; }

  constexpr MapSymbolsAction InputSymbolsAction() const {
    return MAP_COPY_SYMBOLS;
  }

  constexpr MapSymbolsAction OutputSymbolsAction() const {
    return MAP_COPY_SYMBOLS;
  }

  constexpr uint64_t Properties(uint64_t props) const { return props; }

 private:
  int* arc_calls_;
};

class LazyErrorFst : public Fst<LogArc> {
 public:
  enum class FailPoint { kOnStart, kOnArcs };

  LazyErrorFst(FailPoint fail_point, std::shared_ptr<bool> error)
      : fail_point_(fail_point), error_(std::move(error)) {}

  StateId Start() const override {
    if (fail_point_ == FailPoint::kOnStart) {
      *error_ = true;
      return kNoStateId;
    }
    return 0;
  }

  Weight Final(StateId) const override { return Weight::One(); }

  size_t NumArcs(StateId) const override { return 0; }

  size_t NumInputEpsilons(StateId) const override { return 0; }

  size_t NumOutputEpsilons(StateId) const override { return 0; }

  uint64_t Properties(uint64_t mask, bool) const override {
    const uint64_t props = *error_ ? kError : uint64_t{0};
    return props & mask;
  }

  const std::string& Type() const override { return type_; }

  Fst<LogArc>* Copy(bool = false) const override {
    return new LazyErrorFst(fail_point_, error_);
  }

  const SymbolTable* InputSymbols() const override { return nullptr; }

  const SymbolTable* OutputSymbols() const override { return nullptr; }

  void InitStateIterator(StateIteratorData<LogArc>* data) const override {
    data->base = nullptr;
    data->nstates = fail_point_ == FailPoint::kOnStart ? 0 : 1;
  }

  void InitArcIterator(StateId, ArcIteratorData<LogArc>* data) const override {
    if (fail_point_ == FailPoint::kOnArcs) *error_ = true;
    data->base = nullptr;
    data->narcs = 0;
    data->arcs = nullptr;
  }

 private:
  FailPoint fail_point_;
  std::shared_ptr<bool> error_;
  std::string type_ = "lazy_error_fst";
};

TEST_F(AStarTest, BackwardDistanceMatchesShortestDistanceOnFixture) {
  std::vector<LogWeight> fast_beta;
  ASSERT_TRUE(internal::ComputeBackwardDistance(*nfa_, nfa_->Start(),
                                                kShortestDelta, &fast_beta));
  std::vector<LogWeight> ref_beta;
  ShortestDistance(*nfa_, &ref_beta, /*reverse=*/true, kShortestDelta);
  ASSERT_EQ(fast_beta.size(), ref_beta.size());
  for (size_t state = 0; state < ref_beta.size(); ++state) {
    if (ref_beta[state] == LogWeight::Zero()) {
      EXPECT_EQ(fast_beta[state], LogWeight::Zero()) << "state=" << state;
    } else {
      EXPECT_NEAR(fast_beta[state].Value(), ref_beta[state].Value(), 1e-4)
          << "state=" << state;
    }
  }
}

TEST(AStarEdgeCaseTest, ComputeBackwardDistanceMatchesShortestDistanceOnDag) {
  // Acyclic diamond with parallel arcs, multiple finals, dead-end branch,
  // unreachable state (state 0), and non-zero start state (state 2).
  VectorFst<LogArc> nfa;
  const auto unreachable = nfa.AddState();
  const auto dead_end = nfa.AddState();
  const auto start = nfa.AddState();
  const auto mid_a = nfa.AddState();
  const auto mid_b = nfa.AddState();
  const auto sink = nfa.AddState();
  nfa.SetStart(start);
  nfa.AddArc(unreachable, LogArc(9, 9, LogWeight(0.1), sink));
  nfa.AddArc(start, LogArc(1, 1, LogWeight(0.5), mid_a));
  nfa.AddArc(start, LogArc(1, 1, LogWeight(1.5), mid_a));
  nfa.AddArc(start, LogArc(1, 1, LogWeight(1.0), mid_b));
  nfa.AddArc(start, LogArc(2, 2, LogWeight(0.2), dead_end));
  nfa.AddArc(mid_a, LogArc(3, 3, LogWeight(1.25), sink));
  nfa.AddArc(mid_b, LogArc(4, 4, LogWeight(0.75), sink));
  nfa.SetFinal(mid_a, LogWeight(2.0));
  nfa.SetFinal(sink, LogWeight(0.25));
  std::vector<LogWeight> fast_beta;
  ASSERT_TRUE(internal::ComputeBackwardDistance(nfa, start, kShortestDelta,
                                                &fast_beta));
  std::vector<LogWeight> ref_beta;
  ShortestDistance(nfa, &ref_beta, /*reverse=*/true, kShortestDelta);
  for (const auto state : {dead_end, start, mid_a, mid_b, sink}) {
    const auto expected = static_cast<size_t>(state) < ref_beta.size()
                              ? ref_beta[state]
                              : LogWeight::Zero();
    EXPECT_TRUE(ApproxEqual(fast_beta[state], expected, kShortestDelta))
        << "state=" << state << " fast=" << fast_beta[state]
        << " ref=" << expected;
  }
  EXPECT_EQ(fast_beta[dead_end], LogWeight::Zero());
  EXPECT_EQ(fast_beta[unreachable], LogWeight::Zero());
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest);
  ASSERT_EQ(shortest.Properties(kError, false), 0);
  ASSERT_NE(shortest.Start(), kNoStateId);
  const auto first_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, shortest.Start()).Value();
  EXPECT_EQ(first_arc.ilabel, 1);
  const auto second_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, first_arc.nextstate).Value();
  EXPECT_EQ(second_arc.ilabel, 3);
}

TEST(AStarEdgeCaseTest, ComputeBackwardDistanceRespectsLeftSemiringOrder) {
  using LeftStringWeight = StringWeight<int, STRING_LEFT>;
  using LeftStringArc = ArcTpl<LeftStringWeight>;
  VectorFst<LeftStringArc> fst;
  const auto state_0 = fst.AddState();
  const auto state_1 = fst.AddState();
  const auto state_2 = fst.AddState();
  fst.SetStart(state_0);
  LeftStringWeight weight_01;
  weight_01.PushBack(1);
  weight_01.PushBack(2);
  LeftStringWeight weight_12;
  weight_12.PushBack(3);
  LeftStringWeight final_2;
  final_2.PushBack(4);
  fst.AddArc(state_0, LeftStringArc(1, 1, weight_01, state_1));
  fst.AddArc(state_1, LeftStringArc(2, 2, weight_12, state_2));
  fst.SetFinal(state_2, final_2);
  std::vector<LeftStringWeight> beta;
  ASSERT_TRUE(
      internal::ComputeBackwardDistance(fst, state_0, kShortestDelta, &beta));
  ASSERT_EQ(beta.size(), 3);
  LeftStringWeight expected_0;
  for (const int label : {1, 2, 3, 4}) expected_0.PushBack(label);
  LeftStringWeight expected_1;
  for (const int label : {3, 4}) expected_1.PushBack(label);
  EXPECT_EQ(beta[state_0], expected_0);
  EXPECT_EQ(beta[state_1], expected_1);
  EXPECT_EQ(beta[state_2], final_2);
}

TEST(AStarEdgeCaseTest, ComputeBackwardDistanceRejectsNonLeftSemiring) {
  using RightStringWeight = StringWeight<int, STRING_RIGHT>;
  using RightStringArc = ArcTpl<RightStringWeight>;
  VectorFst<RightStringArc> fst;
  const auto state_0 = fst.AddState();
  fst.SetStart(state_0);
  fst.SetFinal(state_0, RightStringWeight::One());
  std::vector<RightStringWeight> beta = {RightStringWeight::One()};
  EXPECT_FALSE(
      internal::ComputeBackwardDistance(fst, state_0, kShortestDelta, &beta));
  EXPECT_TRUE(beta.empty());
}

TEST(AStarEdgeCaseTest, FallsBackToShortestDistanceOnTwoStateCycle) {
  // Multi-state cycle where VectorFst does not eagerly set kCyclic, exercising
  // cycle detection inside ComputeAcyclicBeta and fallback to ShortestDistance.
  VectorFst<LogArc> nfa;
  const auto state_0 = nfa.AddState();
  const auto state_1 = nfa.AddState();
  const auto state_2 = nfa.AddState();
  nfa.SetStart(state_0);
  nfa.AddArc(state_0, LogArc(1, 1, LogWeight(1.0), state_1));
  nfa.AddArc(state_1, LogArc(2, 2, LogWeight(2.0), state_0));
  nfa.AddArc(state_0, LogArc(3, 3, LogWeight(0.5), state_2));
  nfa.SetFinal(state_1, LogWeight(0.5));
  nfa.SetFinal(state_2, LogWeight::One());
  ASSERT_EQ(nfa.Properties(kCyclic, false), 0);
  std::vector<LogWeight> fast_beta;
  ASSERT_TRUE(internal::ComputeBackwardDistance(nfa, state_0, kShortestDelta,
                                                &fast_beta));
  std::vector<LogWeight> ref_beta;
  ShortestDistance(nfa, &ref_beta, /*reverse=*/true, kShortestDelta);
  ASSERT_EQ(fast_beta.size(), ref_beta.size());
  for (size_t state = 0; state < ref_beta.size(); ++state) {
    EXPECT_TRUE(ApproxEqual(fast_beta[state], ref_beta[state], kShortestDelta));
  }
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest);
  ASSERT_EQ(shortest.Properties(kError, false), 0);
  ASSERT_NE(shortest.Start(), kNoStateId);
  const auto first_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, shortest.Start()).Value();
  EXPECT_EQ(first_arc.ilabel, 3);
}

TEST(AStarEdgeCaseTest, FallsBackToShortestDistanceOnSelfLoopCycle) {
  // Precomputing kCyclic on the self-loop exercises the cached-kCyclic shortcut
  // straight to ComputeCyclicBeta in ComputeBackwardDistance.
  VectorFst<LogArc> nfa;
  const auto state_0 = nfa.AddState();
  const auto state_1 = nfa.AddState();
  nfa.SetStart(state_0);
  nfa.AddArc(state_0, LogArc(1, 1, LogWeight(2.0), state_0));
  nfa.AddArc(state_0, LogArc(2, 2, LogWeight(0.5), state_1));
  nfa.SetFinal(state_1, LogWeight::One());
  ASSERT_NE(nfa.Properties(kCyclic, true), 0);
  ASSERT_NE(nfa.Properties(kCyclic, false), 0);
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest);
  ASSERT_EQ(shortest.Properties(kError, false), 0);
  ASSERT_NE(shortest.Start(), kNoStateId);
  const auto first_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, shortest.Start()).Value();
  EXPECT_EQ(first_arc.ilabel, 2);
}

TEST(AStarEdgeCaseTest, ReportsErrorOnNonCoaccessibleNoWeightBranch) {
  VectorFst<LogArc> nfa;
  const auto state_0 = nfa.AddState();
  const auto state_1 = nfa.AddState();
  const auto state_2 = nfa.AddState();
  nfa.SetStart(state_0);
  nfa.AddArc(state_0, LogArc(1, 1, LogWeight(0.5), state_1));
  nfa.AddArc(state_0, LogArc(2, 2, LogWeight::NoWeight(), state_2));
  nfa.SetFinal(state_1, LogWeight::One());
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(nfa, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
  std::vector<LogWeight> beta = {LogWeight::One()};
  EXPECT_FALSE(
      internal::ComputeBackwardDistance(nfa, state_0, kShortestDelta, &beta));
  EXPECT_TRUE(beta.empty());
}

TEST(AStarEdgeCaseTest, ReportsErrorOnNonMemberFinalWeight) {
  VectorFst<LogArc> start_bad;
  const auto start_state = start_bad.AddState();
  start_bad.SetStart(start_state);
  start_bad.SetFinal(start_state, LogWeight::NoWeight());
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(start_bad, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
  VectorFst<LogArc> child_bad;
  const auto state_0 = child_bad.AddState();
  const auto state_1 = child_bad.AddState();
  child_bad.SetStart(state_0);
  child_bad.AddArc(state_0, LogArc(1, 1, LogWeight(0.5), state_1));
  child_bad.SetFinal(state_1, LogWeight::NoWeight());
  AStarSingleShortestString(child_bad, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, ReportsLazyErrorsDuringStartAndDfs) {
  const LazyErrorFst on_start(LazyErrorFst::FailPoint::kOnStart,
                              std::make_shared<bool>(false));
  ASSERT_EQ(on_start.Properties(kError, false), 0);
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(on_start, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
  const LazyErrorFst on_arcs(LazyErrorFst::FailPoint::kOnArcs,
                             std::make_shared<bool>(false));
  ASSERT_EQ(on_arcs.Properties(kError, false), 0);
  AStarSingleShortestString(on_arcs, &shortest);
  EXPECT_NE(shortest.Properties(kError, false), 0);
}

TEST(AStarEdgeCaseTest, ExpandsDelayedDagStatesOnceUnderFirstCacheStore) {
  // Branching DAG wrapped in a delayed ArcMapFst with FirstCacheStore active
  // (gc=false, gc_limit=0). Pinning active ArcIterators on the DFS stack
  // promotes FirstCacheStore out of single-state eviction so every arc is
  // mapped once across both backward distance computation and determinization.
  constexpr int kBranches = 8;
  VectorFst<LogArc> dag;
  const auto start = dag.AddState();
  dag.SetStart(start);
  std::vector<LogArc::StateId> mid;
  for (int i = 0; i < kBranches; ++i) mid.push_back(dag.AddState());
  const auto sink = dag.AddState();
  dag.SetFinal(sink, LogWeight::One());
  for (int i = 0; i < kBranches; ++i) {
    dag.AddArc(start, LogArc(1, 1, LogWeight(0.5 + 0.1 * i), mid[i]));
    dag.AddArc(mid[i], LogArc(i + 2, i + 2, LogWeight(0.5), sink));
  }
  int arc_calls = 0;
  const ArcMapFstOptions opts(CacheOptions(/*gc=*/false, /*gc_limit=*/0));
  const ArcMapFst<LogArc, LogArc, CountingIdentityMapper> delayed_dag(
      dag, CountingIdentityMapper(&arc_calls), opts);
  VectorFst<LogArc> shortest;
  AStarSingleShortestString(delayed_dag, &shortest);
  ASSERT_EQ(shortest.Properties(kError, false), 0);
  ASSERT_NE(shortest.Start(), kNoStateId);
  const auto first_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, shortest.Start()).Value();
  EXPECT_EQ(first_arc.ilabel, 1);
  const auto second_arc =
      ArcIterator<VectorFst<LogArc>>(shortest, first_arc.nextstate).Value();
  EXPECT_EQ(second_arc.ilabel, 2);
  EXPECT_EQ(arc_calls, 2 * kBranches);
}

}  // namespace
}  // namespace fst
