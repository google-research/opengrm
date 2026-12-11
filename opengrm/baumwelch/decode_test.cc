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

// Unit tests for Baum-Welch decoding.

#include "opengrm/baumwelch/decode.h"

#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "openfst/compat/file_path.h"
#include "gtest/gtest.h"
#include "openfst/extensions/far/far-reader.h"
#include "openfst/extensions/far/far-writer.h"
#include "openfst/extensions/far/far.h"  // IWYU pragma: keep
#include "openfst/extensions/far/fst-far-reader.h"
#include "openfst/extensions/far/fst-far-writer.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/encode.h"
#include "openfst/lib/float-weight.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/project.h"
#include "openfst/lib/properties.h"
#include "openfst/lib/shortest-distance.h"
#include "openfst/lib/string.h"
#include "openfst/lib/vector-fst.h"
#include "openfst/lib/weight.h"

namespace fst {
namespace {

// -----------------------------------------------------------------------------
// ReverseStateNumbering Tests
// -----------------------------------------------------------------------------

TEST(ReverseStateNumberingTest, ReversesStateOrder) {
  VectorFst<StdArc> fst;
  const auto s0 = fst.AddState();
  const auto s1 = fst.AddState();
  const auto s2 = fst.AddState();
  fst.SetStart(s0);
  fst.AddArc(s0, StdArc(1, 1, TropicalWeight::One(), s1));
  fst.AddArc(s1, StdArc(2, 2, TropicalWeight::One(), s2));
  fst.SetFinal(s2, TropicalWeight::One());

  // Before reversing: start is 0
  EXPECT_EQ(fst.Start(), s0);

  internal::ReverseStateNumbering(&fst);

  // After reversing: state numbering is reversed so start is s2 (id 2)
  EXPECT_EQ(fst.Start(), s2);
  EXPECT_EQ(fst.NumStates(), 3);
}

// -----------------------------------------------------------------------------
// ShortestPathOrString Tests
// -----------------------------------------------------------------------------

TEST(ShortestPathOrStringTest, StdArcTropicalWeightPathSemiring) {
  // Path with 2 parallel branches:
  // s0 --(1:1, w=5.0)--> s1 (w=0.0)
  // s0 --(2:2, w=1.0)--> s1 (w=0.0)
  VectorFst<StdArc> ifst;
  const auto s0 = ifst.AddState();
  const auto s1 = ifst.AddState();
  ifst.SetStart(s0);
  ifst.AddArc(s0, StdArc(1, 1, TropicalWeight(5.0), s1));
  ifst.AddArc(s0, StdArc(2, 2, TropicalWeight(1.0), s1));
  ifst.SetFinal(s1, TropicalWeight(0.0));

  VectorFst<StdArc> ofst;
  internal::ShortestPathOrString(ifst, &ofst);

  EXPECT_NE(ofst.Start(), kNoStateId);
  const StringPrinter<StdArc> printer(TokenType::SYMBOL);
  std::string str;
  ASSERT_TRUE(printer(ofst, &str));
  EXPECT_EQ(str, "2");
}

TEST(ShortestPathOrStringTest, LogArcLogWeightNonPathSemiring) {
  // Path with 2 parallel branches in Log semiring:
  // s0 --(1:1, w=3.0)--> s1 (w=0.0)
  // s0 --(2:2, w=0.5)--> s1 (w=0.0)
  VectorFst<LogArc> ifst;
  const auto s0 = ifst.AddState();
  const auto s1 = ifst.AddState();
  ifst.SetStart(s0);
  ifst.AddArc(s0, LogArc(1, 1, LogWeight(3.0), s1));
  ifst.AddArc(s0, LogArc(2, 2, LogWeight(0.5), s1));
  ifst.SetFinal(s1, LogWeight(0.0));

  VectorFst<LogArc> ofst;
  internal::ShortestPathOrString(ifst, &ofst);

  EXPECT_NE(ofst.Start(), kNoStateId);
  const StringPrinter<LogArc> printer(TokenType::SYMBOL);
  std::string str;
  ASSERT_TRUE(printer(ofst, &str));
  EXPECT_EQ(str, "2");
}

// -----------------------------------------------------------------------------
// Decode Test Fixture
// -----------------------------------------------------------------------------

class DecodeTest : public ::testing::Test {
 protected:
  void SetUp() override {
    input_far_path_ =
        fst::JoinPath(::testing::TempDir(), "decode_test_input.far");
    output_far_path_ =
        fst::JoinPath(::testing::TempDir(), "decode_test_output.far");
    hypotext_far_path_ =
        fst::JoinPath(::testing::TempDir(), "decode_test_hypotext.far");
  }

