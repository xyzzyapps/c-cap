/* Node verification for ccap omni trace bundles produced by run_omni_tests.py. */
'use strict';

var fs = require('fs');
var path = require('path');
var vm = require('vm');

function fail(msg) {
  throw new Error(msg);
}

function assert(cond, msg) {
  if (!cond) fail(msg);
}

function loadModel(dir) {
  var ctx = { window: {} };
  vm.createContext(ctx);
  var metaPath = path.join(dir, 'meta.js');
  var eventsPath = path.join(dir, 'events.js');
  vm.runInContext(fs.readFileSync(metaPath, 'utf8'), ctx, { filename: metaPath });
  vm.runInContext(fs.readFileSync(eventsPath, 'utf8'), ctx, { filename: eventsPath });
  var modelPath = path.join(__dirname, '..', 'omni', 'model.js');
  var api = require(modelPath);
  assert(ctx.window.__CCAP_OMNI_META__, 'meta.js did not define __CCAP_OMNI_META__');
  assert(Array.isArray(ctx.window.__CCAP_OMNI_EVENTS__), 'events.js did not define __CCAP_OMNI_EVENTS__');
  return api.buildModel(ctx.window.__CCAP_OMNI_META__, ctx.window.__CCAP_OMNI_EVENTS__,
                        ctx.window.__CCAP_OMNI_EXIT__);
}

function lineEvents(model) {
  return model.steps.filter(function (s) { return s.kind === 'line'; });
}

function lineNumbers(model) {
  return lineEvents(model).map(function (s) { return s.site.line; });
}

function lineSteps(model, line) {
  return model.steps.filter(function (s) {
    return s.kind === 'line' && s.site && s.site.line === line;
  });
}

function stackNames(model, stepIndex) {
  return model.getStack(stepIndex).map(function (f) {
    return model.functions[f.fn].name;
  });
}

function varsByName(model, stepIndex, frameId) {
  var out = {};
  var vars = model.getFrameVars(stepIndex, frameId);
  for (var i = 0; i < vars.length; i++) out[vars[i].name] = vars[i];
  return out;
}

function checkStreams(model, opts) {
  opts = opts || {};
  var last = model.steps.length - 1;
  var stdout = model.getOutputText(last, 'stdout');
  var stderr = model.getOutputText(last, 'stderr');
  if (opts.stdout !== undefined) {
    assert(stdout === opts.stdout,
      'stdout mismatch:\n expected ' + JSON.stringify(opts.stdout) + '\n got      ' + JSON.stringify(stdout));
  }
  if (opts.stderr !== undefined) {
    assert(stderr === opts.stderr,
      'stderr mismatch:\n expected ' + JSON.stringify(opts.stderr) + '\n got      ' + JSON.stringify(stderr));
  }
  return { stdout: stdout, stderr: stderr };
}

function readExpect(pathValue) {
  if (!pathValue || !fs.existsSync(pathValue)) return undefined;
  return fs.readFileSync(pathValue, 'utf8').replace(/\r\n/g, '\n');
}

