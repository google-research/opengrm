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

"""Targets for compiling Pynini files into far files."""


load("@rules_python//python:py_binary.bzl", "py_binary")
load("@rules_python//python:py_library.bzl", "py_library")
load("@com_google_openfst//openfst/extensions/far:build_defs.bzl", "convert_far_types")

# Shell metacharacters and whitespace that require native.genrule shell
# evaluation (e.g., Make variables like $(location ...), quoting, or pipes).
_SHELL_METACHARS = (
    " ",
    "\t",
    "\n",
    "\r",
    "$",
    "`",
    "\"",
    "'",
    "\\",
    ";",
    "|",
    "&",
    "<",
    ">",
    "(",
    ")",
    "{",
    "}",
    "*",
    "?",
    "[",
    "]",
    "~",
    "#",
    "!",
)

# Attributes accepted by native.genrule but not by Starlark rules.
_GENRULE_ONLY_KWDS = (
    "cmd_bash",
    "cmd_bat",
    "cmd_ps",
    "exec_tools",
    "executable",
    "heuristic_label_expansion",
    "licenses",
    "local",
    "output_licenses",
    "output_to_bindir",
    "stamp",
    "toolchains",
)

def _use_genrule_fallback(flags, kwds):
    """Returns True when flags or kwds require native.genrule semantics.

    For example, `flags = ["--language_region=en_US"]` returns False, while
    `flags = ["--phonology=$(execpath :defs)"]` or `kwds = {"local": True}`
    returns True.
    """
    for kwd in _GENRULE_ONLY_KWDS:
        if kwd in kwds:
            return True
    for flag in flags:
        for ch in _SHELL_METACHARS:
            if ch in flag:
                return True
    return False

def _supports_path_mapping(tags):
    """Returns True when rule tags allow Bazel path mapping.

    Path mapping requires sandboxed or remote execution. Bazel disables it
    automatically for `local` and (`no-sandbox` + `no-remote`), but not for
    `no-sandbox` + `no-remote-exec`, which fails local strategy resolution
    unless `supports-path-mapping` is omitted here.
    """
    if "local" in tags:
        return False
    if "no-sandbox" in tags and ("no-remote" in tags or "no-remote-exec" in tags):
        return False
    return True

def _format_output_pair(pair):
    """Formats a (designator, output File) pair lazily inside map_each.

    For example, ("a", File(".../a.far")) formats to "a=.../a.far". Deferring
    File.path expansion to map_each allows Bazel path mapping to strip
    configuration prefixes at execution time rather than baking unstripped
    paths into Starlark strings.
    """
    designator, out_file = pair
    return "%s=%s" % (designator, out_file.path)

def _compile_grm_py_impl(ctx):
    """Runs a compiled Pynini exporter binary with Bazel path mapping."""
    args = ctx.actions.args()
    args.add_all(ctx.attr.flags)
    if ctx.attr.out_names:
        output_pairs = zip(ctx.attr.out_names, ctx.outputs.outs)
        args.add_joined(
            "--outputs",
            output_pairs,
            join_with = ",",
            map_each = _format_output_pair,
        )
    else:
        args.add("--output", ctx.outputs.outs[0])

    env = {}


    execution_requirements = {}
    if _supports_path_mapping(ctx.attr.tags):
        # Lets remote caches share identical FAR outputs across target configs.
        execution_requirements["supports-path-mapping"] = "1"

    ctx.actions.run(
        executable = ctx.executable.tool,
        outputs = ctx.outputs.outs,
        inputs = depset(transitive = [t[DefaultInfo].files for t in ctx.attr.data]),
        arguments = [args],
        mnemonic = "CompileGrmPy",
        progress_message = ctx.attr.progress_message or None,
        use_default_shell_env = True,
        env = env or None,
        execution_requirements = execution_requirements,
    )
    return [
        DefaultInfo(
            files = depset(ctx.outputs.outs),
            runfiles = ctx.runfiles(files = ctx.outputs.outs),
        ),
    ]

_compile_grm_py = rule(
    implementation = _compile_grm_py_impl,
    attrs = {
        # Match tool's cfg = "exec" so data files also staged in tool runfiles
        # share one exec-config Artifact and do not trigger target-vs-exec
        # digest collisions that disable path mapping.
        "data": attr.label_list(allow_files = True, cfg = "exec"),
        "flags": attr.string_list(),
        "out_names": attr.string_list(),
        "outs": attr.output_list(mandatory = True),
        "progress_message": attr.string(),
        "tool": attr.label(executable = True, cfg = "exec", mandatory = True),
    },
    # Emit outputs under genfiles/ for parity with native.genrule, since
    # downstream consumers may reference genfiles output paths directly.
    # buildifier: disable=output-to-genfiles
    output_to_genfiles = True,
)

