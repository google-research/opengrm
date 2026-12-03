#!/bin/bash

# Copyright 2026 The OpenGrm Authors.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

set -eou pipefail

source "${TEST_SRCDIR}/openfst+/openfst/bin/setup.sh" || exit

readonly BIN="${TEST_SRCDIR}/${TEST_WORKSPACE}/opengrm/sfst"
readonly TESTDATA="${TEST_SRCDIR}/${TEST_WORKSPACE}/opengrm/sfst/testdata"
readonly TEST_TMPDIR="${TEST_TMPDIR:-$(mktemp -d)}"

# Compiles input models with default failure labels using sfstngramread.
"${BIN}/sfstngramread" \
  "${TESTDATA}/earnest.arpa" \
  "${TEST_TMPDIR}/fst1.fst"

"${BIN}/sfstngramread" \
  "${TESTDATA}/earnest.arpa" \
  "${TEST_TMPDIR}/fst2.fst"

# Merges models using sfstmerge (method=linear, default phi_label).
"${BIN}/sfstmerge" \
  --method=linear \
  --alpha=0.5 \
  --beta=0.5 \
  "${TEST_TMPDIR}/fst1.fst" \
  "${TEST_TMPDIR}/fst2.fst" \
  "${TEST_TMPDIR}/merged.fst"

# Merges models using sfstmerge (method=bayes, default phi_label).
"${BIN}/sfstmerge" \
  --method=bayes \
  --alpha=0.5 \
  --beta=0.5 \
  "${TEST_TMPDIR}/fst1.fst" \
  "${TEST_TMPDIR}/fst2.fst" \
  "${TEST_TMPDIR}/merged_bayes.fst"

# Compiles and merges models with --phi_label=0 (linear and bayes).
"${BIN}/sfstngramread" \
  --phi_label=0 \
  "${TESTDATA}/earnest.arpa" \
  "${TEST_TMPDIR}/fst1_phi0.fst"

"${BIN}/sfstngramread" \
  --phi_label=0 \
  "${TESTDATA}/earnest.arpa" \
  "${TEST_TMPDIR}/fst2_phi0.fst"

"${BIN}/sfstmerge" \
  --method=linear \
  --alpha=0.5 \
  --beta=0.5 \
  --phi_label=0 \
  "${TEST_TMPDIR}/fst1_phi0.fst" \
  "${TEST_TMPDIR}/fst2_phi0.fst" \
  "${TEST_TMPDIR}/merged_phi0.fst"

"${BIN}/sfstmerge" \
  --method=bayes \
  --alpha=0.5 \
  --beta=0.5 \
  --phi_label=0 \
  "${TEST_TMPDIR}/fst1_phi0.fst" \
  "${TEST_TMPDIR}/fst2_phi0.fst" \
  "${TEST_TMPDIR}/merged_bayes_phi0.fst"

# Verifies output existence and failure-label handling for default and phi_label=0.
for out in \
  "${TEST_TMPDIR}/merged.fst" \
  "${TEST_TMPDIR}/merged_bayes.fst" \
  "${TEST_TMPDIR}/merged_phi0.fst" \
  "${TEST_TMPDIR}/merged_bayes_phi0.fst"; do
  if [[ ! -s "${out}" ]]; then
    echo "Error: Merged output file is empty or does not exist: ${out}"
    exit 1
  fi
done

for out in \
  "${TEST_TMPDIR}/merged.fst" \
  "${TEST_TMPDIR}/merged_bayes.fst"; do
  info=$("${BIN}/sfstinfo" "${out}")
  grep -Eq "# of failure transitions[[:space:]]+[1-9]" <<< "${info}"
done

for out in \
  "${TEST_TMPDIR}/merged_phi0.fst" \
  "${TEST_TMPDIR}/merged_bayes_phi0.fst"; do
  info=$("${BIN}/sfstinfo" --phi_label=0 "${out}")
  grep -Eq "canonical[[:space:]]+y" <<< "${info}"
  grep -Eq "normalized[[:space:]]+y" <<< "${info}"
  grep -Eq "# of failure transitions[[:space:]]+[1-9]" <<< "${info}"
done

# Verifies that unnormalized weights produce normalized output and invalid
# negative weights are rejected with a non-zero exit code.
"${BIN}/sfstmerge" \
  --method=linear \
  --alpha=1.0 \
  --beta=1.0 \
  --phi_label=0 \
  "${TEST_TMPDIR}/fst1_phi0.fst" \
  "${TEST_TMPDIR}/fst2_phi0.fst" \
  "${TEST_TMPDIR}/merged_unnorm_phi0.fst"
info=$("${BIN}/sfstinfo" --phi_label=0 "${TEST_TMPDIR}/merged_unnorm_phi0.fst")
grep -Eq "canonical[[:space:]]+y" <<< "${info}"
grep -Eq "normalized[[:space:]]+y" <<< "${info}"

if "${BIN}/sfstmerge" \
  --method=linear \
  --alpha=-0.5 \
  --beta=1.5 \
  --phi_label=0 \
  "${TEST_TMPDIR}/fst1_phi0.fst" \
  "${TEST_TMPDIR}/fst2_phi0.fst" \
  "${TEST_TMPDIR}/merged_invalid.fst" 2>/dev/null; then
  echo "Error: sfstmerge unexpectedly succeeded with negative alpha"
  exit 1
fi

echo "PASS"
