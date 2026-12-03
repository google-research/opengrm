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

#ifndef OPENGRM_BAUMWELCH_TRAIN_H_
#define OPENGRM_BAUMWELCH_TRAIN_H_

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/log/log.h"
#include "openfst/extensions/far/far-reader.h"
#include "openfst/extensions/far/far-type.h"
#include "openfst/lib/arcfilter.h"
#include "openfst/lib/arcsort.h"
#include "openfst/lib/compose.h"
#include "openfst/lib/float-weight.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/mutable-fst.h"
#include "openfst/lib/properties.h"
#include "openfst/lib/queue.h"
#include "openfst/lib/shortest-distance.h"
#include "openfst/lib/shortest-path.h"
#include "openfst/lib/weight.h"
#include "opengrm/baumwelch/cascade.h"
#include "opengrm/baumwelch/expectation-table.h"
#include "opengrm/baumwelch/log-adder.h"

namespace fst {

// Some defaults.
constexpr float kAlpha = 1.;
constexpr int kMaxIters = 50;

// Helper for training options. If batch_size is 0, or larger than the data,
// full-batch training is performed.
struct TrainOptions {
  explicit TrainOptions(int max_iters = kMaxIters, float alpha = kAlpha,
                        int batch_size = 0, float delta = kDelta,
                        const CascadeOptions& copts = CascadeOptions())
      : max_iters(max_iters),
        alpha(alpha),
        batch_size(alpha == 0.0 ? 0 : batch_size),
        delta(delta),
        copts(copts) {}

  // Maximum number of iterations to perform.
  int max_iters;
  // Step size reduction power. When non-zero, step size is (k + 2)^{-alpha},
  // where k is the step.
  float alpha;
  // Maximum size of a batch.  If set to 0, full-batch training occurs.
  int batch_size;
  // Comparison/quantization delta used to determine convergence.
  float delta;
  // Options passed to the trainer.
  CascadeOptions copts;
};

namespace internal {

// Class storing forward and backward weights for non-idempotent semirings
// (e.g., LogWeight). Uses a linear-time iterative DFS topological sweep on
// acyclic lattices (populating Alpha for coaccessible states where Beta !=
// Zero()), falling back to general ShortestDistance when a cycle is detected.
template <class Arc>
class ForwardBackward {
 public:
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;

  explicit ForwardBackward(const ComposeFst<Arc>& ico) {
    if (ico.Properties(kError, false)) {
      error_ = true;
      return;
    }
    const auto start = ico.Start();
    if (start < 0) return;
    if (ComputeAcyclic(ico, start)) return;
    ShortestDistance(ico, &beta_, /*reverse=*/true);
    if (HasShortestDistanceError(beta_)) {
      error_ = true;
      // Clear beta_ (alpha_ is still empty) so Beta() returns Zero() on error.
      beta_.clear();
      return;
    }
    // Non-coaccessible lattice: no accepting path from start, so skip the
    // forward pass (not an error; Beta(start) is already Zero()).
    if (Beta(start) == Weight::Zero()) return;
    ShortestDistance(ico, &alpha_, /*reverse=*/false);
    if (HasShortestDistanceError(alpha_)) {
      error_ = true;
      // Clear both alpha_ and beta_ so a failed object never exposes partial
      // backward weights (e.g., if a non-coaccessible branch from start failed
      // forward ShortestDistance while beta_ succeeded).
      alpha_.clear();
      beta_.clear();
      return;
    }
  }

  const Weight& Alpha(StateId s) const {
    return ForwardBackward::WeightOrZero(s, alpha_);
  }

  const Weight& Beta(StateId s) const {
    return ForwardBackward::WeightOrZero(s, beta_);
  }

  bool Error() const { return error_; }

 private:
  static constexpr Weight kZero = Weight::Zero();

