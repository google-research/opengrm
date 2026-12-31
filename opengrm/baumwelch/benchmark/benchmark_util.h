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

#ifndef OPENGRM_BAUMWELCH_BENCHMARK_BENCHMARK_UTIL_H_
#define OPENGRM_BAUMWELCH_BENCHMARK_BENCHMARK_UTIL_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "openfst/compat/file_path.h"
#include "gtest/gtest.h"
#include "absl/log/check.h"
#include "absl/log/die_if_null.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "benchmark/benchmark.h"
#include "openfst/extensions/far/far-reader.h"
#include "openfst/extensions/far/far-type.h"
#include "openfst/extensions/far/far-writer.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/arcsort.h"
#include "openfst/lib/compact-fst.h"
#include "openfst/lib/fst.h"
#include "openfst/lib/string.h"
#include "openfst/lib/symbol-table.h"
#include "openfst/lib/vector-fst.h"
#include "opengrm/baumwelch/randomize.h"

namespace fst::baumwelch_benchmark {

inline std::string TestDataPath(absl::string_view relative_path) {
  return fst::JoinPathRespectAbsolute(std::string("."), relative_path);
}

// In-memory FarReader eliminating disk and STTable deserialization noise across
// benchmark iterations.
template <class Arc>
class InMemoryFarReader : public FarReader<Arc> {
 public:
  explicit InMemoryFarReader(
      std::vector<std::pair<std::string, std::unique_ptr<const Fst<Arc>>>>
          entries,
      FarType type = FarType::STTABLE)
      : entries_(std::move(entries)), type_(type), index_(0) {}

  void Reset() override { index_ = 0; }

  bool Find(absl::string_view key) override {
    const auto it =
        std::find_if(entries_.begin(), entries_.end(),
                     [key](const auto& entry) { return entry.first == key; });
    index_ = std::distance(entries_.begin(), it);
    return it != entries_.end();
  }

  bool Done() const override { return index_ >= entries_.size(); }

  void Next() override {
    if (index_ < entries_.size()) ++index_;
  }

  const std::string& GetKey() const override { return entries_[index_].first; }

  const Fst<Arc>* GetFst() const override {
    return entries_[index_].second.get();
  }

  FarType Type() const override { return type_; }

  bool Error() const override { return false; }

 private:
  std::vector<std::pair<std::string, std::unique_ptr<const Fst<Arc>>>> entries_;
  FarType type_;
  size_t index_;
};

// In-memory FarReader wrapping a single non-owned FST (FarType::FST), matching
// decipherment mode where the LM is held in memory across all ciphertext items.
template <class Arc>
class SingleFstFarReader : public FarReader<Arc> {
 public:
  explicit SingleFstFarReader(const Fst<Arc>& fst, std::string key = "LM")
      : fst_(fst), key_(std::move(key)), done_(false) {}

  void Reset() override { done_ = false; }

  bool Find(absl::string_view key) override {
    done_ = (key != key_);
    return !done_;
  }

  bool Done() const override { return done_; }

  void Next() override { done_ = true; }

  const std::string& GetKey() const override { return key_; }

  const Fst<Arc>* GetFst() const override { return &fst_; }

  FarType Type() const override { return FarType::FST; }

  bool Error() const override { return false; }

 private:
  const Fst<Arc>& fst_;
  std::string key_;
  bool done_;
};

// No-op FarWriter eliminating disk write/serialization overhead during Decode
// benchmarks while preventing dead-code elimination of decoded outputs.
template <class Arc>
class NullFarWriter : public FarWriter<Arc> {
 public:
  NullFarWriter() : count_(0) {}

  void Add(absl::string_view key, const Fst<Arc>& fst) override {
    auto start = fst.Start();
    benchmark::DoNotOptimize(start);
    ++count_;
  }

  FarType Type() const override { return FarType::STTABLE; }

  bool Error() const override { return false; }

  size_t count() const { return count_; }

  void ResetCount() { count_ = 0; }

 private:
  size_t count_;
};

// Compiles a newline-delimited text corpus into compact string FSTs
// (`CompactStringFst<Arc>`) inside an in-memory FarReader<Arc>, eliminating
// disk and STTable deserialization noise across benchmark iterations.
template <class Arc>
InMemoryFarReader<Arc> LoadTextFarInMemory(
    absl::string_view relative_path, TokenType token_type,
    absl::string_view sym_relative_path = "") {
  std::unique_ptr<SymbolTable> syms;
  if (!sym_relative_path.empty()) {
    syms.reset(ABSL_DIE_IF_NULL(
        SymbolTable::ReadText(TestDataPath(sym_relative_path))));
  }
  const std::string full_path = TestDataPath(relative_path);
  std::ifstream in(full_path);
  CHECK(in.is_open()) << "Failed to open text corpus: " << full_path;
  const StringCompiler<Arc> compiler(token_type, syms.get());
  std::vector<std::pair<std::string, std::unique_ptr<const Fst<Arc>>>> entries;
  std::string line;
  size_t line_num = 0;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto fst = std::make_unique<CompactStringFst<Arc>>();
    CHECK(compiler(line, fst.get()))
        << "Failed to compile line " << line_num << " in " << full_path;
    entries.emplace_back(absl::StrCat(absl::Dec(++line_num, absl::kZeroPad4)),
                         std::move(fst));
  }
  CHECK(!entries.empty()) << "Empty text corpus: " << full_path;
  return InMemoryFarReader<Arc>(std::move(entries), FarType::STTABLE);
}

// Loads a StdArc channel model, casts to `Arc` if needed, deterministically
// randomizes its weights with a fixed seed, and sorts by output label.
template <class Arc>
VectorFst<Arc> LoadRandomizedChannel(absl::string_view relative_path,
                                     int seed = 403) {
  std::unique_ptr<VectorFst<StdArc>> src(
      ABSL_DIE_IF_NULL(VectorFst<StdArc>::Read(TestDataPath(relative_path))));
  VectorFst<Arc> model;
  if constexpr (std::is_same_v<Arc, StdArc>) {
    model = std::move(*src);
  } else {
    Cast(*src, &model);
  }
  std::mt19937_64 bit_gen(static_cast<uint64_t>(seed));
  Randomize(bit_gen, &model);
  ArcSort(&model, OLabelCompare<Arc>());
  return model;
}

}  // namespace fst::baumwelch_benchmark

#endif  // OPENGRM_BAUMWELCH_BENCHMARK_BENCHMARK_UTIL_H_