function verifyBasic(model) {
  assert(model.exitCode === 0, 'basic: exit code expected 0, got ' + model.exitCode);
  assert(model.steps.length === 24, 'basic: expected 24 steps, got ' + model.steps.length);
  var expectedLines = [16, 17, 18, 19, 20, 21, 11, 12, 22,
                       20, 21, 11, 12, 22, 20, 21, 11, 12, 22, 20, 24];
  var actualLines = lineNumbers(model);
  assert(JSON.stringify(actualLines) === JSON.stringify(expectedLines),
    'basic: line sequence mismatch: ' + JSON.stringify(actualLines));

  var mainFrame = model.getStack(0)[0].frameId;
  var v0 = varsByName(model, 0, mainFrame);
  assert(v0.total && v0.total.value === '0', 'basic: total at step 0 expected 0');

  var v1 = varsByName(model, 1, mainFrame);
  assert(v1.p && v1.p.value === '{x: 3, y: 4}', 'basic: struct value expected {x: 3, y: 4}, got ' + (v1.p && v1.p.value));

  var v2 = varsByName(model, 2, mainFrame);
  assert(v2.nums && v2.nums.value === '[10, 20, 30]', 'basic: array value expected [10, 20, 30], got ' + (v2.nums && v2.nums.value));

  var v3 = varsByName(model, 3, mainFrame);
  assert(v3.letter && v3.letter.value === "'A' (65)", 'basic: char value expected A (65), got ' + (v3.letter && v3.letter.value));

  var iVar = null;
  var firstVars = model.getFrameVars(4, mainFrame);
  for (var i = 0; i < firstVars.length; i++) if (firstVars[i].name === 'i') iVar = firstVars[i];
  assert(iVar, 'basic: loop variable i not found at step 4');
  var iHistory = model.getVarHistory(mainFrame, iVar.id);
  assert(iHistory.length >= 4, 'basic: expected at least 4 i history entries');
  assert(model.formatValue(iVar.id, iHistory[0].hex) === '0', 'basic: i first value expected 0');
  assert(model.formatValue(iVar.id, iHistory[iHistory.length - 1].hex) === '3', 'basic: i final value expected 3');
  assert(model.getValueHex(mainFrame, iVar.id, 10) === '01000000', 'basic: i at step 10 expected 1');
  assert(model.getValueHex(mainFrame, iVar.id, 4) === '00000000', 'basic: i at step 4 expected 0');

  // Call stack + caller frame inspection while paused inside add().
  assert(JSON.stringify(stackNames(model, 6)) === JSON.stringify(['main', 'add']), 'basic: call stack inside add() wrong');
  var callerFrameId = model.getStack(6)[0].frameId;
  var callerVars = varsByName(model, 6, callerFrameId);
  assert(callerVars.total && callerVars.total.value === '0', 'basic: caller total expected 0 inside first add()');
  assert(callerVars.i && callerVars.i.value === '0', 'basic: caller i expected 0 inside first add()');
  var addVars = varsByName(model, 6, model.getStack(6)[1].frameId);
  assert(addVars.sum && addVars.sum.value === '0', 'basic: add sum expected 0 at first call');
  assert(JSON.stringify(stackNames(model, 8)) === JSON.stringify(['main']), 'basic: stack after add() should be main only');

  // Output interleaving and stepping back.
  assert(model.steps[9].kind === 'out' && model.steps[9].stream === 'stdout', 'basic: step 9 should be stdout');
  assert(model.steps[9].text === 'i=0 total=0\n', 'basic: step 9 output text wrong');
  assert(JSON.stringify(model.collectOutput(8, 'all')) === '[]', 'basic: no output should be visible before step 9');
  assert(model.getOutputText(9, 'stdout') === 'i=0 total=0\n', 'basic: output at step 9 wrong');
  assert(model.getOutputText(model.steps.length - 1, 'stdout') ===
         'i=0 total=0\ni=1 total=1\ni=2 total=3\n', 'basic: full stdout wrong');
  assert(model.getOutputText(model.steps.length - 1, 'stderr') === '', 'basic: stderr should be empty');

  // Step back into history: total at return line 24 and at earlier line 22.
  var vBefore = varsByName(model, 8, mainFrame);
  assert(vBefore.total && vBefore.total.value === '0', 'basic: total at first line 22 expected 0');
  var vLast = varsByName(model, 23, mainFrame);
  assert(vLast.total && vLast.total.value === '3', 'basic: total at return expected 3');
  assert(varsByName(model, 23, mainFrame).i === undefined, 'basic: i should be out of scope after loop');
  var totalId = vLast.total.id;
  var totalHist = model.getVarHistory(mainFrame, totalId);
  assert(totalHist.length >= 3, 'basic: total history too short');
  assert(model.formatValue(totalId, totalHist[totalHist.length - 1].hex) === '3', 'basic: total history final value wrong');

  // Changed flags and state-at-step lookup.
  var changedI = varsByName(model, 10, mainFrame).i;
  assert(changedI && changedI.changed === true, 'basic: i should be marked changed at step 10');
  assert(model.stepsByLine['0:22'].length === 3, 'basic: line 22 should have 3 line events');

  checkStreams(model, { stdout: 'i=0 total=0\ni=1 total=1\ni=2 total=3\n', stderr: '' });
}