  // Computes beta_ and alpha_ directly on acyclic lattices via a single
  // iterative DFS topological sort, avoiding Reverse(ico) and two AutoQueue
  // traversals. Returns false if a cycle is detected.
  bool ComputeAcyclic(const ComposeFst<Arc>& ico, StateId start) {
    std::vector<uint8_t> color;  // 0 = unvisited, 1 = visiting, 2 = finished.
    std::vector<StateId> postorder;
    struct Frame {
      StateId state;
      size_t arc_idx;
    };
    std::vector<Frame> stack;
    auto ensure_color = [&color](StateId s) {
      const size_t idx = static_cast<size_t>(s);
      if (idx >= color.size()) color.resize(idx + 1, 0);
    };
    ensure_color(start);
    color[start] = 1;
    stack.push_back({start, 0});
    while (!stack.empty()) {
      auto& frame = stack.back();
      ArcIterator<ComposeFst<Arc>> aiter(ico, frame.state);
      aiter.Seek(frame.arc_idx);
      bool pushed = false;
      for (; !aiter.Done(); aiter.Next(), ++frame.arc_idx) {
        const StateId next = aiter.Value().nextstate;
        if (next < 0) continue;
        ensure_color(next);
        if (color[next] == 1) return false;  // Cycle detected.
        if (color[next] == 0) {
          ++frame.arc_idx;  // Resume at the following arc after `next`.
          color[next] = 1;
          stack.push_back({next, 0});
          pushed = true;
          break;
        }
      }
      if (!pushed) {
        color[frame.state] = 2;
        postorder.push_back(frame.state);
        stack.pop_back();
      }
    }
    if (ico.Properties(kError, false)) {
      error_ = true;
      return true;
    }

    // Backward pass in postorder (reverse topological order).
    beta_.assign(color.size(), Weight::Zero());
    for (const StateId state : postorder) {
      const Weight final_weight = ico.Final(state);
      if (!final_weight.Member()) {
        error_ = true;
        beta_.clear();
        return true;
      }
      Adder<Weight> sum(final_weight);
      for (ArcIterator<ComposeFst<Arc>> aiter(ico, state); !aiter.Done();
           aiter.Next()) {
        const auto& arc = aiter.Value();
        if (!arc.weight.Member()) {
          error_ = true;
          beta_.clear();
          return true;
        }
        if (arc.nextstate < 0 || arc.weight == Weight::Zero()) continue;
        const Weight& next_beta = beta_[arc.nextstate];
        if (next_beta == Weight::Zero()) continue;
        const Weight contrib = Times(arc.weight, next_beta);
        if (!contrib.Member()) {
          error_ = true;
          beta_.clear();
          return true;
        }
        sum.Add(contrib);
      }
      beta_[state] = sum.Sum();
      if (!beta_[state].Member()) {
        error_ = true;
        beta_.clear();
        return true;
      }
    }
    if (ico.Properties(kError, false)) {
      error_ = true;
      beta_.clear();
      return true;
    }

    if (beta_[start] == Weight::Zero()) return true;  // Not coaccessible.

    // Forward pass in reverse postorder (topological order), skipping
    // non-coaccessible states whose beta_ is Zero().
    alpha_.assign(color.size(), Weight::Zero());
    std::vector<Adder<Weight>> alpha_adders(color.size());
    alpha_adders[start].Add(Weight::One());
    for (auto it = postorder.rbegin(); it != postorder.rend(); ++it) {
      const StateId state = *it;
      if (beta_[state] == Weight::Zero()) continue;
      const Weight alpha_s = alpha_adders[state].Sum();
      if (!alpha_s.Member()) {
        error_ = true;
        alpha_.clear();
        beta_.clear();
        return true;
      }
      alpha_[state] = alpha_s;
      if (alpha_s == Weight::Zero()) continue;
      for (ArcIterator<ComposeFst<Arc>> aiter(ico, state); !aiter.Done();
           aiter.Next()) {
        const auto& arc = aiter.Value();
        if (arc.nextstate < 0 || arc.weight == Weight::Zero() ||
            beta_[arc.nextstate] == Weight::Zero()) {
          continue;
        }
        const Weight contrib = Times(alpha_s, arc.weight);
        if (!contrib.Member()) {
          error_ = true;
          alpha_.clear();
          beta_.clear();
          return true;
        }
        alpha_adders[arc.nextstate].Add(contrib);
      }
    }
    return true;
  }

  // ShortestDistance signals failure with a single non-member weight.
  static bool HasShortestDistanceError(const std::vector<Weight>& weights) {
    return weights.size() == 1 && !weights[0].Member();
  }

  static const Weight& WeightOrZero(StateId s,
                                    const std::vector<Weight>& weights) {
    return (s >= 0 && static_cast<size_t>(s) < weights.size()) ? weights[s]
                                                               : kZero;
  }

