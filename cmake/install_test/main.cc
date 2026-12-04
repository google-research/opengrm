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

// Smoke test exercising installed `find_package(opengrm)` CMake targets across
// all exported OpenGrm libraries (`compat`, `paths`, `string`, `rewrite`,
// `operators`, `baumwelch`, `ngram`, `sfst`, and `thrax`).

#include <sstream>
#include <string>
#include <vector>

#include "absl/random/random.h"
#include "openfst/lib/arc.h"
#include "openfst/lib/string.h"
#include "openfst/lib/symbol-table.h"
#include "openfst/lib/vector-fst.h"
#include "openfst/script/fst-class.h"
#include "openfst/script/weight-class.h"
#include "opengrm/baumwelch/randomize.h"
#include "opengrm/baumwelch/randomizescript.h"
#include "opengrm/compat/file.h"
#include "opengrm/ngram/hist-arc.h"
#include "opengrm/ngram/ngram-count.h"
#include "opengrm/ngram/ngram-input.h"
#include "opengrm/operators/cdrewrite.h"
#include "opengrm/operators/getters.h"
#include "opengrm/operators/optimizescript.h"
#include "opengrm/paths/paths.h"
#include "opengrm/paths/pathsscript.h"
#include "opengrm/rewrite/rewrite.h"
#include "opengrm/sfst/arpa.h"
#include "opengrm/sfst/ngram-context.h"
#include "opengrm/string/stringcompile.h"
#include "opengrm/string/stringcompilescript.h"
#include "opengrm/thrax/grm-compiler.h"
#include "opengrm/thrax/grm-manager.h"
#include "opengrm/thrax/rewrite-tester.h"

int main(int argc, char** argv) {
  if (argc != 2) return 1;

  fst::StdVectorFst str_fst;
  if (!fst::StringCompile("ab", &str_fst, fst::TokenType::BYTE)) return 1;

  fst::StdVectorFst lattice;
  if (!rewrite::RewriteLattice(str_fst, str_fst, &lattice)) return 1;

  fst::CDRewriteDirection dir = fst::CDRewriteDirection::LEFT_TO_RIGHT;
  if (!fst::script::GetCDRewriteDirection("ltr", &dir) ||
      dir != fst::CDRewriteDirection::LEFT_TO_RIGHT) {
    return 1;
  }

  fst::script::VectorFstClass vfst(fst::StdArc::Type());
  if (!fst::script::StringCompile(
          "ab", &vfst, fst::TokenType::BYTE, nullptr,
          fst::script::WeightClass::One(fst::StdArc::Weight::Type()))) {
    return 1;
  }
  fst::script::Optimize(&vfst);

  fst::script::StringPathIteratorClass paths(vfst);
  if (paths.Done() || paths.IString() != "ab") return 1;

  absl::BitGen gen;
  fst::script::Randomize(gen, &vfst);

  ngram::NGramCounter<fst::StdArc::Weight> counter(2);
  if (counter.Error()) return 1;
  std::vector<std::string> words;
  ngram::ReadTokenString("a b", &words);
  if (words.size() != 2) return 1;
  fst::script::VectorFstClass hist_vfst(ngram::HistogramArc::Type());
  if (hist_vfst.ArcType() != ngram::HistogramArc::Type()) return 1;

  sfst::NGramContext ctx("1 : 2", 2);
  if (ctx.NullContext()) return 1;
  fst::SymbolTable syms;
  syms.AddSymbol("<epsilon>", 0);
  syms.AddSymbol("</s>", 1);
  syms.AddSymbol("a", 'a');
  syms.AddSymbol("b", 'b');
  std::ostringstream oss;
  if (!sfst::WriteText(str_fst, oss, fst::kNoLabel, &syms) ||
      oss.str().empty()) {
    return 1;
  }

  thrax::GrmCompilerSpec<fst::StdArc> compiler;
  if (!compiler.ParseContents("export FOO = \"a\" : \"b\";") ||
      !compiler.EvaluateAst()) {
    return 1;
  }
  std::string out;
  if (!compiler.GetGrmManager()->RewriteBytes("FOO", "a", &out) || out != "b") {
    return 1;
  }
  compiler.GetGrmManager()->ExportFar(argv[1]);
  if (!file::Readable(argv[1])) return 1;

  thrax::RewriteTester tester;
  return 0;
}