function verifyRecursion(model) {
  assert(model.exitCode === 0, 'recursion: exit code expected 0, got ' + model.exitCode);
  var names = model.frames.map(function (f) { return model.functions[f.fn].name; });
  assert(names.join(',') === 'main,fact,fact,fact', 'recursion: frames expected main,fact,fact,fact; got ' + names.join(','));
  var maxDepth = 0;
  var depthStep = -1;
  for (var i = 0; i < model.steps.length; i++) {
    var d = model.getStack(i).length;
    if (d > maxDepth) { maxDepth = d; depthStep = i; }
  }
  assert(maxDepth === 4, 'recursion: max stack depth expected 4, got ' + maxDepth);
  assert(JSON.stringify(stackNames(model, depthStep)) === JSON.stringify(['main', 'fact', 'fact', 'fact']),
    'recursion: deepest stack names wrong');
  var deepest = model.getStack(depthStep);
  var nVars = varsByName(model, depthStep, deepest[deepest.length - 1].frameId);
  assert(nVars.n && nVars.n.value === '1', 'recursion: deepest n expected 1, got ' + (nVars.n && nVars.n.value));
  var n2Vars = varsByName(model, depthStep, deepest[1].frameId);
  assert(n2Vars.n && n2Vars.n.value === '3', 'recursion: outer fact n expected 3, got ' + (n2Vars.n && n2Vars.n.value));

  var mainLine = lineSteps(model, 13);
  assert(mainLine.length === 1, 'recursion: expected one line 13 event');
  var mainVars = varsByName(model, mainLine[0].index, deepest[0].frameId);
  assert(mainVars.r && mainVars.r.value === '6', 'recursion: r expected 6, got ' + (mainVars.r && mainVars.r.value));
  checkStreams(model, { stdout: 'r=6\n', stderr: '' });
}

function verifyExitCode(model) {
  assert(model.exitCode === 7, 'exit_code: expected exit code 7, got ' + model.exitCode);
  assert(lineEvents(model).length >= 2, 'exit_code: expected at least 2 line events');
  checkStreams(model, { stdout: 'leaving with 7\n', stderr: '' });
}

function verifyAssertFail(model) {
  assert(model.exitCode === 1, 'assert_fail: expected exit code 1, got ' + model.exitCode);
  var stderr = model.getOutputText(model.steps.length - 1, 'stderr');
  assert(stderr.indexOf('Assertion failed: x must be five') >= 0,
    'assert_fail: stderr missing assertion message: ' + JSON.stringify(stderr));
  assert(stderr.indexOf('test-omni/assert_fail.ccap:8') >= 0 || stderr.indexOf('assert_fail.ccap:8') >= 0,
    'assert_fail: stderr missing source location: ' + JSON.stringify(stderr));
  var stdout = model.getOutputText(model.steps.length - 1, 'stdout');
  assert(stdout === 'before fail x=4\n', 'assert_fail: stdout wrong: ' + JSON.stringify(stdout));
  assert(stdout.indexOf('after fail') < 0, 'assert_fail: stdout should not contain line after failed assert');
  assert(model.steps[model.steps.length - 1].kind === 'out', 'assert_fail: last step should be stderr output');
  assert(model.steps[model.steps.length - 1].stream === 'stderr', 'assert_fail: last step should be stderr');
}

function verifyGeneric(model, env) {
  assert(model.steps.length > 0, 'generic: no steps recorded');
  assert(lineEvents(model).length > 0, 'generic: no line events recorded');
  var expectExit = env.OMNI_EXPECT_EXIT;
  if (expectExit !== undefined) {
    assert(model.exitCode === parseInt(expectExit, 10),
      'generic: expected exit ' + expectExit + ', got ' + model.exitCode);
  }
  var expOut = readExpect(env.OMNI_EXPECT_STDOUT_FILE);
  if (expOut !== undefined) {
    var last = model.steps.length - 1;
    var actual = model.getOutputText(last, 'stdout');
    assert(actual === expOut,
      'generic: stdout mismatch:\n expected ' + JSON.stringify(expOut) + '\n got      ' + JSON.stringify(actual));
  }
  var expErr = readExpect(env.OMNI_EXPECT_STDERR_FILE);
  if (expErr !== undefined) {
    var actualErr = model.getOutputText(model.steps.length - 1, 'stderr');
    assert(actualErr.indexOf(expErr) >= 0 || expErr.indexOf(actualErr) >= 0 || actualErr === expErr,
      'generic: stderr mismatch: ' + JSON.stringify(actualErr));
  }
}

function main() {
  var dir = process.argv[2];
  var testCase = process.argv[3] || 'generic';
  if (!dir) fail('usage: omni_verify.js <trace-dir> <case>');
  var model = loadModel(dir);
  if (testCase === 'basic') verifyBasic(model);
  else if (testCase === 'recursion') verifyRecursion(model);
  else if (testCase === 'exit') verifyExitCode(model);
  else if (testCase === 'assert_fail') verifyAssertFail(model);
  else if (testCase === 'generic') verifyGeneric(model, process.env);
  else fail('unknown test case: ' + testCase);
  console.log('[+] ' + testCase + ': model checks passed (' + model.steps.length + ' steps, exit ' + model.exitCode + ')');
}

try {
  main();
} catch (e) {
  console.error('[-] omni verification failed: ' + (e && e.stack ? e.stack : e));
  process.exit(1);
}
