import os
import shutil
import subprocess
import sys
import tempfile

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_LLVM_TESTS_DIR = os.path.join(_ROOT, "test-llvm")
_ERRORS_DIR = os.path.join(_LLVM_TESTS_DIR, "errors")
_INTEROP_DIR = os.path.join(_LLVM_TESTS_DIR, "interop")


def _find_ccap_llvm():
    names = ["ccap-llvm.exe", "ccap-llvm"]
    dirs = [
        os.path.join(_ROOT, "build"),
        os.path.join(_ROOT, "build", "Release"),
        os.path.join(_ROOT, "build-msvc", "Release"),
        _ROOT,
    ]
    env = os.environ.get("CCAP_LLVM")
    if env:
        return env
    for d in dirs:
        for name in names:
            p = os.path.join(d, name)
            if os.path.isfile(p):
                return p
    return os.path.join(_ROOT, "build", "ccap-llvm.exe")


def _find_ccap():
    env = os.environ.get("CCAP")
    if env:
        return env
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


def _find_tool(name):
    found = shutil.which(name)
    if found:
        return found
    candidates = []
    if os.name == "nt":
        candidates += [
            os.path.join("C:\\msys64\\ucrt64\\bin", name + ".exe"),
            os.path.join("C:\\msys64\\usr\\bin", name + ".exe"),
        ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    raise SystemExit("required LLVM tool not found: " + name)


def _normalize_output(text):
    text = text.replace("\r\n", "\n")
    lines = [line.rstrip() for line in text.split("\n")]
    lines = [line for line in lines if "warning:" not in line]
    while lines and lines[-1] == "":
        lines.pop()
    return "\n".join(lines)


def _run(cmd, cwd, env, timeout=30):
    return subprocess.run(cmd, capture_output=True, text=True,
                          encoding="utf-8", errors="replace",
                          cwd=cwd, env=env, timeout=timeout)


def _read_optional(path):
    if not os.path.isfile(path):
        return None
    with open(path, "r", encoding="utf-8-sig") as f:
        return _normalize_output(f.read())


ccap_llvm = _find_ccap_llvm()
ccap_native = _find_ccap()
llvm_as = _find_tool("llvm-as")
llc = _find_tool("llc")
clang = _find_tool("clang")

missing = [p for p in (ccap_llvm, ccap_native) if not os.path.isfile(p)]
if missing:
    raise SystemExit("compiler executable not found: " + ", ".join(missing))

if os.name == "nt":
    _tool_dirs = [
        os.path.dirname(llvm_as), os.path.dirname(llc), os.path.dirname(clang)
    ]
    _path = os.environ.get("PATH", "")
    for d in _tool_dirs:
        if d and d not in _path:
            _path = d + os.pathsep + _path
    os.environ["PATH"] = _path

scratch = tempfile.mkdtemp(prefix="ccap-llvm-tests-")
test_env = dict(os.environ, CCAPROOT=_ROOT)
extra_link = ["-lmsvcrt-os"] if os.name == "nt" else []


def run_positive_tests():
    tests = sorted(f for f in os.listdir(_LLVM_TESTS_DIR)
                   if f.endswith(".ccap") or f.endswith(".ccap.md"))
    passed = 0
    failed = []
    for name in tests:
        test = name[:-5] if name.endswith(".ccap") else name[:-8]
        src = os.path.join(_LLVM_TESTS_DIR, name)
        ll = os.path.join(scratch, test + ".ll")
        bc = os.path.join(scratch, test + ".bc")
        obj = os.path.join(scratch, test + ".obj")
        exe = os.path.join(scratch, test + ".exe")

        r = _run([ccap_llvm, "-o", ll, src], scratch, test_env)
        if r.returncode != 0:
            failed.append((test, "compile", r.stderr.strip()))
            print(f"[-] {test}: compile failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([llvm_as, ll, "-o", bc], scratch, test_env)
        if r.returncode != 0:
            failed.append((test, "llvm-as", r.stderr.strip()))
            print(f"[-] {test}: llvm-as failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([llc, "-filetype=obj", ll, "-o", obj], scratch, test_env)
        if r.returncode != 0:
            failed.append((test, "llc", r.stderr.strip()))
            print(f"[-] {test}: llc failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([clang, obj, "-o", exe] + extra_link, scratch, test_env)
        if r.returncode != 0:
            failed.append((test, "clang", r.stderr.strip()))
            print(f"[-] {test}: link failed: {r.stderr.strip()[:300]}")
            continue

        expected_override = _read_optional(
            os.path.join(_LLVM_TESTS_DIR, test + ".expect"))
        if expected_override is not None:
            exp_rc = 0
            exp_out = expected_override
        else:
            try:
                native = _run([ccap_native, "run", src], scratch, test_env,
                              timeout=10)
            except subprocess.TimeoutExpired:
                failed.append((test, "native-timeout", ""))
                print(f"[-] {test}: native ccap run timed out")
                continue
            if native.returncode < 0:
                failed.append((test, "native-compile", native.stderr.strip()))
                print(f"[-] {test}: native compile failed: {native.stderr.strip()[:300]}")
                continue
            exp_rc = native.returncode
            exp_out = _normalize_output(native.stdout)

        try:
            llvm_run = _run([exe], scratch, test_env, timeout=10)
        except subprocess.TimeoutExpired:
            failed.append((test, "llvm-timeout", ""))
            print(f"[-] {test}: LLVM executable timed out")
            continue

        got_out = _normalize_output(llvm_run.stdout)
        if llvm_run.returncode != exp_rc:
            failed.append((test, "exit", f"llvm={llvm_run.returncode} expected={exp_rc}"))
            print(f"[-] {test}: exit code mismatch: LLVM {llvm_run.returncode}, expected {exp_rc}")
            continue
        if got_out != exp_out:
            failed.append((test, "stdout", got_out))
            print(f"[-] {test}: stdout mismatch")
            print("--- expected ---")
            print(exp_out)
            print("--- actual (LLVM) ---")
            print(got_out)
            continue
        passed += 1
        print(f"[+] {test}")
    return passed, failed


def run_interop_tests():
    passed = 0
    failed = []
    if not os.path.isdir(_INTEROP_DIR):
        return passed, failed
    tests = sorted(f for f in os.listdir(_INTEROP_DIR)
                   if f.endswith(".ccap"))
    clang_target = (["--target=x86_64-w64-windows-gnu"]
                    if os.name == "nt" else [])
    for name in tests:
        test = name[:-5]
        src = os.path.join(_INTEROP_DIR, name)
        csrc = os.path.join(_INTEROP_DIR, test + ".c")
        label = "interop/" + test
        if not os.path.isfile(csrc):
            failed.append((label, "missing-c", csrc))
            print(f"[-] {label}: missing C helper {csrc}")
            continue
        ll = os.path.join(scratch, "interop_" + test + ".ll")
        bc = os.path.join(scratch, "interop_" + test + ".bc")
        obj = os.path.join(scratch, "interop_" + test + ".obj")
        cobj = os.path.join(scratch, "interop_" + test + "_c.obj")
        exe = os.path.join(scratch, "interop_" + test + ".exe")

        r = _run([ccap_llvm, "-o", ll, src], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "compile", r.stderr.strip()))
            print(f"[-] {label}: compile failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([llvm_as, ll, "-o", bc], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "llvm-as", r.stderr.strip()))
            print(f"[-] {label}: llvm-as failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([llc, "-filetype=obj", ll, "-o", obj], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "llc", r.stderr.strip()))
            print(f"[-] {label}: llc failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([clang] + clang_target + ["-c", csrc, "-o", cobj],
                 scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "clang-c", r.stderr.strip()))
            print(f"[-] {label}: C helper compile failed: {r.stderr.strip()[:300]}")
            continue

        r = _run([clang] + clang_target + [obj, cobj, "-o", exe]
                 + extra_link, scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "clang-link", r.stderr.strip()))
            print(f"[-] {label}: link failed: {r.stderr.strip()[:300]}")
            continue

        try:
            run = _run([exe], scratch, test_env, timeout=10)
        except subprocess.TimeoutExpired:
            failed.append((label, "timeout", ""))
            print(f"[-] {label}: executable timed out")
            continue

        exp_out = _read_optional(os.path.join(_INTEROP_DIR, test + ".expect"))
        if run.returncode != 0:
            failed.append((label, "exit", f"rc={run.returncode}"))
            print(f"[-] {label}: exit code {run.returncode}")
            print(run.stderr.strip()[:300])
            continue
        got_out = _normalize_output(run.stdout)
        if exp_out is not None and got_out != exp_out:
            failed.append((label, "stdout", got_out))
            print(f"[-] {label}: stdout mismatch")
            print("--- expected ---")
            print(exp_out)
            print("--- actual ---")
            print(got_out)
            continue
        passed += 1
        print(f"[+] {label}")
    return passed, failed


def run_error_tests():
    passed = 0
    failed = []
    if not os.path.isdir(_ERRORS_DIR):
        return passed, failed
    tests = sorted(f for f in os.listdir(_ERRORS_DIR)
                   if f.endswith(".ccap") or f.endswith(".ccap.md"))
    for name in tests:
        test = name[:-5] if name.endswith(".ccap") else name[:-8]
        src = os.path.join(_ERRORS_DIR, name)
        expect_file = os.path.join(_ERRORS_DIR, test + ".expect-error")
        expected = ""
        if os.path.isfile(expect_file):
            with open(expect_file, "r", encoding="utf-8-sig") as f:
                expected = f.read().strip()
        ll = os.path.join(scratch, "err_" + test + ".ll")
        r = _run([ccap_llvm, "-o", ll, src], scratch, test_env)
        output = (r.stdout or "") + (r.stderr or "")
        if r.returncode == 0:
            failed.append((test, "expected-error", "compiled successfully"))
            print(f"[-] errors/{test}: expected compile error, got success")
        elif expected and expected not in output:
            failed.append((test, "message", output.strip()))
            print(f"[-] errors/{test}: missing error text: {expected}")
            print(output.strip()[:300])
        else:
            passed += 1
            print(f"[+] errors/{test}")
    return passed, failed


def run_cli_checks():
    passed = 0
    failed = []
    basic = os.path.join(_LLVM_TESTS_DIR, "basic.ccap")

    checks = [
        ("cli/run", [ccap_llvm, "run", basic], "run is not supported"),
        ("cli/omni", [ccap_llvm, "omni", basic], "omni debugger is not supported"),
    ]
    for name, cmd, expected in checks:
        r = _run(cmd, scratch, test_env)
        output = (r.stdout or "") + (r.stderr or "")
        if r.returncode == 0 or expected not in output:
            failed.append((name, "cli", output.strip()))
            print(f"[-] {name}: expected error containing: {expected}")
            print(output.strip()[:300])
        else:
            passed += 1
            print(f"[+] {name}")
    return passed, failed


def run_debug_checks():
    passed = 0
    failed = []
    markers = ["!llvm.dbg.cu", "!DICompileUnit", "!DISubprogram",
               "!DILocation", "!dbg !"]
    for test in ("basic.ccap", "advanced.ccap"):
        label = "debug/" + test[:-5]
        src = os.path.join(_LLVM_TESTS_DIR, test)
        ll = os.path.join(scratch, "dbg_" + test[:-5] + ".ll")
        bc = os.path.join(scratch, "dbg_" + test[:-5] + ".bc")
        obj = os.path.join(scratch, "dbg_" + test[:-5] + ".obj")
        exe = os.path.join(scratch, "dbg_" + test[:-5] + ".exe")

        r = _run([ccap_llvm, "-g", "-o", ll, src], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "compile", r.stderr.strip()))
            print(f"[-] {label}: -g compile failed: {r.stderr.strip()[:300]}")
            continue
        with open(ll, "r", encoding="utf-8", errors="replace") as f:
            ir = f.read()
        missing = [m for m in markers if m not in ir]
        if missing:
            failed.append((label, "metadata", ",".join(missing)))
            print(f"[-] {label}: missing debug metadata: {', '.join(missing)}")
            continue
        r = _run([llvm_as, ll, "-o", bc], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "llvm-as", r.stderr.strip()))
            print(f"[-] {label}: llvm-as failed: {r.stderr.strip()[:300]}")
            continue
        r = _run([llc, "-filetype=obj", ll, "-o", obj], scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "llc", r.stderr.strip()))
            print(f"[-] {label}: llc failed: {r.stderr.strip()[:300]}")
            continue
        r = _run([clang, obj, "-o", exe] + extra_link, scratch, test_env)
        if r.returncode != 0:
            failed.append((label, "clang", r.stderr.strip()))
            print(f"[-] {label}: link failed: {r.stderr.strip()[:300]}")
            continue
        native = _run([ccap_native, "run", src], scratch, test_env, timeout=10)
        run = _run([exe], scratch, test_env, timeout=10)
        if run.returncode != native.returncode:
            failed.append((label, "exit",
                           f"llvm={run.returncode} native={native.returncode}"))
            print(f"[-] {label}: exit code mismatch")
            continue
        if _normalize_output(run.stdout) != _normalize_output(native.stdout):
            failed.append((label, "stdout", run.stdout))
            print(f"[-] {label}: stdout mismatch")
            continue
        passed += 1
        print(f"[+] {label}")
    return passed, failed


def main():
    if not os.path.isdir(_LLVM_TESTS_DIR):
        raise SystemExit("test-llvm directory not found")

    p1, f1 = run_positive_tests()
    p2, f2 = run_error_tests()
    p3, f3 = run_cli_checks()
    p4, f4 = run_interop_tests()
    p5, f5 = run_debug_checks()
    passed = p1 + p2 + p3 + p4 + p5
    failed = f1 + f2 + f3 + f4 + f5
    print(f"\nLLVM target tests: {passed} passed, {len(failed)} failed")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
