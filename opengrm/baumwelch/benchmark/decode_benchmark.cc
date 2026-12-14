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

// Benchmarks for OpenGrm Baum-Welch decoding and A* shortest-string search.

#include <memory>
#include <string>

#include "absl/flags/flag.h"
#include "absl/log/die_if_null.h"
#include "benchmark/benchmark.h"
#include "openfst/extensions/special/phi-fst.h"
#include "openfst/lib/arc-map.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/cache.h"
#include "openfst/lib/encode.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/string.h"
#include "openfst/lib/vector-fst.h"
#include "opengrm/baumwelch/a-star.h"
#include "opengrm/baumwelch/benchmark/benchmark_util.h"
#include "opengrm/baumwelch/decode.h"
#include "opengrm/baumwelch/expectation-table.h"
#include "opengrm/baumwelch/train.h"

ABSL_FLAG(std::string, astar_nfa,
          "opengrm/baumwelch/testdata/a-star/nfa.fst",
          "NFA lattice for AStarSingleShortestString benchmarks.");
ABSL_FLAG(std::string, mono_lm,
          "opengrm/baumwelch/testdata/mono/lm.fst",
          "Language model FST for mono-26 decipherment decoding benchmarks.");
ABSL_FLAG(std::string, mono_channel,
          "opengrm/baumwelch/testdata/mono/channel-26.fst",
          "Channel FST for mono-26 decipherment decoding benchmarks.");
ABSL_FLAG(std::string, mono_ciphertext,
          "opengrm/baumwelch/testdata/mono/ciphertext.txt",
          "Ciphertext corpus for mono-26 decipherment decoding benchmarks.");
ABSL_FLAG(std::string, pair_channel,
          "opengrm/baumwelch/testdata/pair/channel.fst",
          "Channel FST for Spanish G2P pair decoding benchmarks.");
ABSL_FLAG(std::string, pair_graphemes,
          "opengrm/baumwelch/testdata/pair/graphemes.txt",
          "Grapheme corpus for Spanish G2P pair decoding benchmarks.");
ABSL_FLAG(std::string, pair_phonemes,
          "opengrm/baumwelch/testdata/pair/phonemes.txt",
          "Phoneme corpus for Spanish G2P pair decoding benchmarks.");
ABSL_FLAG(std::string, pair_phonemes_sym,
          "opengrm/baumwelch/testdata/pair/phonemes.sym",
          "Phoneme symbol table for Spanish G2P pair decoding benchmarks.");