def _compile_grm_py_target(
        name,
        tool,
        outs,
        data,
        genrule_flags,
        message,
        out_names = None,
        genrule_srcs = None,
        **kwds):
    """Instantiates the path-mapped rule, falling back to genrule when needed."""

    # Filter empty entries: shell evaluation ignores them as whitespace, whereas
    # ctx.actions.args() would pass them as empty positional argv elements.
    cleaned_flags = [flag for flag in (genrule_flags or []) if flag]
    if _use_genrule_fallback(cleaned_flags, kwds):
        flags_cmd = "".join([" " + flag for flag in cleaned_flags])
        if out_names:
            out_pairs = [
                "%s=$(execpath %s)" % (designator, out_file)
                for designator, out_file in zip(out_names, outs)
            ]
            output_arg = " --outputs " + ",".join(out_pairs)
        else:
            output_arg = " --output \"$@\""
        genrule_kwds = dict(kwds)
        if genrule_srcs != None:
            genrule_kwds["srcs"] = genrule_srcs
        native.genrule(
            name = name,
            tools = [tool],
            outs = outs,
            cmd = "$(execpath %s)%s%s" % (tool, flags_cmd, output_arg),
            message = message,
            **genrule_kwds,
        )
        return

    _compile_grm_py(
        name = name,
        tool = tool,
        data = data or [],
        outs = outs,
        out_names = out_names or [],
        flags = cleaned_flags,
        progress_message = message + " %{label}",
        **kwds,
    )

def _compile_grm_py_bin_target(name, src, deps, data, is_multi_target):
    """Defines a target that builds the binary from a given Pynini file.

    Args:
      name: The name of the target.
      src: The Pynini file input.
      deps: The dependencies used in the Pynini file.
      is_multi_target: True, if the Pynini generates multiple outputs.
      data: Extra data dependencies used in the Pynini file.

    Returns:
      The name of the binary target.
    """
    if not deps:
        deps = []
    if not data:
        data = []

    template_prefix = "multi_" if is_multi_target else ""
    lib_name = "_" + name + "_lib"
    py_library(
        name = lib_name,
        srcs = [src],
        deps = deps + [
            "//opengrm/pynini/export:%sgrm" % template_prefix,
        ],
        data = data,
        visibility = ["//visibility:private"],
    )

    bin_name = "_" + name + "_bin"
    py_binary(
        name = bin_name,
        srcs = [src],
        main = src,
        deps = [":" + lib_name],
        visibility = ["//visibility:private"],
    )
    return bin_name

def compile_grm_py(
        name,
        src = None,
        far_type = None,
        fst_type = None,
        far_binary_rule = None,
        deps = None,
        data = None,
        genrule_flags = [],
        out = None,
        **kwds):
    """Provides a target to convert a Pynini file into a (portable) FAR file.

    Turns a Pynini file into a FAR file with the specified FAR and FST types.

    Args:
      name: The BUILD rule name and the file prefix for the generated output.
      src: Pynini file input. Defaults to name + ".py".
      far_type: An optional string specifying the FAR format.
      fst_type: An optional string specifying the format of the FSTs in the FAR
                archive.  The type must be supported by
                @com_google_openfst//openfst/static:extensions.
      far_binary_rule: An optional string specifying the custom "far" cc_binary
                       target name to use when converting the FAR to fst_type.
      deps: A list of other grammar targets that we'll need for this grammar.
      data: Extra data dependencies used in the Pynini file.
      genrule_flags: Additional flags to be passed to the Pynini binary.
      out: Far file to be generated. If not present, then we'll use the `name`
           followed by ".far".
      **kwds: Attributes common to all BUILD rules, e.g., testonly, visibility.
    """
    src = src or (name + ".py")
    out = out or (name + ".far")
    if not out.endswith(".far"):
        fail("Output filename \"{}\" must end with \".far\".".format(out))
    bin_name = _compile_grm_py_bin_target(name, src, deps, data, False)

    # Pynini produces far_type=sttable, fst_type=vector output by default.
    convert_far = far_type or (fst_type and fst_type != "vector")
    if convert_far:
        # If converting, we need temporary names for the genrule output, so
        # the conversion output can have the final name.
        genrule_out = name + ".farconvert.tmp"
        genrule_name = name + "_sttable"
    else:
        genrule_out = out
        genrule_name = name

    _compile_grm_py_target(
        name = genrule_name,
        tool = bin_name,
        outs = [genrule_out],
        data = data,
        genrule_flags = genrule_flags,
        message = "Compiling Pynini file %s.py ==> %s in rule" % (name, genrule_out),
        genrule_srcs = data or [],
        **kwds,
    )

    if convert_far:
        convert_far_types(
            name = name,
            far_in = genrule_out,
            far_out = out,
            far_type = far_type,
            fst_type = fst_type,
            far_binary_rule = far_binary_rule,
            **kwds,
        )

