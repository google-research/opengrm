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

// Compilation and smoke test for the SFst umbrella header sfstlib.h.

#include "opengrm/sfst/sfstlib.h"

#include <sstream>

#include "gtest/gtest.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/float-weight.h"
#include "openfst/lib/vector-fst.h"

namespace sfst {
namespace {

TEST(SFstLibTest, IncludesCoreAndNGramHeaders) {
  // Builds a minimal two-symbol string FST for counting, smoothing, shrinking,
  // merging, and inspection.
  fst::VectorFst<fst::StdArc> input;
  const auto s0 = input.AddState();
  const auto s1 = input.AddState();
  const auto s2 = input.AddState();
  input.SetStart(s0);
  input.AddArc(s0, fst::StdArc(1, 1, fst::StdArc::Weight::One(), s1));
  input.AddArc(s1, fst::StdArc(2, 2, fst::StdArc::Weight::One(), s2));
  input.SetFinal(s2, fst::StdArc::Weight::One());
  // Verifies ngram-context.h.
  NGramContext context;
  EXPECT_TRUE(context.NullContext());
  // Verifies ngram-count.h.
  constexpr fst::StdArc::Label kPhiLabel = 0;
  NGramCounter<fst::Log64Weight> counter(/*order=*/2);
  EXPECT_TRUE(counter.Count(input));
  fst::VectorFst<fst::StdArc> model;
  counter.GetFst(&model, kPhiLabel);
  EXPECT_TRUE(IsCanonical(model, kPhiLabel));
  // Verifies smooth.h.
  EXPECT_TRUE(Katz(&model, kPhiLabel));
  // Verifies shrink.h.
  EXPECT_TRUE(StolckeShrink(&model, kPhiLabel, /*theta=*/0.0));
  // Verifies merge.h.
  fst::VectorFst<fst::StdArc> merged;
  EXPECT_TRUE(LinearMerge(model, model, /*alpha=*/0.5, /*beta=*/0.5, &merged,
                          kPhiLabel));
  EXPECT_TRUE(IsCanonical(merged, kPhiLabel));
  // Verifies info.h.
  std::ostringstream ostrm;
  Info(merged, ostrm, kPhiLabel);
  EXPECT_FALSE(ostrm.str().empty());
}

}  // namespace
}  // namespace sfst
