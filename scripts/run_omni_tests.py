"""Integration tests for the ccap omniscient debugger (ccap omni).

Runs ccap on test-omni fixtures and selected existing test-d programs, verifies
the generated viewer bundles, and uses Node + omni/model.js to check recorded
line order, frames, variable values/history, backward state lookup, output
captures, and exit finalization.
"""

import os
import shutil
import subprocess
import sys
import tempfile

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_OMNI_DIR = os.path.join(_ROOT, "omni")
_TEST_OMNI_DIR = os.path.join(_ROOT, "test-omni")
_TEST_D_DIR = os.path.join(_ROOT, "test-d")
_VERIFY_JS = os.path.join(_ROOT, "scripts", "omni_verify.js")


def find_ccap():
    names = ["ccap.exe", "ccap"]
    dirs = [
        os.path.join(_ROOT, "build", "Release"),
        os.path.join(_ROOT, "build"),
        os.path.join(_ROOT, "build-msvc", "Release"),
        _ROOT,
    ]
    for d in dirs:
        for name in names:
            p = os.path.join(d, name)
            if os.path.isfile(p):
                return p
    return os.path.join(_ROOT, "build", "ccap.exe")


def find_node():
    candidates = []
    if os.environ.get("NODE"):
        candidates.append(os.environ["NODE"])
    which = shutil.which("node")
    if which:
        candidates.append(which)
    for base in [os.environ.get("ProgramFiles"), os.environ.get("ProgramFiles(x86)")]:
        if base:
            candidates.append(os.path.join(base, "nodejs", "node.exe"))
    seen = set()
    for exe in candidates:
        if not exe or exe in seen or not os.path.isfile(exe):
            continue
        seen.add(exe)
        try:
            res = subprocess.run([exe, "--version"], capture_output=True,
                                 text=True, timeout=10)
        except Exception:
            continue
        if res.returncode == 0 and res.stdout.strip():
            return exe
    raise SystemExit("a working node executable is required to run omni viewer model tests "
                     "(set NODE to override)")


ccap_exe = os.environ.get("CCAP") or find_ccap()
if not os.path.isfile(ccap_exe):
    raise SystemExit("ccap executable not found at %s" % ccap_exe)
node_exe = find_node()

temp_root = tempfile.mkdtemp(prefix="ccap-omni-tests-")
base_env = dict(os.environ, CCAPROOT=_ROOT)

passed = []
failed = []


def check(cond, msg):
    if not cond:
        raise AssertionError(msg)


def run(cmd, cwd=None, env=None, timeout=60):
    return subprocess.run(
        cmd,
        cwd=cwd or temp_root,
        env=env or base_env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
    )


def check_bundle(outdir, expect_events=True):
    for name in ["index.html", "style.css", "model.js", "app.js", "meta.js"]:
        p = os.path.join(outdir, name)
        check(os.path.isfile(p), "missing viewer file: %s" % name)
        check(os.path.getsize(p) > 0, "empty viewer file: %s" % name)
    if expect_events:
        p = os.path.join(outdir, "events.js")
        check(os.path.isfile(p), "missing events.js")
        check(os.path.getsize(p) > 0, "empty events.js")
    # Assets must match the source files so stale bundles are caught.
    for name in ["index.html", "style.css", "model.js", "app.js"]:
        with open(os.path.join(_OMNI_DIR, name), "rb") as f:
            src = f.read()
        with open(os.path.join(outdir, name), "rb") as f:
            dst = f.read()
        check(src == dst, "viewer asset mismatch: %s" % name)
    html = open(os.path.join(outdir, "index.html"), encoding="utf-8").read()
    for script in ["meta.js", "events.js", "model.js", "app.js"]:
        check(script in html, "index.html does not load %s" % script)


def run_omni(case_name, source, outdir=None, case="generic", extra_args=None,
             expected_exit=None, expected_stdout=None, expect_events=True,
             use_default_outdir=False):
    if use_default_outdir:
        # cwd=temp_root; default outdir is <source stem>.omni in cwd
        stem = os.path.splitext(os.path.basename(source))[0]
        outdir = os.path.join(temp_root, stem + ".omni")
    else:
        outdir = outdir or os.path.join(temp_root, "out-" + case_name)
    cmd = [ccap_exe, "-omni-no-open"]
    if not use_default_outdir:
        cmd += ["-omni-out", outdir]
    cmd += ["-I", _TEST_D_DIR]
    if extra_args:
        cmd += extra_args
    cmd += ["omni", source]
    res = run(cmd)
    expected_rc = expected_exit if expected_exit is not None else 0
    check(res.returncode == expected_rc,
          "%s: exit code %d != expected %d\nstderr:\n%s" %
          (case_name, res.returncode, expected_rc, res.stderr))
    if expected_stdout is not None:
        got = res.stdout.replace("\r\n", "\n")
        check(got == expected_stdout,
              "%s: program stdout mismatch:\nexpected %r\ngot %r" %
              (case_name, expected_stdout, got))
    if expected_exit is not None:
        check("Omni trace written to" in res.stderr,
              "%s: missing 'Omni trace written to' message" % case_name)
    if expect_events:
        check_bundle(outdir, expect_events=True)
    env = dict(base_env)
    env["OMNI_EXPECT_EXIT"] = str(expected_rc)
    if expected_stdout is not None:
        exp_path = os.path.join(temp_root, "expected-%s.stdout" % case_name)
        with open(exp_path, "w", encoding="utf-8", newline="\n") as f:
            f.write(expected_stdout)
        env["OMNI_EXPECT_STDOUT_FILE"] = exp_path
    v = run([node_exe, _VERIFY_JS, outdir, case], cwd=_ROOT, env=env)
    check(v.returncode == 0,
          "%s: model verification failed:\n%s\n%s" %
          (case_name, v.stdout, v.stderr))
    return outdir, res