  std::vector<Weight> alpha_;
  std::vector<Weight> beta_;
  bool error_ = false;
};

// Accumulates negative log-likelihoods across independent examples (probability
// product / semiring Times) using OpenFST's Kahan-compensated
// Adder<Real64Weight>, skipping unaligned (Weight::Zero() or non-member)
// examples.
template <class Weight>
class NllAccumulator {
 public:
  void Add(const Weight& weight) {
    if (weight != Weight::Zero() && weight.Member()) {
      sum_.Add(Real64Weight(static_cast<double>(weight.Value())));
      ++count_;
    }
  }

  void Add(const NllAccumulator& other) {
    if (other.count_ == 0) return;
    sum_.Add(other.sum_.Sum());
    count_ += other.count_;
  }

  size_t count() const { return count_; }

  double value_or_inf() const {
    return count_ > 0 ? sum_.Sum().Value()
                      : std::numeric_limits<double>::infinity();
  }

  double average() const { return sum_.Sum().Value() / count_; }

  Weight ToWeight() const {
    return count_ > 0 ? Weight(sum_.Sum().Value()) : Weight::Zero();
  }

 private:
  Adder<Real64Weight> sum_;
  size_t count_ = 0;
};

// Object which holds all necessary information for stepwise or minibatch
// training. It stores the (initial) learning rate and the step counter. For
// more information, see the "sEM" pseudocode (p. 613) in:
//
// Liang, P., and Klein, D. 2009. Online EM for unsupervised models. In
// Proceedings of Human Language Technologies: The 2009 Annual Conference of
// the North American Chapter of the Association for Computational Linguistics,
// pages 611-619.
template <class Arc, class ExpectationTable>
class Trainer {
 public:
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;
  using Sum = LogAdder<Weight>;

  explicit Trainer(float alpha = kAlpha, int batch_size = 0,
                   float delta = kDelta,
                   const CascadeOptions& opts = CascadeOptions())
      : alpha_(alpha),
        batch_size_(alpha == 0.0f ? 0 : batch_size),
        delta_(delta),
        opts_(opts),
        step_(0) {}

  virtual ~Trainer() = default;

  // Performs a batch of training returning the accumulated negative
  // log-likelihood over aligned examples. Semiring Zero is returned if no
  // examples align or on FAR read error (in which case kError is set on model).
  Weight Batch(FarReader<Arc>& input, FarReader<Arc>& output,
               MutableFst<Arc>* model) {
    const auto likelihood = BatchWithStats(input, output, model);
    if (!likelihood) {
      model->SetProperties(kError, kError);
      return Weight::Zero();
    }
    return likelihood->ToWeight();
  }

  // Repeatedly do the stepwise computation.
  Weight Train(FarReader<Arc>& input, FarReader<Arc>& output,
               MutableFst<Arc>* model) {
    const auto likelihood = TrainWithStats(input, output, model);
    if (!likelihood) {
      model->SetProperties(kError, kError);
      return Weight::Zero();
    }
    return likelihood->ToWeight();
  }

  std::optional<NllAccumulator<Weight>> BatchWithStats(FarReader<Arc>& input,
                                                       FarReader<Arc>& output,
                                                       MutableFst<Arc>* model) {
    if (input.Error() || output.Error()) return std::nullopt;
    ExpectationTable table(*model);
    NllAccumulator<Weight> likelihood;  // Batch negative log-likelihood.
    int batch_idx = 0;                  // Tracks actual batch size.
    for (; !input.Done() && !output.Done() &&
           (batch_size_ <= 0 || batch_idx < batch_size_);
         ++batch_idx) {
      const Fst<Arc>* input_fst = input.GetFst();
      const Fst<Arc>* output_fst = output.GetFst();
      if (input.Error() || output.Error()) return std::nullopt;
      if (!input_fst || !output_fst) {
        LOG(ERROR) << "Train: Input or output FAR reader returned null FST";
        return std::nullopt;
      }
      likelihood.Add(Forward(*input_fst, *output_fst, *model, &table));
      if (input.Type() != FarType::FST) input.Next();
      output.Next();
      if (input.Error() || output.Error()) return std::nullopt;
    }
    if (likelihood.count() > 0) {
      Backward(table, model);
      ++step_;
      LOG(INFO) << "Step " << step_ << " (batch size " << batch_idx
                << ", aligned " << likelihood.count()
                << ") average likelihood: " << likelihood.average();
    } else {
      LOG(INFO) << "Step " << step_ << " (batch size " << batch_idx
                << ") no aligned examples";
    }
    return likelihood;
  }