namespace fst::baumwelch_benchmark {
namespace {

const VectorFst<LogArc>& GetAStarNfa() {
  static const auto* nfa = ABSL_DIE_IF_NULL(
      VectorFst<LogArc>::Read(TestDataPath(absl::GetFlag(FLAGS_astar_nfa))));
  return *nfa;
}

const PhiFst<LogArc>& GetMonoLmLog() {
  static const auto* lm = [] {
    std::unique_ptr<VectorFst<StdArc>> lm_std(ABSL_DIE_IF_NULL(
        VectorFst<StdArc>::Read(TestDataPath(absl::GetFlag(FLAGS_mono_lm)))));
    VectorFst<LogArc> lm_log;
    Cast(*lm_std, &lm_log);
    return new PhiFst<LogArc>(lm_log);
  }();
  return *lm;
}

const VectorFst<StdArc>& GetMonoLmStd() {
  static const auto* lm = ABSL_DIE_IF_NULL(
      VectorFst<StdArc>::Read(TestDataPath(absl::GetFlag(FLAGS_mono_lm))));
  return *lm;
}

// Benchmarks AStarSingleShortestString on the materialized LogArc NFA fixture.
void BM_AStarNfaFixture(benchmark::State& state) {
  const auto& nfa = GetAStarNfa();
  for (auto _ : state) {
    VectorFst<LogArc> shortest;
    AStarSingleShortestString(nfa, &shortest);
    auto num_states = shortest.NumStates();
    benchmark::DoNotOptimize(num_states);
  }
}

// Benchmarks AStarSingleShortestString on a delayed ArcMapFst wrapper with
// FirstCacheStore active (gc=false, gc_limit=0).
void BM_AStarDelayedNfaFixture(benchmark::State& state) {
  const auto& nfa = GetAStarNfa();
  const ArcMapFstOptions opts(CacheOptions(/*gc=*/false, /*gc_limit=*/0));
  for (auto _ : state) {
    const ArcMapFst<LogArc, LogArc, IdentityArcMapper<LogArc>> delayed(
        nfa, IdentityArcMapper<LogArc>(), opts);
    VectorFst<LogArc> shortest;
    AStarSingleShortestString(delayed, &shortest);
    auto num_states = shortest.NumStates();
    benchmark::DoNotOptimize(num_states);
  }
}

// Benchmarks StdArc decipherment decoding on mono-26.
void BM_DecodeMono26Std(benchmark::State& state) {
  const auto& lm = GetMonoLmStd();
  SingleFstFarReader<StdArc> lm_reader(lm);
  auto cipher_reader = LoadTextFarInMemory<StdArc>(
      absl::GetFlag(FLAGS_mono_ciphertext), TokenType::BYTE);
  VectorFst<StdArc> channel =
      LoadRandomizedChannel<StdArc>(absl::GetFlag(FLAGS_mono_channel));
  internal::Trainer<StdArc, StateILabelExpectationTable<StdArc>>::Normalize(
      &channel);
  NullFarWriter<StdArc> writer;
  for (auto _ : state) {
    lm_reader.Reset();
    cipher_reader.Reset();
    writer.ResetCount();
    Decode(lm_reader, cipher_reader, channel, writer);
    auto count = writer.count();
    benchmark::DoNotOptimize(count);
  }
}

// Benchmarks StdArc pair alignment decoding on Spanish G2P (without encoder).
void BM_DecodePairStd(benchmark::State& state) {
  auto graphemes = LoadTextFarInMemory<StdArc>(
      absl::GetFlag(FLAGS_pair_graphemes), TokenType::UTF8);
  auto phonemes = LoadTextFarInMemory<StdArc>(
      absl::GetFlag(FLAGS_pair_phonemes), TokenType::SYMBOL,
      absl::GetFlag(FLAGS_pair_phonemes_sym));
  VectorFst<StdArc> channel =
      LoadRandomizedChannel<StdArc>(absl::GetFlag(FLAGS_pair_channel));
  internal::Trainer<StdArc, StateILabelExpectationTable<StdArc>>::Normalize(
      &channel);
  NullFarWriter<StdArc> writer;
  for (auto _ : state) {
    graphemes.Reset();
    phonemes.Reset();
    writer.ResetCount();
    Decode(graphemes, phonemes, channel, writer);
    auto count = writer.count();
    benchmark::DoNotOptimize(count);
  }
}

// Benchmarks StdArc pair alignment decoding with EncodeMapper compaction.
void BM_DecodePairStdEncoded(benchmark::State& state) {
  auto graphemes = LoadTextFarInMemory<StdArc>(
      absl::GetFlag(FLAGS_pair_graphemes), TokenType::UTF8);
  auto phonemes = LoadTextFarInMemory<StdArc>(
      absl::GetFlag(FLAGS_pair_phonemes), TokenType::SYMBOL,
      absl::GetFlag(FLAGS_pair_phonemes_sym));
  VectorFst<StdArc> channel =
      LoadRandomizedChannel<StdArc>(absl::GetFlag(FLAGS_pair_channel));
  internal::Trainer<StdArc, StateILabelExpectationTable<StdArc>>::Normalize(
      &channel);
  NullFarWriter<StdArc> writer;
  for (auto _ : state) {
    graphemes.Reset();
    phonemes.Reset();
    writer.ResetCount();
    EncodeMapper<StdArc> encoder(kEncodeLabels, ENCODE);
    Decode(graphemes, phonemes, channel, writer, &encoder);
    auto count = writer.count();
    benchmark::DoNotOptimize(count);
  }
}

// Benchmarks LogArc exact pair alignment decoding (A* shortest-string) on
// Spanish G2P.
void BM_DecodePairLog(benchmark::State& state) {
  auto graphemes = LoadTextFarInMemory<LogArc>(
      absl::GetFlag(FLAGS_pair_graphemes), TokenType::UTF8);
  auto phonemes = LoadTextFarInMemory<LogArc>(
      absl::GetFlag(FLAGS_pair_phonemes), TokenType::SYMBOL,
      absl::GetFlag(FLAGS_pair_phonemes_sym));
  VectorFst<LogArc> channel =
      LoadRandomizedChannel<LogArc>(absl::GetFlag(FLAGS_pair_channel));
  internal::Trainer<LogArc, StateILabelExpectationTable<LogArc>>::Normalize(
      &channel);
  NullFarWriter<LogArc> writer;
  for (auto _ : state) {
    graphemes.Reset();
    phonemes.Reset();
    writer.ResetCount();
    Decode(graphemes, phonemes, channel, writer);
    auto count = writer.count();
    benchmark::DoNotOptimize(count);
  }
}

// Benchmarks LogArc decipherment decoding (A* shortest-string) on mono-26.
void BM_DecodeMono26Log(benchmark::State& state) {
  const auto& lm = GetMonoLmLog();
  SingleFstFarReader<LogArc> lm_reader(lm);
  auto cipher_reader = LoadTextFarInMemory<LogArc>(
      absl::GetFlag(FLAGS_mono_ciphertext), TokenType::BYTE);
  VectorFst<LogArc> channel =
      LoadRandomizedChannel<LogArc>(absl::GetFlag(FLAGS_mono_channel));
  internal::Trainer<LogArc, StateILabelExpectationTable<LogArc>>::Normalize(
      &channel);
  NullFarWriter<LogArc> writer;
  for (auto _ : state) {
    lm_reader.Reset();
    cipher_reader.Reset();
    writer.ResetCount();
    Decode(lm_reader, cipher_reader, channel, writer);
    auto count = writer.count();
    benchmark::DoNotOptimize(count);
  }
}

BENCHMARK(BM_AStarNfaFixture);
BENCHMARK(BM_AStarDelayedNfaFixture);
BENCHMARK(BM_DecodeMono26Std);
BENCHMARK(BM_DecodeMono26Log);
BENCHMARK(BM_DecodePairStd);
BENCHMARK(BM_DecodePairStdEncoded);
BENCHMARK(BM_DecodePairLog);

}  // namespace
}  // namespace fst::baumwelch_benchmark
