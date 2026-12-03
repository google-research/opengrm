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

#ifndef OPENGRM_BAUMWELCH_A_STAR_H_
#define OPENGRM_BAUMWELCH_A_STAR_H_

#include <cstddef>
#include <vector>

#include "absl/log/log.h"
#include "openfst/lib/arc-map.h"
#include "openfst/lib/arcfilter.h"
#include "openfst/lib/determinize.h"
#include "openfst/lib/fst-decl.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/mutable-fst.h"
#include "openfst/lib/properties.h"
#include "openfst/lib/queue.h"
#include "openfst/lib/shortest-distance.h"
#include "openfst/lib/shortest-path.h"
#include "openfst/lib/vector-fst.h"
#include "openfst/lib/weight.h"
#include "opengrm/baumwelch/util.h"

namespace fst {

// A* estimate that converts weights from an input semiring to a path
// semiring (usually Tropical) on the fly. This replicates the logic of
// NaturalAStarEstimate, but incorporates on-the-fly weight conversion.
template <class StateId, class PathWeight, class Weight>
class ConvertingAStarEstimate {
 public:
  ConvertingAStarEstimate(const std::vector<Weight>& beta) : beta_(beta) {}

  PathWeight operator()(StateId s) const {
    if (s < 0 || static_cast<size_t>(s) >= beta_.size()) {
      return PathWeight::Zero();
    }
    return WeightConvert<Weight, PathWeight>()(beta_[s]);
  }

 private:
  const std::vector<Weight>& beta_;
};

namespace internal {

// Resets `ofst` to an empty FST with `ifst`'s symbol tables, safely handling
// in-place aliasing (`ofst == &ifst`).
template <class Arc>
void ResetEmptyOutput(const Fst<Arc>& ifst, MutableFst<Arc>* ofst) {
  if (ofst != &ifst) {
    ofst->SetInputSymbols(ifst.InputSymbols());
    ofst->SetOutputSymbols(ifst.OutputSymbols());
  }
  ofst->DeleteStates();
}

}  // namespace internal

// Computes the shortest string over a semiring without the path property:
//
// * Compute the NFA beta.
// * Lazily determinize and compute the DFA beta.
// * Lazily cast into the tropical semiring.
// * Compute the shortest path using the DFA beta as an A* heuristic.
// * Cast back into the input semiring.
//
// Due to limitations of determinization, this only works for acceptors.
template <class Arc>
void AStarSingleShortestString(const Fst<Arc>& ifst, MutableFst<Arc>* ofst,
                               float delta = kShortestDelta) {
  static_assert(!IsPath<typename Arc::Weight>::value,
                "This procedure is only valid for non-path semirings");
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;
  using PathWeight = TropicalWeightTpl<typename Weight::ValueType>;
  using PathArc = ArcTpl<PathWeight>;
  if (ifst.Properties(kError, false)) {
    internal::ResetEmptyOutput(ifst, ofst);
    ofst->SetProperties(kError, kError);
    return;
  }
  const auto start = ifst.Start();
  // Empty input FST (no start state); return an empty FST without kError.
  if (start == kNoStateId) {
    internal::ResetEmptyOutput(ifst, ofst);
    return;
  }
  std::vector<Weight> nfa_beta;
  ShortestDistance(ifst, &nfa_beta, /*reverse=*/true, delta);
  if (nfa_beta.size() == 1 && !nfa_beta[0].Member()) {
    internal::ResetEmptyOutput(ifst, ofst);
    ofst->SetProperties(kError, kError);
    return;
  }
  // Start state is not coaccessible (empty language); return empty without
  // kError rather than running determinization/A* on an empty lattice.
  if (start < 0 || static_cast<size_t>(start) >= nfa_beta.size() ||
      nfa_beta[start] == Weight::Zero()) {
    internal::ResetEmptyOutput(ifst, ofst);
    return;
  }
  std::vector<Weight> dfa_beta;
  const DeterminizeFstOptions<Arc> dopts(delta);
  const DeterminizeFst<Arc> dfa(ifst, &nfa_beta, &dfa_beta, dopts);
  VectorFst<PathArc> path_shortest;
  {
    using MyEstimate = ConvertingAStarEstimate<StateId, PathWeight, Weight>;
    using MyQueue = NaturalAStarQueue<StateId, PathWeight, MyEstimate>;
    using MyArcFilter = AnyArcFilter<PathArc>;
    using MyShortestPathOptions =
        ShortestPathOptions<PathArc, MyQueue, MyArcFilter>;
    using ToPathMapper = WeightConvertMapper<Arc, PathArc>;
    static constexpr ToPathMapper to_mapper;
    const ArcMapFst path_dfa(dfa, to_mapper);
    const MyEstimate estimate(dfa_beta);
    std::vector<PathWeight> dfa_alpha;
    MyQueue queue(dfa_alpha, estimate);
    static constexpr MyArcFilter arc_filter;
    const MyShortestPathOptions sopts(
        &queue, arc_filter,
        /*nshortest=*/1,         // 1-best.
        /*unique=*/false,        // Lattice is already deterministic.
        /*has_distance=*/false,  // Computed during search.
        /*delta=*/delta,
        /*first_path=*/true);  // Heuristic is admissible.
    ShortestPath(path_dfa, &path_shortest, &dfa_alpha, sopts);
    VLOG(1) << internal::ExploredStates(dfa_alpha) << " states explored";
  }
  using FromPathMapper = WeightConvertMapper<PathArc, Arc>;
  static constexpr FromPathMapper from_mapper;
  ArcMap(path_shortest, ofst, from_mapper);
}

}  // namespace fst

#endif  // OPENGRM_BAUMWELCH_A_STAR_H_
