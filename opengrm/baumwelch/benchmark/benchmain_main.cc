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

// Main file for running OpenGrm Baum-Welch benchmarks.

#include "openfst/compat/init.h"
#include "absl/base/log_severity.h"
#include "absl/flags/flag.h"
#include "absl/log/globals.h"
#include "benchmark/benchmark.h"
#include "openfst/lib/cache.h"

int main(int argc, char* argv[]) {
  // `MaybeReenterWithoutASLR` calls `execve`, so do it right away.
  benchmark::MaybeReenterWithoutASLR(argc, argv);

  // Match decipherment and CLI tests by disabling ComposeFst cache GC by
  // default (still overridable via --fst_default_cache_gc=true).
  absl::SetFlag(&FLAGS_fst_default_cache_gc, false);

  benchmark::Initialize(&argc, argv);
  fst::InitOpenFst(argv[0], &argc, &argv, true);
  // Suppress per-step LOG(INFO) chatter during tight training loops.
  absl::SetMinLogLevel(absl::LogSeverityAtLeast::kWarning);

  benchmark::RunSpecifiedBenchmarks();
  return 0;
}