  std::optional<NllAccumulator<Weight>> TrainWithStats(FarReader<Arc>& input,
                                                       FarReader<Arc>& output,
                                                       MutableFst<Arc>* model) {
    if (input.Error() || output.Error()) return std::nullopt;
    NllAccumulator<Weight> likelihood;  // Iteration negative log-likelihood.
    while (!input.Done() && !output.Done()) {
      const auto batch_nll = BatchWithStats(input, output, model);
      if (!batch_nll) return std::nullopt;
      likelihood.Add(*batch_nll);
    }
    if (input.Type() != FarType::FST && (!input.Done() || !output.Done())) {
      LOG(WARNING) << "Train: Input and output FARs have different lengths";
    }
    Normalize(model);
    return likelihood;
  }

  // Normalizes the model.
  static void Normalize(MutableFst<Arc>* model) {
    ExpectationTable table(*model);
    CollectModelWeights(*model, &table);
    ApplyTable(table, model);
  }

 protected:
  void Backward(const ExpectationTable& table, MutableFst<Arc>* model) {
    const double nu_k = (alpha_ <= 0.0f || !std::isfinite(alpha_))
                            ? 1.0
                            : std::pow(step_ + 2, -alpha_);
    if (nu_k >= 1.0) {
      ApplyTable(table, model);
      return;
    }
    if (!running_table_.has_value() ||
        running_table_->NumStates() !=
            static_cast<size_t>(CountStates(*model))) {
      SeedRunningTable(*model);
    }
    running_table_->Interpolate(table, nu_k);
    ApplyTable(*running_table_, model);
  }

  const CascadeOptions& opts() const { return opts_; }

  float delta() const { return delta_; }

 private:
  static void CollectModelWeights(const Fst<Arc>& model,
                                  ExpectationTable* table) {
    for (StateIterator<Fst<Arc>> siter(model); !siter.Done(); siter.Next()) {
      const auto state = siter.Value();
      for (ArcIterator<Fst<Arc>> aiter(model, state); !aiter.Done();
           aiter.Next()) {
        const auto& arc = aiter.Value();
        table->Forward(state, arc.ilabel, arc.olabel, arc.weight,
                       arc.nextstate);
      }
      const auto weight = model.Final(state);
      if (weight == Weight::Zero()) continue;
      table->Forward(state, weight);
    }
  }

  static void ApplyTable(const ExpectationTable& table,
                         MutableFst<Arc>* model) {
    const auto props = model->Properties(kWeightUpdateProperties, false);
    for (StateIterator<MutableFst<Arc>> siter(*model); !siter.Done();
         siter.Next()) {
      const auto state = siter.Value();
      const ParallelArcMap parallel = BuildParallelArcMap(*model, state);
      for (MutableArcIterator<MutableFst<Arc>> aiter(model, state);
           !aiter.Done(); aiter.Next()) {
        auto arc = aiter.Value();
        arc.weight =
            SplitParallelWeight(table.Backward(state, arc), arc, parallel);
        aiter.SetValue(arc);
      }
      const auto final_weight = table.Backward(state);
      if (model->Final(state) != Weight::Zero() ||
          final_weight != Weight::Zero()) {
        model->SetFinal(state, final_weight);
      }
    }
    model->SetProperties(props, kWeightUpdateProperties);
  }

  // Seeds running sufficient statistics from `model`'s normalized weights so
  // each conditioning group starts with unit total mass. Unobserved groups
  // then scale uniformly by (1 - nu_k) across minibatches, staying normalized
  // and unchanged until observed.
  void SeedRunningTable(const Fst<Arc>& model) {
    ExpectationTable raw(model);
    CollectModelWeights(model, &raw);
    running_table_.emplace(model);
    for (StateIterator<Fst<Arc>> siter(model); !siter.Done(); siter.Next()) {
      const auto state = siter.Value();
      const ParallelArcMap parallel = BuildParallelArcMap(model, state);
      for (ArcIterator<Fst<Arc>> aiter(model, state); !aiter.Done();
           aiter.Next()) {
        const auto& arc = aiter.Value();
        const Weight normalized =
            SplitParallelWeight(raw.Backward(state, arc), arc, parallel);
        if (normalized != Weight::Zero()) {
          running_table_->Forward(state, arc.ilabel, arc.olabel, normalized,
                                  arc.nextstate);
        }
      }
      const Weight final_weight = raw.Backward(state);
      if (final_weight != Weight::Zero()) {
        running_table_->Forward(state, final_weight);
      }
    }
  }
  struct ParallelArcInfo {
    int count = 0;
    Sum weight_sum;
  };
  using ParallelArcMap =
      absl::flat_hash_map<UnweightedArc<Arc>, ParallelArcInfo,
                          UnweightedArcHash<UnweightedArc<Arc>>>;