  template <class Arc>
  static void WriteFarData(const std::string& path,
                           const std::vector<std::string>& data) {
    std::unique_ptr<FarWriter<Arc>> writer(FarWriter<Arc>::Create(path));
    ASSERT_NE(writer, nullptr);
    const StringCompiler<Arc> compiler(TokenType::SYMBOL);
    for (size_t i = 0; i < data.size(); ++i) {
      VectorFst<Arc> fst;
      ASSERT_TRUE(compiler(data[i], &fst));
      writer->Add(std::to_string(i), fst);
    }
  }

  std::string input_far_path_;
  std::string output_far_path_;
  std::string hypotext_far_path_;
};

// -----------------------------------------------------------------------------
// Pair Decoding Tests
// -----------------------------------------------------------------------------

TEST_F(DecodeTest, PairDecodeStdArcWithoutEncoder) {
  // Input sequence: "1 2"
  // Output sequence: "10 20"
  WriteFarData<StdArc>(input_far_path_, {"1 2"});
  WriteFarData<StdArc>(output_far_path_, {"10 20"});

  std::unique_ptr<FarReader<StdArc>> in_reader(
      FarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> out_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  // Model: maps 1 -> 10 (weight 0.5) and 2 -> 20 (weight 0.5)
  VectorFst<StdArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, StdArc(1, 10, TropicalWeight(0.5), s1));
  model.AddArc(s1, StdArc(2, 20, TropicalWeight(0.5), s2));
  model.SetFinal(s2, TropicalWeight(0.0));

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  EXPECT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "0_0");
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  const StringPrinter<StdArc> printer(TokenType::SYMBOL);
  std::string input_str, output_str;
  ASSERT_TRUE(
      printer(ProjectFst<StdArc>(*fst, ProjectType::INPUT), &input_str));
  EXPECT_EQ(input_str, "1 2");
  ASSERT_TRUE(printer(*fst, &output_str));
  EXPECT_EQ(output_str, "10 20");

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, PairDecodeStdArcWithEncodeMapper) {
  WriteFarData<StdArc>(input_far_path_, {"1 2"});
  WriteFarData<StdArc>(output_far_path_, {"10 20"});

  std::unique_ptr<FarReader<StdArc>> in_reader(
      FarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> out_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  // Model: maps 1 -> 10, 2 -> 20
  VectorFst<StdArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, StdArc(1, 10, TropicalWeight(1.0), s1));
  model.AddArc(s1, StdArc(2, 20, TropicalWeight(1.0), s2));
  model.SetFinal(s2, TropicalWeight(0.0));

  EncodeMapper<StdArc> encoder(kEncodeLabels, ENCODE);

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer, &encoder);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  EXPECT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "0_0");
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  // With kEncodeLabels, ilabel == olabel for each encoded arc.
  for (StateIterator<Fst<StdArc>> siter(*fst); !siter.Done(); siter.Next()) {
    for (ArcIterator<Fst<StdArc>> aiter(*fst, siter.Value()); !aiter.Done();
         aiter.Next()) {
      const auto& arc = aiter.Value();
      EXPECT_EQ(arc.ilabel, arc.olabel);
      EXPECT_EQ(arc.weight, TropicalWeight::One());  // Weight removed.
    }
  }

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

// -----------------------------------------------------------------------------
// Decipherment Decoding Tests
// -----------------------------------------------------------------------------

