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

// This header defines functions for various types of decoding.
//
// We use whatever compaction is appropriate for the output FARs.

#ifndef OPENGRM_BAUMWELCH_DECODE_H_
#define OPENGRM_BAUMWELCH_DECODE_H_

#include <numeric>
#include <vector>

#include "absl/log/log.h"
#include "absl/strings/str_cat.h"
#include "openfst/extensions/far/far-reader.h"
#include "openfst/extensions/far/far-type.h"
#include "openfst/extensions/far/far-writer.h"
#include "openfst/lib/arc-map.h"
#include "openfst/lib/compact-fst.h"
#include "openfst/lib/connect.h"
#include "openfst/lib/const-fst.h"
#include "openfst/lib/encode.h"
#include "openfst/lib/fst-decl.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/mutable-fst.h"
#include "openfst/lib/project.h"
#include "openfst/lib/properties.h"
#include "openfst/lib/rmepsilon.h"
#include "openfst/lib/shortest-path.h"
#include "openfst/lib/statesort.h"
#include "openfst/lib/vector-fst.h"
#include "openfst/lib/weight.h"
#include "opengrm/baumwelch/a-star.h"
#include "opengrm/baumwelch/cascade.h"

namespace fst {
namespace internal {

// Helper function that reverses the state numbering of the output of single
// ShortestPath. This is necessary because the single shortest path produces
// an automaton with descendingly ordered state numbering, and this in turn
// is not compatible with the definition of the kString property assumed by
// string compactor.
template <class Arc>
void ReverseStateNumbering(MutableFst<Arc>* fst) {
  using StateId = typename Arc::StateId;
  // TODO: use std::ranges::iota_view once C++20 is more widely available.
  std::vector<StateId> order(fst->NumStates());
  std::iota(order.rbegin(), order.rend(), 0);
  StateSort(fst, order);
}

// Helper function that decides whether to use Viterbi or A* decoding for an
// epsilon-free acceptor, then reverses the state numbering.
template <class Arc>
void ShortestPathOrString(const Fst<Arc>& ifst, MutableFst<Arc>* ofst) {
  if constexpr (IsPath<typename Arc::Weight>::value) {
    ShortestPath(ifst, ofst);
  } else {
    AStarSingleShortestString(ifst, ofst);
  }
  if (ofst->Properties(kError, false)) return;
  ReverseStateNumbering(ofst);
}

// Helper function that extracts the best pair alignment from a transducer
// cascade, then reverses the state numbering. In non-path semirings, removes
// 0:0 epsilons and encodes (ilabel, olabel) pairs into acceptor labels using a
// temporary EncodeMapper so A* finds the highest-marginal-probability alignment
// sequence across all paths sharing the same pair sequence.
template <class Arc>
void ShortestPairAlignment(const Fst<Arc>& ifst, MutableFst<Arc>* ofst) {
  if constexpr (IsPath<typename Arc::Weight>::value) {
    ShortestPath(ifst, ofst);
    if (ofst->Properties(kError, false)) return;
    ReverseStateNumbering(ofst);
  } else {
    VectorFst<Arc> lattice(ifst);
    if (lattice.Properties(kError, false)) {
      ofst->DeleteStates();
      ofst->SetProperties(kError, kError);
      return;
    }
    Connect(&lattice);
    if (lattice.Properties(kError, false)) {
      ofst->DeleteStates();
      ofst->SetProperties(kError, kError);
      return;
    }
    if (lattice.Start() == kNoStateId) {
      ofst->DeleteStates();
      return;
    }
    RmEpsilon(&lattice);
    if (lattice.Properties(kError, false)) {
      ofst->DeleteStates();
      ofst->SetProperties(kError, kError);
      return;
    }
    // Encode (ilabel, olabel) pairs into non-zero acceptor symbols after
    // removing 0:0 epsilons, so paths differing only by 0:0 transitions are
    // marginalized together rather than assigned distinct encoded symbols.
    EncodeMapper<Arc> pair_encoder(kEncodeLabels, ENCODE);
    Encode(&lattice, &pair_encoder);
    AStarSingleShortestString(lattice, ofst);
    if (ofst->Properties(kError, false)) return;
    ReverseStateNumbering(ofst);
    fst::Decode(ofst, pair_encoder);
  }
}

// Decipherment decoding.
template <class Arc>
void Decode(const Fst<Arc>& plaintext_model, FarReader<Arc>& ciphertext,
            const Fst<Arc>& channel_model, FarWriter<Arc>& hypotext) {
  if (plaintext_model.Properties(kError, false)) {
    LOG(ERROR) << "Decode: Plaintext model has error property set";
    return;
  }
  for (; !ciphertext.Done() && !ciphertext.Error() && !hypotext.Error();
       ciphertext.Next()) {
    const auto* cipher_fst = ciphertext.GetFst();
    if (!cipher_fst || ciphertext.Error()) break;
    if (cipher_fst->Properties(kError, false)) {
      LOG(ERROR) << "Decode: Skipping errored ciphertext FST for key "
                 << ciphertext.GetKey();
      continue;
    }
    const SimpleCascade<Arc> cascade(plaintext_model, *cipher_fst,
                                     channel_model);
    VectorFst<Arc> ofst;
    {
      VectorFst<Arc> tfst;
      Project(cascade.GetFst(), &tfst, ProjectType::INPUT);
      if (tfst.Properties(kError, false)) {
        LOG(ERROR) << "Decode: Error projecting cascade for key "
                   << ciphertext.GetKey();
        continue;
      }
      Connect(&tfst);
      if (tfst.Properties(kError, false)) {
        LOG(ERROR) << "Decode: Error connecting cascade for key "
                   << ciphertext.GetKey();
        continue;
      }
      if (tfst.Start() != kNoStateId) {
        RmEpsilon(&tfst);
        if (tfst.Properties(kError, false)) {
          LOG(ERROR) << "Decode: Error removing epsilons for key "
                     << ciphertext.GetKey();
          continue;
        }
        ShortestPathOrString(tfst, &ofst);
      }
    }
    if (ofst.Properties(kError, false)) {
      LOG(ERROR) << "Decode: Error decoding key " << ciphertext.GetKey();
      continue;
    }
    hypotext.Add(ciphertext.GetKey(), CompactWeightedStringFst<Arc>(ofst));
  }
}

// Pair decoding; if an EncodeMapper is provided, weight removal, label
// encoding, and compaction is applied to prepare the data for pair n-gram
// model fitting.
template <class Arc>
void Decode(FarReader<Arc>& input, FarReader<Arc>& output,
            const Fst<Arc>& model, FarWriter<Arc>& hypotext,
            EncodeMapper<Arc>* encoder = nullptr) {
  for (; !input.Done() && !output.Done() && !input.Error() &&
         !output.Error() && !hypotext.Error();
       input.Next(), output.Next()) {
    const auto* input_fst = input.GetFst();
    const auto* output_fst = output.GetFst();
    if (!input_fst || !output_fst || input.Error() || output.Error()) break;
    const SimpleCascade<Arc> cascade(*input_fst, *output_fst, model);
    VectorFst<Arc> tfst;
    ShortestPairAlignment(cascade.GetFst(), &tfst);
    if (tfst.Properties(kError, false)) {
      LOG(ERROR) << "Decode: Error decoding pair " << input.GetKey() << "_"
                 << output.GetKey();
      continue;
    }
    if (encoder) {
      static constexpr RmWeightMapper<Arc> rmweight;
      ArcMap(&tfst, rmweight);
      RmEpsilon(&tfst);
      Encode(&tfst, encoder);
      if (tfst.Properties(kError, false)) {
        LOG(ERROR) << "Decode: Error encoding pair " << input.GetKey() << "_"
                   << output.GetKey();
        continue;
      }
      hypotext.Add(absl::StrCat(input.GetKey(), "_", output.GetKey()),
                   CompactStringFst<Arc>(tfst));
    } else {
      hypotext.Add(absl::StrCat(input.GetKey(), "_", output.GetKey()),
                   ConstFst<Arc>(tfst));
    }
  }
  if (!hypotext.Error() && !input.Error() && !output.Error() &&
      (!input.Done() || !output.Done())) {
    LOG(WARNING) << "Decode: Input and output FARs have different lengths";
  }
}

}  // namespace internal

// Selects the right function.
template <class Arc>
void Decode(FarReader<Arc>& input, FarReader<Arc>& output,
            const Fst<Arc>& model, FarWriter<Arc>& hypotext,
            EncodeMapper<Arc>* encoder = nullptr) {
  if (model.Properties(kError, false)) {
    LOG(ERROR) << "Decode: Model has error property set";
    return;
  }
  if (input.Type() == FarType::FST) {
    if (input.Done() || input.Error()) return;
    const auto* plaintext_model = input.GetFst();
    if (!plaintext_model || input.Error()) return;
    internal::Decode(*plaintext_model, output, model, hypotext);
  } else {
    internal::Decode(input, output, model, hypotext, encoder);
  }
}

}  // namespace fst

#endif  // OPENGRM_BAUMWELCH_DECODE_H_