def run_existing_case(case_name, rel_source):
    src = os.path.join(_TEST_D_DIR, rel_source)
    plain = run([ccap_exe, "-I", _TEST_D_DIR, "run", src])
    check(plain.returncode == 0, "%s: plain run failed (exit %d): %s" %
          (case_name, plain.returncode, plain.stderr))
    expected_stdout = plain.stdout.replace("\r\n", "\n")
    outdir = os.path.join(temp_root, "out-" + case_name)
    cmd = [ccap_exe, "-omni-no-open", "-omni-out", outdir,
           "-I", _TEST_D_DIR, "omni", src]
    res = run(cmd)
    check(res.returncode == plain.returncode,
          "%s: omni exit %d != plain exit %d\n%s" %
          (case_name, res.returncode, plain.returncode, res.stderr))
    got = res.stdout.replace("\r\n", "\n")
    check(got == expected_stdout,
          "%s: omni stdout differs from plain run:\nplain %r\nomni  %r" %
          (case_name, expected_stdout, got))
    check_bundle(outdir)
    env = dict(base_env)
    env["OMNI_EXPECT_EXIT"] = str(plain.returncode)
    exp_path = os.path.join(temp_root, "expected-%s.stdout" % case_name)
    with open(exp_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(expected_stdout)
    env["OMNI_EXPECT_STDOUT_FILE"] = exp_path
    v = run([node_exe, _VERIFY_JS, outdir, "generic"], cwd=_ROOT, env=env)
    check(v.returncode == 0,
          "%s: model verification failed:\n%s\n%s" %
          (case_name, v.stdout, v.stderr))


def test(name, fn):
    try:
        fn()
        passed.append(name)
        print("[+] omni/%s: PASSED" % name)
    except Exception as e:
        failed.append((name, str(e)))
        print("[-] omni/%s: FAILED: %s" % (name, e))


def case_basic():
    run_omni("basic", os.path.join(_TEST_OMNI_DIR, "basic.ccap"),
             case="basic",
             expected_stdout="i=0 total=0\ni=1 total=1\ni=2 total=3\n",
             use_default_outdir=True)


def case_recursion():
    run_omni("recursion", os.path.join(_TEST_OMNI_DIR, "recursion.ccap"),
             outdir=os.path.join(temp_root, "nested", "omni-recursion"),
             case="recursion",
             expected_stdout="r=6\n")


def case_exit_code():
    run_omni("exit_code", os.path.join(_TEST_OMNI_DIR, "exit_code.ccap"),
             case="exit",
             expected_exit=7,
             expected_stdout="leaving with 7\n")


def case_assert_fail():
    outdir, res = run_omni(
        "assert_fail", os.path.join(_TEST_OMNI_DIR, "assert_fail.ccap"),
        case="assert_fail", expected_exit=1,
        expected_stdout="before fail x=4\n")
    check("Assertion failed" in res.stderr,
          "assert_fail: real stderr missing Assertion failed")


def case_defer_contracts():
    run_existing_case("defer", "061_test_defer.ccap")
    run_existing_case("contracts", "102_test_contracts.ccap")


def case_literate():
    run_existing_case("literate", "077_literate_betterc.ccap.md")


def case_recursion_and_nested():
    run_existing_case("nested_fn", "086_test_nested_functions.ccap")


for test_name, fn in [
    ("basic", case_basic),
    ("recursion", case_recursion),
    ("exit_code", case_exit_code),
    ("assert_fail", case_assert_fail),
    ("defer_contracts", case_defer_contracts),
    ("literate", case_literate),
    ("recursion_and_nested", case_recursion_and_nested),
]:
    test(test_name, fn)

print("\n==============================")
print("OMNI TOTAL: %d | PASSED: %d | FAILED: %d" %
      (len(passed) + len(failed), len(passed), len(failed)))
print("==============================")
if failed:
    print("Failed omni tests:")
    for name, err in failed:
        print(" - %s: %s" % (name, err))
    sys.exit(1)
print("All omni tests verified successfully!")
shutil.rmtree(temp_root, ignore_errors=True)