TEST_F(DecodeTest, DeciphermentDecodeStdArc) {
  // Plaintext Language Model:
  // Accepts "1 2" with weight 1.0 (preferred) and "1 3" with weight 10.0
  VectorFst<StdArc> lm;
  const auto l0 = lm.AddState();
  const auto l1 = lm.AddState();
  const auto l2 = lm.AddState();
  const auto l3 = lm.AddState();
  lm.SetStart(l0);
  lm.AddArc(l0, StdArc(1, 1, TropicalWeight::One(), l1));
  lm.AddArc(l1, StdArc(2, 2, TropicalWeight(1.0), l2));
  lm.AddArc(l1, StdArc(3, 3, TropicalWeight(10.0), l3));
  lm.SetFinal(l2, TropicalWeight::One());
  lm.SetFinal(l3, TropicalWeight::One());

  // Write LM to FST-format FAR (FarType::FST)
  {
    std::unique_ptr<FstFarWriter<StdArc>> lm_writer(
        FstFarWriter<StdArc>::Create(input_far_path_));
    ASSERT_NE(lm_writer, nullptr);
    lm_writer->Add("LM", lm);
  }

  // Ciphertext FAR: contains "10 20"
  WriteFarData<StdArc>(output_far_path_, {"10 20"});

  // Channel Model:
  // Maps plaintext 1 -> 10, 2 -> 20, 3 -> 20 (substitution cipher)
  VectorFst<StdArc> channel;
  const auto c0 = channel.AddState();
  channel.SetStart(c0);
  channel.AddArc(c0, StdArc(1, 10, TropicalWeight::One(), c0));
  channel.AddArc(c0, StdArc(2, 20, TropicalWeight::One(), c0));
  channel.AddArc(c0, StdArc(3, 20, TropicalWeight::One(), c0));
  channel.SetFinal(c0, TropicalWeight::One());

  std::unique_ptr<FstFarReader<StdArc>> lm_reader(
      FstFarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> cipher_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(lm_reader, nullptr);
  ASSERT_NE(cipher_reader, nullptr);

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    // When input is FarType::FST, top-level Decode delegates to
    // decipherment decoding.
    Decode(*lm_reader, *cipher_reader, channel, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  EXPECT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "0");
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  // Plaintext decoded should be the lowest weight LM path: "1 2"
  const StringPrinter<StdArc> printer(TokenType::SYMBOL);
  std::string input_str;
  ASSERT_TRUE(
      printer(ProjectFst<StdArc>(*fst, ProjectType::INPUT), &input_str));
  EXPECT_EQ(input_str, "1 2");

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, PairDecodeLogArcMarginalizesParallelPaths) {
  WriteFarData<LogArc>(input_far_path_, {"1"});
  WriteFarData<LogArc>(output_far_path_, {"10"});

  // Alignment (1:10) has two paths of cost 1.0 each, so its marginal weight is
  // 1.0 - ln(2) ~= 0.30685. Alignment (1:0)(0:10) has a single path of cost
  // 0.5, which would win under Viterbi (0.5 < 1.0) but loses under exact
  // log-semiring marginalization (0.30685 < 0.5).
  VectorFst<LogArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  const auto s3 = model.AddState();
  const auto s4 = model.AddState();
  model.SetStart(s0);
  // Two distinct paths emitting (1:10).
  model.AddArc(s0, LogArc(1, 10, LogWeight(0.4f), s1));
  model.AddArc(s1, LogArc(0, 0, LogWeight(0.6f), s3));
  model.AddArc(s0, LogArc(1, 10, LogWeight(0.7f), s2));
  model.AddArc(s2, LogArc(0, 0, LogWeight(0.3f), s3));
  // Single Viterbi-cheaper path emitting (1:0)(0:10).
  model.AddArc(s0, LogArc(1, 0, LogWeight(0.25f), s4));
  model.AddArc(s4, LogArc(0, 10, LogWeight(0.25f), s3));
  model.SetFinal(s3, LogWeight::One());

  std::unique_ptr<FarReader<LogArc>> in_reader(
      FarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> out_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  EXPECT_EQ(fst->Properties(kError, false), 0);
  std::vector<std::pair<LogArc::Label, LogArc::Label>> pairs;
  for (StateIterator<Fst<LogArc>> siter(*fst); !siter.Done(); siter.Next()) {
    for (ArcIterator<Fst<LogArc>> aiter(*fst, siter.Value()); !aiter.Done();
         aiter.Next()) {
      pairs.emplace_back(aiter.Value().ilabel, aiter.Value().olabel);
    }
  }
  ASSERT_EQ(pairs.size(), 1);
  EXPECT_EQ(pairs[0], std::make_pair(1, 10));
  // DeterminizeFst inside AStarSingleShortestString quantizes subset remainder
  // weights to kDelta.
  EXPECT_NEAR(ShortestDistance(*fst).Value(), 1.0 - std::log(2.0), kDelta);
}

TEST_F(DecodeTest, PairDecodeLogArcRemovesZeroZeroEpsilonsBeforeEncoding) {
  WriteFarData<LogArc>(input_far_path_, {"1"});
  WriteFarData<LogArc>(output_far_path_, {"10"});

  // Path 1: (1:10, 1.0).
  // Path 2: (0:0, 0.5) -> (1:10, 0.5).
  // Path 3: (1:0, 0.3) -> (0:10, 0.3) (total 0.6).
  // Removing 0:0 epsilons merges paths 1 and 2 into a single (1:10) alignment
  // of marginal weight 1.0 - ln(2) ~= 0.30685, beating path 3 (0.6).
  VectorFst<LogArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  const auto s3 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, LogArc(1, 10, LogWeight(1.0f), s1));
  model.AddArc(s0, LogArc(0, 0, LogWeight(0.5f), s2));
  model.AddArc(s2, LogArc(1, 10, LogWeight(0.5f), s1));
  model.AddArc(s0, LogArc(1, 0, LogWeight(0.3f), s3));
  model.AddArc(s3, LogArc(0, 10, LogWeight(0.3f), s1));
  model.SetFinal(s1, LogWeight::One());

  std::unique_ptr<FarReader<LogArc>> in_reader(
      FarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> out_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  std::vector<std::pair<LogArc::Label, LogArc::Label>> pairs;
  for (StateIterator<Fst<LogArc>> siter(*fst); !siter.Done(); siter.Next()) {
    for (ArcIterator<Fst<LogArc>> aiter(*fst, siter.Value()); !aiter.Done();
         aiter.Next()) {
      pairs.emplace_back(aiter.Value().ilabel, aiter.Value().olabel);
    }
  }
  ASSERT_EQ(pairs.size(), 1);
  EXPECT_EQ(pairs[0], std::make_pair(1, 10));
  // DeterminizeFst inside AStarSingleShortestString quantizes subset remainder
  // weights to kDelta.
  EXPECT_NEAR(ShortestDistance(*fst).Value(), 1.0 - std::log(2.0), kDelta);
}

TEST_F(DecodeTest, PairDecodeLogArcWithEncodeMapperDoesNotPolluteMapper) {
  WriteFarData<LogArc>(input_far_path_, {"1"});
  WriteFarData<LogArc>(output_far_path_, {"10"});

  // Winning alignment uses only (1:10); losing path uses (1:0) and (0:10).
  VectorFst<LogArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, LogArc(1, 10, LogWeight(0.2f), s1));
  model.AddArc(s0, LogArc(1, 0, LogWeight(2.0f), s2));
  model.AddArc(s2, LogArc(0, 10, LogWeight(2.0f), s1));
  model.SetFinal(s1, LogWeight::One());

  std::unique_ptr<FarReader<LogArc>> in_reader(
      FarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> out_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  EncodeMapper<LogArc> encoder(kEncodeLabels, ENCODE);
  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer, &encoder);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  const auto* encoded = hypo_reader->GetFst();
  ASSERT_NE(encoded, nullptr);
  for (StateIterator<Fst<LogArc>> siter(*encoded); !siter.Done();
       siter.Next()) {
    for (ArcIterator<Fst<LogArc>> aiter(*encoded, siter.Value()); !aiter.Done();
         aiter.Next()) {
      EXPECT_EQ(aiter.Value().ilabel, aiter.Value().olabel);
      EXPECT_EQ(aiter.Value().weight, LogWeight::One());
    }
  }

  // Decoding back with the caller's encoder recovers (1:10), and only that
  // single winning pair was added to the caller's encoder (so a fresh pair
  // receives label 2 rather than 4).
  VectorFst<LogArc> decoded(*encoded);
  fst::Decode(&decoded, encoder);
  std::string input_str;
  std::string output_str;
  const StringPrinter<LogArc> printer(TokenType::SYMBOL);
  ASSERT_TRUE(
      printer(ProjectFst<LogArc>(decoded, ProjectType::INPUT), &input_str));
  ASSERT_TRUE(printer(decoded, &output_str));
  EXPECT_EQ(input_str, "1");
  EXPECT_EQ(output_str, "10");
  EXPECT_EQ(encoder(LogArc(99, 99, LogWeight::One(), 0)).ilabel, 2);
}

TEST_F(DecodeTest, PairDecodeLog64Arc) {
  WriteFarData<Log64Arc>(input_far_path_, {"1 2"});
  WriteFarData<Log64Arc>(output_far_path_, {"10 20"});

  VectorFst<Log64Arc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, Log64Arc(1, 10, Log64Weight(0.5), s1));
  model.AddArc(s1, Log64Arc(2, 20, Log64Weight(0.5), s2));
  model.SetFinal(s2, Log64Weight::One());

  std::unique_ptr<FarReader<Log64Arc>> in_reader(
      FarReader<Log64Arc>::Open(input_far_path_));
  std::unique_ptr<FarReader<Log64Arc>> out_reader(
      FarReader<Log64Arc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<Log64Arc>> hypo_writer(
        FarWriter<Log64Arc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<Log64Arc>> hypo_reader(
      FarReader<Log64Arc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  const auto* fst = hypo_reader->GetFst();
  ASSERT_NE(fst, nullptr);
  const StringPrinter<Log64Arc> printer(TokenType::SYMBOL);
  std::string input_str;
  std::string output_str;
  ASSERT_TRUE(
      printer(ProjectFst<Log64Arc>(*fst, ProjectType::INPUT), &input_str));
  ASSERT_TRUE(printer(*fst, &output_str));
  EXPECT_EQ(input_str, "1 2");
  EXPECT_EQ(output_str, "10 20");
}

TEST_F(DecodeTest, PairDecodeLogArcUnalignableProducesEmptyFst) {
  WriteFarData<LogArc>(input_far_path_, {"1"});
  WriteFarData<LogArc>(output_far_path_, {"99"});

  VectorFst<LogArc> model;
  const auto s0 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, LogArc(1, 10, LogWeight::One(), s0));
  model.SetFinal(s0, LogWeight::One());

  std::unique_ptr<FarReader<LogArc>> in_reader(
      FarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> out_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  ASSERT_NE(hypo_reader->GetFst(), nullptr);
  EXPECT_EQ(hypo_reader->GetFst()->Start(), kNoStateId);
}

TEST_F(DecodeTest, DeciphermentDecodeLogArc) {
  VectorFst<LogArc> lm;
  const auto l0 = lm.AddState();
  const auto l1 = lm.AddState();
  const auto l2 = lm.AddState();
  const auto l3 = lm.AddState();
  lm.SetStart(l0);
  lm.AddArc(l0, LogArc(1, 1, LogWeight::One(), l1));
  lm.AddArc(l1, LogArc(2, 2, LogWeight(1.0f), l2));
  lm.AddArc(l1, LogArc(3, 3, LogWeight(5.0f), l3));
  lm.SetFinal(l2, LogWeight::One());
  lm.SetFinal(l3, LogWeight::One());
  {
    std::unique_ptr<FstFarWriter<LogArc>> lm_writer(
        FstFarWriter<LogArc>::Create(input_far_path_));
    ASSERT_NE(lm_writer, nullptr);
    lm_writer->Add("LM", lm);
  }
  WriteFarData<LogArc>(output_far_path_, {"10 20"});

  VectorFst<LogArc> channel;
  const auto c0 = channel.AddState();
  channel.SetStart(c0);
  channel.AddArc(c0, LogArc(1, 10, LogWeight::One(), c0));
  channel.AddArc(c0, LogArc(2, 20, LogWeight::One(), c0));
  channel.AddArc(c0, LogArc(3, 20, LogWeight::One(), c0));
  channel.SetFinal(c0, LogWeight::One());

  std::unique_ptr<FstFarReader<LogArc>> lm_reader(
      FstFarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> cipher_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(lm_reader, nullptr);
  ASSERT_NE(cipher_reader, nullptr);

  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*lm_reader, *cipher_reader, channel, *hypo_writer);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  std::string decoded_str;
  ASSERT_TRUE(StringPrinter<LogArc>(TokenType::SYMBOL)(
      ProjectFst<LogArc>(*hypo_reader->GetFst(), ProjectType::INPUT),
      &decoded_str));
  EXPECT_EQ(decoded_str, "1 2");
}

TEST_F(DecodeTest, ExhaustedFstFarReaderDoesNotCrash) {
  VectorFst<StdArc> lm;
  const auto l0 = lm.AddState();
  lm.SetStart(l0);
  lm.SetFinal(l0, TropicalWeight::One());
  {
    std::unique_ptr<FstFarWriter<StdArc>> lm_writer(
        FstFarWriter<StdArc>::Create(input_far_path_));
    ASSERT_NE(lm_writer, nullptr);
    lm_writer->Add("LM", lm);
  }
  WriteFarData<StdArc>(output_far_path_, {"10"});

  std::unique_ptr<FstFarReader<StdArc>> lm_reader(
      FstFarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> cipher_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(lm_reader, nullptr);
  ASSERT_NE(cipher_reader, nullptr);
  lm_reader->Next();
  ASSERT_TRUE(lm_reader->Done());

  VectorFst<StdArc> channel;
  const auto c0 = channel.AddState();
  channel.SetStart(c0);
  channel.SetFinal(c0, TropicalWeight::One());

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*lm_reader, *cipher_reader, channel, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, ModelWithErrorPropertySkipsDecoding) {
  WriteFarData<StdArc>(input_far_path_, {"1"});
  WriteFarData<StdArc>(output_far_path_, {"10"});

  VectorFst<StdArc> model;
  const auto s0 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, StdArc(1, 10, TropicalWeight::One(), s0));
  model.SetFinal(s0, TropicalWeight::One());
  model.SetProperties(kError, kError);

  std::unique_ptr<FarReader<StdArc>> in_reader(
      FarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> out_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, PairDecodeLogArcSkipsErroredLatticeWithEncoder) {
  WriteFarData<LogArc>(input_far_path_, {"1", "2"});
  WriteFarData<LogArc>(output_far_path_, {"10", "20"});

  // Pair (1, 10) traverses a non-member weight, causing ShortestPairAlignment
  // to set kError; pair (2, 20) decodes cleanly.
  VectorFst<LogArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, LogArc(1, 10, LogWeight::NoWeight(), s1));
  model.AddArc(s0, LogArc(2, 20, LogWeight(0.5f), s2));
  model.SetFinal(s1, LogWeight::One());
  model.SetFinal(s2, LogWeight::One());

  std::unique_ptr<FarReader<LogArc>> in_reader(
      FarReader<LogArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<LogArc>> out_reader(
      FarReader<LogArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  EncodeMapper<LogArc> encoder(kEncodeLabels, ENCODE);
  {
    std::unique_ptr<FarWriter<LogArc>> hypo_writer(
        FarWriter<LogArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer, &encoder);
  }

  std::unique_ptr<FarReader<LogArc>> hypo_reader(
      FarReader<LogArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "1_1");
  ASSERT_NE(hypo_reader->GetFst(), nullptr);
  VectorFst<LogArc> decoded(*hypo_reader->GetFst());
  fst::Decode(&decoded, encoder);
  const StringPrinter<LogArc> printer(TokenType::SYMBOL);
  std::string input_str;
  std::string output_str;
  ASSERT_TRUE(
      printer(ProjectFst<LogArc>(decoded, ProjectType::INPUT), &input_str));
  ASSERT_TRUE(printer(decoded, &output_str));
  EXPECT_EQ(input_str, "2");
  EXPECT_EQ(output_str, "20");

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, PairDecodeStdArcSkipsErroredLatticeWithoutEncoder) {
  WriteFarData<StdArc>(input_far_path_, {"1", "2"});
  WriteFarData<StdArc>(output_far_path_, {"10", "20"});

  VectorFst<StdArc> model;
  const auto s0 = model.AddState();
  const auto s1 = model.AddState();
  const auto s2 = model.AddState();
  model.SetStart(s0);
  model.AddArc(s0, StdArc(1, 10, TropicalWeight::NoWeight(), s1));
  model.AddArc(s0, StdArc(2, 20, TropicalWeight(0.5f), s2));
  model.SetFinal(s1, TropicalWeight::One());
  model.SetFinal(s2, TropicalWeight::One());

  std::unique_ptr<FarReader<StdArc>> in_reader(
      FarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> out_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(in_reader, nullptr);
  ASSERT_NE(out_reader, nullptr);

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*in_reader, *out_reader, model, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "1_1");
  ASSERT_NE(hypo_reader->GetFst(), nullptr);
  EXPECT_EQ(hypo_reader->GetFst()->Properties(kError, false), 0);
  const StringPrinter<StdArc> printer(TokenType::SYMBOL);
  std::string output_str;
  ASSERT_TRUE(printer(*hypo_reader->GetFst(), &output_str));
  EXPECT_EQ(output_str, "20");

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

TEST_F(DecodeTest, DeciphermentDecodeSkipsErroredEntries) {
  VectorFst<StdArc> lm;
  const auto l0 = lm.AddState();
  const auto l1 = lm.AddState();
  const auto l2 = lm.AddState();
  lm.SetStart(l0);
  lm.AddArc(l0, StdArc(1, 1, TropicalWeight::One(), l1));
  lm.AddArc(l0, StdArc(2, 2, TropicalWeight::One(), l2));
  lm.SetFinal(l1, TropicalWeight::One());
  lm.SetFinal(l2, TropicalWeight::One());
  {
    std::unique_ptr<FstFarWriter<StdArc>> lm_writer(
        FstFarWriter<StdArc>::Create(input_far_path_));
    ASSERT_NE(lm_writer, nullptr);
    lm_writer->Add("LM", lm);
  }

  // Entry "0" is an empty errored FST (tests kError before Start() check);
  // entry "1" hits a NoWeight arc in channel (tests kError from ShortestPath);
  // entry "2" decodes cleanly.
  {
    std::unique_ptr<FarWriter<StdArc>> cipher_writer(
        FarWriter<StdArc>::Create(output_far_path_));
    ASSERT_NE(cipher_writer, nullptr);
    VectorFst<StdArc> empty_errored;
    empty_errored.SetProperties(kError, kError);
    cipher_writer->Add("0", empty_errored);

    const StringCompiler<StdArc> compiler(TokenType::SYMBOL);
    VectorFst<StdArc> c1;
    ASSERT_TRUE(compiler("10", &c1));
    cipher_writer->Add("1", c1);
    VectorFst<StdArc> c2;
    ASSERT_TRUE(compiler("20", &c2));
    cipher_writer->Add("2", c2);
  }

  VectorFst<StdArc> channel;
  const auto c0 = channel.AddState();
  channel.SetStart(c0);
  channel.AddArc(c0, StdArc(1, 10, TropicalWeight::NoWeight(), c0));
  channel.AddArc(c0, StdArc(2, 20, TropicalWeight::One(), c0));
  channel.SetFinal(c0, TropicalWeight::One());

  std::unique_ptr<FstFarReader<StdArc>> lm_reader(
      FstFarReader<StdArc>::Open(input_far_path_));
  std::unique_ptr<FarReader<StdArc>> cipher_reader(
      FarReader<StdArc>::Open(output_far_path_));
  ASSERT_NE(lm_reader, nullptr);
  ASSERT_NE(cipher_reader, nullptr);

  {
    std::unique_ptr<FarWriter<StdArc>> hypo_writer(
        FarWriter<StdArc>::Create(hypotext_far_path_));
    ASSERT_NE(hypo_writer, nullptr);
    Decode(*lm_reader, *cipher_reader, channel, *hypo_writer);
  }

  std::unique_ptr<FarReader<StdArc>> hypo_reader(
      FarReader<StdArc>::Open(hypotext_far_path_));
  ASSERT_NE(hypo_reader, nullptr);
  ASSERT_FALSE(hypo_reader->Done());
  EXPECT_EQ(hypo_reader->GetKey(), "2");
  ASSERT_NE(hypo_reader->GetFst(), nullptr);
  std::string decoded_str;
  ASSERT_TRUE(StringPrinter<StdArc>(TokenType::SYMBOL)(
      ProjectFst<StdArc>(*hypo_reader->GetFst(), ProjectType::INPUT),
      &decoded_str));
  EXPECT_EQ(decoded_str, "2");

  hypo_reader->Next();
  EXPECT_TRUE(hypo_reader->Done());
}

}  // namespace
}  // namespace fst
