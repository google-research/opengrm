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
#include <cstdint>
#include <deque>
#include <optional>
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

enum class AcyclicBetaStatus { kSuccess, kCyclic, kError };

template <class Arc>
struct AcyclicBetaFrame {
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;

  AcyclicBetaFrame(const Fst<Arc>& fst, StateId state_id,
                   const Weight& final_weight)
      : state(state_id),
        aiter(fst, state_id),
        sum(final_weight),
        pending_weight(Weight::Zero()) {}

  StateId state;
  ArcIterator<Fst<Arc>> aiter;
  Adder<Weight> sum;
  Weight pending_weight;
};

// Computes backward distances from `start` in a single iterative DFS postorder
// pass, avoiding Reverse(fst), AutoQueue, and a separate postorder traversal.
// Returns kCyclic if a cycle is encountered, or kError on non-member weights or
// FST errors.
template <class Arc>
AcyclicBetaStatus ComputeAcyclicBeta(const Fst<Arc>& fst,
                                     typename Arc::StateId start,
                                     std::vector<typename Arc::Weight>* beta) {
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;
  enum class StateColor : uint8_t {
    kUnvisited = 0,
    kVisiting = 1,
    kFinished = 2,
  };
  beta->clear();
  if (start < 0) return AcyclicBetaStatus::kSuccess;
  std::vector<StateColor> color;
  if (const auto known_states = fst.NumStatesIfKnown();
      known_states.has_value() && *known_states > 0) {
    const auto reserved = static_cast<size_t>(*known_states);
    color.reserve(reserved);
    beta->reserve(reserved);
  }
  const auto initial_size = static_cast<size_t>(start) + 1;
  color.assign(initial_size, StateColor::kUnvisited);
  beta->assign(initial_size, Weight::Zero());
  const auto start_final = fst.Final(start);
  if (!start_final.Member()) return AcyclicBetaStatus::kError;
  // Keeps active ArcIterators alive on the DFS stack (in a std::deque so
  // emplace_back never moves existing iterators) to pin parent states in any
  // delayed FST's cache while descending into children. Under OpenFst's
  // FirstCacheStore (active whenever gc_limit == 0, regardless of gc),
  // pinning a second concurrent state disables single-state eviction so each
  // lattice state is expanded once across this sweep and determinization.
  std::deque<AcyclicBetaFrame<Arc>> stack;
  color[start] = StateColor::kVisiting;
  stack.emplace_back(fst, start, start_final);
  while (!stack.empty()) {
    auto& frame = stack.back();
    bool pushed = false;
    while (!frame.aiter.Done()) {
      const auto& arc = frame.aiter.Value();
      const StateId next_state = arc.nextstate;
      const Weight arc_weight = arc.weight;
      frame.aiter.Next();
      if (!arc_weight.Member()) return AcyclicBetaStatus::kError;
      if (next_state < 0) continue;
      const auto index = static_cast<size_t>(next_state);
      if (index >= color.size()) {
        color.resize(index + 1, StateColor::kUnvisited);
        beta->resize(index + 1, Weight::Zero());
      }
      if (color[index] == StateColor::kVisiting) {
        return AcyclicBetaStatus::kCyclic;
      }
      if (color[index] == StateColor::kUnvisited) {
        const auto final_weight = fst.Final(next_state);
        if (!final_weight.Member()) return AcyclicBetaStatus::kError;
        color[index] = StateColor::kVisiting;
        frame.pending_weight = arc_weight;
        stack.emplace_back(fst, next_state, final_weight);
        pushed = true;
        break;
      }
      if (arc_weight != Weight::Zero() && (*beta)[index] != Weight::Zero()) {
        const auto contrib = Times(arc_weight, (*beta)[index]);
        if (!contrib.Member()) return AcyclicBetaStatus::kError;
        frame.sum.Add(contrib);
      }
    }
    if (!pushed) {
      const auto state_beta = frame.sum.Sum();
      if (!state_beta.Member()) return AcyclicBetaStatus::kError;
      const StateId finished_state = frame.state;
      (*beta)[finished_state] = state_beta;
      color[finished_state] = StateColor::kFinished;
      stack.pop_back();
      if (!stack.empty() && state_beta != Weight::Zero()) {
        auto& parent = stack.back();
        if (parent.pending_weight != Weight::Zero()) {
          const auto contrib = Times(parent.pending_weight, state_beta);
          if (!contrib.Member()) return AcyclicBetaStatus::kError;
          parent.sum.Add(contrib);
        }
      }
    }
  }
  return fst.Properties(kError, false) ? AcyclicBetaStatus::kError
                                       : AcyclicBetaStatus::kSuccess;
}

// Fallback for cyclic FSTs using OpenFst's general ShortestDistance. Returns
// false on error.
template <class Arc>
bool ComputeCyclicBeta(const Fst<Arc>& fst, float delta,
                       std::vector<typename Arc::Weight>* beta) {
  ShortestDistance(fst, beta, /*reverse=*/true, delta);
  return !(beta->size() == 1 && !(*beta)[0].Member()) &&
         !fst.Properties(kError, false);
}

// Computes backward distances from `start` into `beta`, using a linear-time
// single-pass DFS sweep on acyclic FSTs and falling back to ShortestDistance
// when a cycle is present. Returns false on error, leaving `beta` empty.
template <class Arc>
bool ComputeBackwardDistance(const Fst<Arc>& fst, typename Arc::StateId start,
                             float delta,
                             std::vector<typename Arc::Weight>* beta) {
  using Weight = typename Arc::Weight;
  beta->clear();
  if (fst.Properties(kError, false)) return false;
  if (start < 0) return true;
  if constexpr (!(Weight::Properties() & kLeftSemiring)) {
    LOG(ERROR) << "ComputeBackwardDistance: Weight needs to be left "
                  "distributive: "
               << Weight::Type();
    return false;
  } else {
    if (!fst.Properties(kCyclic, false)) {
      const auto status = ComputeAcyclicBeta(fst, start, beta);
      if (status == AcyclicBetaStatus::kSuccess) return true;
      if (status == AcyclicBetaStatus::kError ||
          fst.Properties(kError, false)) {
        beta->clear();
        return false;
      }
    }
    const bool succeeded = ComputeCyclicBeta(fst, delta, beta);
    if (!succeeded) beta->clear();
    return succeeded;
  }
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
  if (ifst.Properties(kError, false)) {
    internal::ResetEmptyOutput(ifst, ofst);
    ofst->SetProperties(kError, kError);
    return;
  }
  // Empty input FST (no start state); return an empty FST without kError.
  if (start < 0) {
    internal::ResetEmptyOutput(ifst, ofst);
    return;
  }
  std::vector<Weight> nfa_beta;
  if (!internal::ComputeBackwardDistance(ifst, start, delta, &nfa_beta)) {
    internal::ResetEmptyOutput(ifst, ofst);
    ofst->SetProperties(kError, kError);
    return;
  }
  // Start state is not coaccessible (empty language); return empty without
  // kError rather than running determinization/A* on an empty lattice.
  if (static_cast<size_t>(start) >= nfa_beta.size() ||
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