  // Records multiplicity and combined weight for arcs leaving `state` so
  // parallel arcs with identical (ilabel, olabel, nextstate) share their
  // ExpectationTable mass proportionally to their current weights rather than
  // duplicating the combined probability onto each copy.
  static ParallelArcMap BuildParallelArcMap(const Fst<Arc>& model,
                                            StateId state) {
    ParallelArcMap parallel;
    if (model.NumArcs(state) <= 1) return parallel;
    for (ArcIterator<Fst<Arc>> aiter(model, state); !aiter.Done();
         aiter.Next()) {
      const auto& arc = aiter.Value();
      auto& info = parallel[UnweightedArc<Arc>(arc)];
      ++info.count;
      info.weight_sum.Add(arc.weight);
    }
    return parallel;
  }

  static Weight SplitParallelWeight(const Weight& combined_weight,
                                    const Arc& arc,
                                    const ParallelArcMap& parallel) {
    if (combined_weight == Weight::Zero() || parallel.empty()) {
      return combined_weight;
    }
    const auto it = parallel.find(UnweightedArc<Arc>(arc));
    if (it == parallel.end() || it->second.count <= 1) return combined_weight;
    const Weight total = it->second.weight_sum.Sum();
    if (total == Weight::Zero()) return Weight::Zero();
    const Weight share = Divide(arc.weight, total);
    return share.Member() ? Times(combined_weight, share) : Weight::Zero();
  }

  virtual Weight Forward(const Fst<Arc>& input, const Fst<Arc>& output,
                         const Fst<Arc>& model, ExpectationTable* table) = 0;

  // Topology and arc-order properties preserved by weight-only arc updates
  // (excluding properties that depend on final-state membership or weights).
  static constexpr uint64_t kWeightUpdateProperties =
      kIDeterministic | kNonIDeterministic | kODeterministic |
      kNonODeterministic | kILabelSorted | kNotILabelSorted | kOLabelSorted |
      kNotOLabelSorted | kCyclic | kAcyclic | kInitialCyclic | kInitialAcyclic |
      kTopSorted | kNotTopSorted | kAccessible | kNotAccessible;

  const float alpha_;
  const int batch_size_;
  const float delta_;
  const CascadeOptions opts_;
  uint64_t step_;
  std::optional<ExpectationTable> running_table_;
};

template <class Arc, class ExpectationTable>
class BaumWelchTrainer : public Trainer<Arc, ExpectationTable> {
 public:
  using Base = Trainer<Arc, ExpectationTable>;
  using Weight = typename Arc::Weight;

  using Base::Base;

 private:
  Weight Forward(const Fst<Arc>& input, const Fst<Arc>& output,
                 const Fst<Arc>& model, ExpectationTable* table) override {
    const ChannelStateCascade<Arc> cascade(input, output, model, this->opts());
    const auto& ico = cascade.GetFst();
    const auto start = ico.Start();
    if (start == kNoStateId) {
      VLOG(1) << "Empty lattice";
      return Weight::Zero();
    }
    const ForwardBackward<Arc> fb(ico);
    if (fb.Error()) {
      VLOG(1) << "ShortestDistance failed on lattice";
      return Weight::Zero();
    }
    const auto& likelihood = fb.Beta(start);
    if (likelihood == Weight::Zero()) {
      VLOG(1) << "Start state not coaccessible";
      return Weight::Zero();
    }
    for (StateIterator<ComposeFst<Arc>> siter(ico); !siter.Done();
         siter.Next()) {
      const auto state = siter.Value();
      if (fb.Beta(state) == Weight::Zero()) continue;  // Not coaccessible.
      const auto& alpha = fb.Alpha(state);
      if (alpha == Weight::Zero()) continue;  // Not accessible.
      const auto ch_state = cascade.ChannelState(state);
      for (ArcIterator<ComposeFst<Arc>> aiter(ico, state); !aiter.Done();
           aiter.Next()) {
        const auto& arc = aiter.Value();
        if (!cascade.IsChannelArc(state, arc.nextstate, arc.ilabel,
                                  arc.olabel)) {
          continue;
        }
        const auto& beta = fb.Beta(arc.nextstate);
        if (beta == Weight::Zero()) continue;
        table->Forward(
            ch_state, arc.ilabel, arc.olabel,
            Divide(Times(Times(alpha, arc.weight), beta), likelihood),
            cascade.ChannelState(arc.nextstate));
      }
      const auto weight = ico.Final(state);
      if (weight == Weight::Zero()) continue;
      table->Forward(ch_state, Divide(Times(alpha, weight), likelihood));
    }
    return likelihood;
  }
};

// Object which performs Viterbi EM training for idempotent semirings
// (e.g., TropicalWeight) based on the single most-likely alignment path.
// If a state is not visited during shortest-path search, its expectation
// is taken to be semiring zero.
template <class Arc, class ExpectationTable>
class ViterbiTrainer : public Trainer<Arc, ExpectationTable> {
 public:
  using Base = Trainer<Arc, ExpectationTable>;
  using StateId = typename Arc::StateId;
  using Weight = typename Arc::Weight;