def compile_multi_grm_py(
        name,
        outs,
        src = None,
        far_type = None,
        fst_type = None,
        far_binary_rule = None,
        deps = None,
        data = None,
        genrule_flags = [],
        **kwds):
    """Provides a target to convert a Pynini file into multiple (portable) FAR files.

    Turns a Pynini file into a FAR file with the specified FAR and FST types.

    Args:
      name: The BUILD rule name and the file prefix for the generated output.
      outs: A dictionary mapping designators to files, where designator
            is the designating name used in the Pynini file to refer to the
            corresponding file. The designated files must have extension ".far".
      src: Pynini file input. Defaults to name + ".py".
      far_type: An optional string specifying the FAR format.
      fst_type: An optional string specifying the format of the FSTs in the FAR
                archives.  The type must be supported by
                @com_google_openfst//openfst/static:extensions.
      far_binary_rule: An optional string specifying the custom "far" cc_binary
                       target name to use when converting the FAR to fst_type.
      deps: A list of other compile_grm rules that we'll need for this grammar.
      data: Extra data dependencies used in the Pynini file.
      genrule_flags: Additional flags to be passed to the Pynini binary.
      **kwds: Attributes common to all BUILD rules, e.g., testonly, visibility.
    """
    if not outs:
        fail("Must specify at least one mapping in `outs`.")
    src = src or (name + ".py")
    bin_name = _compile_grm_py_bin_target(name, src, deps, data, True)

    # Pynini produces far_type=sttable, fst_type=vector output by default.
    convert_far = far_type or (fst_type and fst_type != "vector")

    out_names = []
    genrule_outs = []
    farmap_outs = [] if convert_far else None
    for target_name, file_name in outs.items():
        if not file_name.endswith(".far"):
            fail("Output filename \"{}\" must end with \".far\".".format(file_name))
        if convert_far:
            # If converting, we need temporary names for the genrule output,
            # so the conversion output can have the final name.
            genrule_out = file_name + ".farconvert.tmp"
            farmap_outs.append(file_name)
        else:
            genrule_out = file_name
        out_names.append(target_name)
        genrule_outs.append(genrule_out)

    # The last rule needs to have `name` as its name. The filegroup for the
    # sttable conversion always uses that since it can only be last.
    if convert_far:
        genrule_name = name + "_sttable"
        farmap_name = name
    else:
        genrule_name = name
        farmap_name = None

    _compile_grm_py_target(
        name = genrule_name,
        tool = bin_name,
        outs = genrule_outs,
        data = data,
        genrule_flags = genrule_flags,
        message = "Compiling Pynini file %s.py into multiple FAR files in rule" % name,
        out_names = out_names,
        **kwds,
    )

    # Target names from either fst or sttable conversion that need to be bundled
    # together to create the final filegroup called `name`.
    if convert_far:
        filegroup_names = []

        # Here we are relying on the guarantee that the iteration order of the dict is the
        # same as when we iterated above.
        # https://docs.bazel.build/versions/master/skylark/lib/dict.html#modules.dict
        for target_name, genrule_out, farmap_out in zip(outs.keys(), genrule_outs, farmap_outs):
            filegroup_name = farmap_name + "_" + target_name
            filegroup_names.append(filegroup_name)
            convert_far_types(
                name = filegroup_name,
                far_in = genrule_out,
                far_out = farmap_out,
                far_type = far_type,
                fst_type = fst_type,
                far_binary_rule = far_binary_rule,
                **kwds,
            )
        native.filegroup(
            name = name,
            srcs = filegroup_names,
            **kwds,
        )