  using Base::Base;

 private:
  Weight Forward(const Fst<Arc>& input, const Fst<Arc>& output,
                 const Fst<Arc>& model, ExpectationTable* table) override {
    const ChannelStateCascade<Arc> cascade(input, output, model, this->opts());
    const auto& ico = cascade.GetFst();
    if (ico.Properties(kError, false)) {
      VLOG(1) << "Error on composed lattice";
      return Weight::Zero();
    }
    const auto start = ico.Start();
    if (start == kNoStateId) {
      VLOG(1) << "Empty lattice";
      return Weight::Zero();
    }
    std::vector<std::pair<StateId, size_t>> parent;
    StateId best_final_state;
    std::vector<Weight> distance;
    AnyArcFilter<Arc> arc_filter;
    AutoQueue<StateId> state_queue(ico, &distance, arc_filter);
    const ShortestPathOptions<Arc, AutoQueue<StateId>, AnyArcFilter<Arc>> sopts(
        &state_queue, arc_filter, /*nshortest=*/1, /*unique=*/false,
        /*has_distance=*/false, this->delta(), /*first_path=*/false);
    if (SingleShortestPath(ico, &distance, sopts, &best_final_state, &parent)) {
      if (best_final_state == kNoStateId) return Weight::Zero();
      const auto likelihood =
          Times(distance[best_final_state], ico.Final(best_final_state));
      for (StateId state = best_final_state, d = kNoStateId;
           state != kNoStateId; d = state, state = parent[state].first) {
        if (d != kNoStateId) {
          ArcIterator<ComposeFst<Arc>> aiter(ico, state);
          aiter.Seek(parent[d].second);
          const auto& arc = aiter.Value();
          if (cascade.IsChannelArc(state, arc.nextstate, arc.ilabel,
                                   arc.olabel)) {
            const auto ch_state = cascade.ChannelState(state);
            const auto next_ch_state = cascade.ChannelState(arc.nextstate);
            table->Forward(ch_state, arc.ilabel, arc.olabel, Weight::One(),
                           next_ch_state);
          }
        }
      }
      const auto ch_state = cascade.ChannelState(best_final_state);
      table->Forward(ch_state, Weight::One());
      return likelihood;
    } else {
      return Weight::Zero();
    }
  }
};

// Full training setup, templated on expectation table.
template <class Arc, class ExpectationTable, class Trainer>
typename Arc::Weight TrainWithTrainer(FarReader<Arc>& input,
                                      FarReader<Arc>& output,
                                      MutableFst<Arc>* model,
                                      const TrainOptions& opts) {
  using Weight = typename Arc::Weight;
  if (model->Properties(kError, false)) {
    LOG(ERROR) << "Train: Model has error property set";
    return Weight::Zero();
  }
  if (opts.max_iters < 0) {
    LOG(ERROR) << "Train: max_iters must be non-negative: " << opts.max_iters;
    model->SetProperties(kError, kError);
    return Weight::Zero();
  }
  if (!std::isfinite(opts.alpha) || opts.alpha < 0.0f) {
    LOG(ERROR) << "Train: alpha must be finite and non-negative: "
               << opts.alpha;
    model->SetProperties(kError, kError);
    return Weight::Zero();
  }
  if (!std::isfinite(opts.delta) || opts.delta < 0.0f) {
    LOG(ERROR) << "Train: delta must be finite and non-negative: "
               << opts.delta;
    model->SetProperties(kError, kError);
    return Weight::Zero();
  }
  if (input.Error() || output.Error()) {
    LOG(ERROR) << "Train: Input or output FAR reader is in error state";
    model->SetProperties(kError, kError);
    return Weight::Zero();
  }
  const bool single_input_fst = input.Type() == FarType::FST;
  if (single_input_fst && input.Done()) {
    input.Reset();
    if (input.Error()) {
      LOG(ERROR) << "Train: Failed to reset input FAR reader";
      model->SetProperties(kError, kError);
      return Weight::Zero();
    }
  }
  double last_nll = std::numeric_limits<double>::infinity();
  auto last_likelihood = Weight::Zero();
  if (!model->Properties(kOLabelSorted, false)) {
    ArcSort(model, OLabelCompare<Arc>());
  }
  Trainer trainer(opts.alpha, opts.batch_size, opts.delta, opts.copts);
  trainer.Normalize(model);
  if (single_input_fst && input.Done()) return Weight::Zero();
  for (int iteration = 0; iteration < opts.max_iters; ++iteration) {
    if (!single_input_fst) input.Reset();
    output.Reset();
    if (input.Error() || output.Error()) {
      LOG(ERROR) << "Train: Failed to reset input or output FAR reader";
      model->SetProperties(kError, kError);
      return last_likelihood;
    }
    const auto total_nll = trainer.TrainWithStats(input, output, model);
    if (!total_nll) {
      if (input.Error() || output.Error()) {
        LOG(ERROR) << "Train: Error reading input or output FAR";
      }
      model->SetProperties(kError, kError);
      return last_likelihood;
    }
    const double curr_nll = total_nll->value_or_inf();
    const auto total_likelihood = total_nll->ToWeight();
    LOG(INFO) << "Iteration " << iteration + 1
              << " total likelihood: " << total_likelihood;
    if (last_nll <= curr_nll + opts.delta &&
        curr_nll <= last_nll + opts.delta) {
      return total_likelihood;
    }
    last_nll = curr_nll;
    last_likelihood = total_likelihood;
  }
  return last_likelihood;
}

template <class Arc, class ExpectationTable>
typename Arc::Weight Train(FarReader<Arc>& input, FarReader<Arc>& output,
                           MutableFst<Arc>* model,
                           const TrainOptions& opts = TrainOptions()) {
  using Weight = typename Arc::Weight;
  if constexpr (IsIdempotent<Weight>::value) {
    return TrainWithTrainer<Arc, ExpectationTable,
                            ViterbiTrainer<Arc, ExpectationTable>>(
        input, output, model, opts);
  } else {
    return TrainWithTrainer<Arc, ExpectationTable,
                            BaumWelchTrainer<Arc, ExpectationTable>>(
        input, output, model, opts);
  }
}

}  // namespace internal

// Full training setup.
//
// This library implements stepwise expectation-maximization (EM) training for a
// WFST model given pairs of input and output FSTs. This is suitable for
// learning parameters for sequence-to-sequence tasks like G2P, transliteration,
// or pronunciation modeling, where training data consists of pairs of sequences
// that can be modeled as FSTs. If used with LogWeight, it maximizes the
// likelihood of observing the output FST given the input FST, marginalized over
// all alignments through the model:
//
// P(Output|Input) = P(Input o Model o Output).
//
// If used with TropicalWeight, it performs Viterbi EM training based on the
// most-likely alignment. Despite the name, this library does not perform
// classical Baum-Welch training for hidden Markov models (HMMs) from
// observation sequences alone; it requires input/output pairs.
template <class Arc>
typename Arc::Weight Train(FarReader<Arc>& input, FarReader<Arc>& output,
                           MutableFst<Arc>* model, bool normalize_ilabel = true,
                           const TrainOptions& opts = TrainOptions()) {
  if (normalize_ilabel) {
    return internal::Train<Arc, StateILabelExpectationTable<Arc>>(input, output,
                                                                  model, opts);
  } else {
    return internal::Train<Arc, StateExpectationTable<Arc>>(input, output,
                                                            model, opts);
  }
}

}  // namespace fst

#endif  // OPENGRM_BAUMWELCH_TRAIN_H_
