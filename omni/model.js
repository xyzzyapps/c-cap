/* Ĉ omniscient debugger: trace model.
 *
 * Pure data/reconstruction layer shared by the browser viewer and Node tests.
 * It builds an execution timeline from meta.js + events.js, tracks per-frame
 * variable histories (ODB-style history lists), reconstructs state at any step,
 * formats typed values, and answers state-at-time queries.
 */
(function (global) {
  'use strict';

  function toBytes(hex) {
    if (!hex) return new Uint8Array(0);
    if (hex.length % 2) hex = hex.slice(0, hex.length - 1);
    var out = new Uint8Array(hex.length / 2);
    for (var i = 0; i < out.length; i++) {
      var b = parseInt(hex.substr(i * 2, 2), 16);
      out[i] = isNaN(b) ? 0 : b;
    }
    return out;
  }

  function bytesToHex(bytes) {
    var s = '';
    for (var i = 0; i < bytes.length; i++) {
      s += ('0' + bytes[i].toString(16)).slice(-2);
    }
    return s;
  }

  function bigToLeHex(v, size) {
    var out = '';
    for (var i = 0; i < size; i++) {
      out += ('0' + Number(v & 0xffn).toString(16)).slice(-2);
      v >>= 8n;
    }
    return out;
  }

  function parseBigIntText(text) {
    var t = String(text).trim();
    if (!t) throw new Error('value is empty');
    if (/^[+-]?0[xX][0-9a-fA-F]+$/.test(t)) {
      var neg = t.charAt(0) === '-';
      var body = t.replace(/^[+-]/, '');
      var v = BigInt(body);
      return neg ? -v : v;
    }
    if (/^[+-]?\d+$/.test(t)) return BigInt(t);
    throw new Error('expected an integer');
  }

  function encodeIntegerLike(type, value, size) {
    if (!size) size = type.size || 4;
    var bits = BigInt(size * 8);
    var min = type.signed ? -(1n << (bits - 1n)) : 0n;
    var max = type.signed ? (1n << (bits - 1n)) - 1n : (1n << bits) - 1n;
    if (value < min || value > max) {
      throw new Error('value out of range for ' + (type.signed ? 'signed' : 'unsigned') +
                      ' ' + (size * 8) + '-bit value');
    }
    var uv = value < 0n ? (1n << bits) + value : value;
    return bigToLeHex(uv, size);
  }

  function floatToHex(num, size) {
    var buf = new ArrayBuffer(8);
    var dv = new DataView(buf);
    if (size === 4) dv.setFloat32(0, num, true);
    else dv.setFloat64(0, num, true);
    return bytesToHex(new Uint8Array(buf).subarray(0, size));
  }

  function encodeValue(vmeta, text) {
    if (!vmeta) throw new Error('unknown variable');
    var type = vmeta.type || {};
    var kind = type.kind || 'opaque';
    var size = vmeta.size || type.size || 0;
    var raw = String(text).trim();
    if (/^hex:/i.test(raw)) {
      var h = raw.slice(4).replace(/\s+/g, '');
      if (!h || (h.length % 2) || !/^[0-9a-fA-F]+$/.test(h)) {
        throw new Error('hex: expected an even number of hex digits');
      }
      if (size > 0 && h.length !== size * 2) {
        throw new Error('hex: expected ' + size + ' bytes (' + (size * 2) + ' hex digits)');
      }
      return h.toLowerCase();
    }
    if (kind === 'array' || kind === 'struct' || kind === 'union' || kind === 'opaque') {
      throw new Error('this type is not editable directly; use hex:<bytes>');
    }
    if (kind === 'int') {
      return encodeIntegerLike(type, parseBigIntText(raw), size);
    }
    if (kind === 'enum') {
      var vals = type.values || [];
      for (var i = 0; i < vals.length; i++) {
        if (String(vals[i].name) === raw) {
          return encodeIntegerLike(type, BigInt(vals[i].value), size);
        }
      }
      return encodeIntegerLike(type, parseBigIntText(raw), size);
    }
    if (kind === 'char') {
      var m = /^'(.*)'(?:\s*\(\s*(-?\d+)\s*\))?$/.exec(raw);
      if (m) {
        var code;
        if (m[2] !== undefined) {
          code = parseInt(m[2], 10);
        } else if (m[1].length === 1) {
          code = m[1].charCodeAt(0);
        } else {
          var escapes = { '\\n': 10, '\\r': 13, '\\t': 9, '\\\\': 92, "\\'": 39, '\\"': 34, '\\0': 0 };
          if (Object.prototype.hasOwnProperty.call(escapes, m[1])) code = escapes[m[1]];
          else if (/^-?\d+$/.test(m[1])) code = parseInt(m[1], 10);
          else throw new Error('expected a single character or character code');
        }
        return encodeIntegerLike(type, BigInt(code), size || 1);
      }
      return encodeIntegerLike(type, parseBigIntText(raw), size || 1);
    }
    if (kind === 'bool') {
      var low = raw.toLowerCase();
      if (low === 'true' || low === '1') return bigToLeHex(1n, size || 1);
      if (low === 'false' || low === '0') return bigToLeHex(0n, size || 1);
      throw new Error('expected true, false, 1, or 0');
    }
    if (kind === 'float' || kind === 'double') {
      var fsize = kind === 'float' ? 4 : 8;
      var low2 = raw.toLowerCase();
      var num;
      if (low2 === 'nan') num = NaN;
      else if (low2 === 'inf' || low2 === '+inf' || low2 === 'infinity') num = Infinity;
      else if (low2 === '-inf' || low2 === '-infinity') num = -Infinity;
      else {
        num = Number(raw);
        if (raw === '' || Number.isNaN(num)) throw new Error('expected a number');
      }
      return floatToHex(num, fsize);
    }
    if (kind === 'ptr') {
      if (raw.toLowerCase() === 'null' || raw === '0') return bigToLeHex(0n, size || 8);
      var pv = parseBigIntText(raw);
      if (pv < 0n) throw new Error('pointer value cannot be negative');
      return encodeIntegerLike({ signed: 0, size: size || 8 }, pv, size || 8);
    }
    throw new Error('unsupported value kind: ' + kind);
  }

  function editableValue(vmeta, hex) {
    if (!hex) return '';
    var type = vmeta && vmeta.type ? vmeta.type : { kind: 'opaque' };
    var kind = type.kind || 'opaque';
    if (kind === 'array' || kind === 'struct' || kind === 'union' || kind === 'opaque') {
      return 'hex:' + String(hex).toLowerCase();
    }
    return decodeValue(type, toBytes(hex), 0, 0);
  }

  function formatOverrideSpec(o) {
    return o.site + ':' + o.occurrence + ':' + o.varId + '=' + o.hex;
  }

  function buildRerunArgv(meta, overrides) {
    if (!meta || !Array.isArray(meta.argv) || !meta.argv.length) return null;
    var extras = [];
    for (var i = 0; i < (overrides || []).length; i++) {
      var o = overrides[i];
      if (o.overrideSpec) {
        extras.push('-omni-override', o.overrideSpec);
      } else {
        extras.push('-omni-override', o.site + ':' + o.occurrence + ':' + o.varId + '=' + o.hex);
      }
    }
    return [meta.argv[0]].concat(extras, meta.argv.slice(1));
  }

  function quoteCommandArg(arg) {
    var s = String(arg);
    if (s === '') return '""';
    if (/^[A-Za-z0-9_@%+=:,./\\-]+$/.test(s)) return s;
    return '"' + s.replace(/"/g, '\\"') + '"';
  }

  function readUnsigned(bytes, off, size) {
    var v = 0n;
    for (var i = size - 1; i >= 0; i--) {
      v = (v << 8n) | BigInt(bytes[off + i] || 0);
    }
    return v;
  }

  function readSigned(bytes, off, size) {
    var v = readUnsigned(bytes, off, size);
    var bits = BigInt(size * 8);
    var half = 1n << (bits - 1n);
    if (v >= half) v -= (1n << bits);
    return v;
  }

  function readFloat(bytes, off, size) {
    var buf = new ArrayBuffer(8);
    var u8 = new Uint8Array(buf);
    for (var i = 0; i < size && i < 8; i++) u8[i] = bytes[off + i] || 0;
    var dv = new DataView(buf);
    return size === 4 ? dv.getFloat32(0, true) : dv.getFloat64(0, true);
  }

  function formatFloat(v) {
    if (Number.isNaN(v)) return 'nan';
    if (v === Infinity) return 'inf';
    if (v === -Infinity) return '-inf';
    if (v === 0) return '0';
    return String(parseFloat(v.toPrecision(7)));
  }

  function formatChar(code, printableLow, printableHigh) {
    var lo = printableLow === undefined ? 32 : printableLow;
    var hi = printableHigh === undefined ? 126 : printableHigh;
    if (code >= lo && code <= hi) {
      var ch = String.fromCharCode(code);
      if (ch === '\\') ch = '\\\\';
      if (ch === "'") ch = "\\'";
      return "'" + ch + "' (" + code + ")";
    }
    return String(code);
  }

  function decodeValue(type, bytes, offset, depth) {
    if (!type) return bytes.length ? '0x' + Array.prototype.map.call(bytes, function (b) {
      return ('0' + b.toString(16)).slice(-2);
    }).join('') : '?';
    if (depth > 12) return '...';
    var off = offset || 0;
    var kind = type.kind || 'opaque';
    var size = type.size || 0;
    if (kind === 'opaque') {
      var avail = Math.max(0, bytes.length - off);
      if (!avail) return '?';
      var n = Math.min(avail, 16);
      var hex = '';
      for (var oi = 0; oi < n; oi++) hex += ('0' + bytes[off + oi].toString(16)).slice(-2);
      return '0x' + hex + (avail > n ? '...' : '');
    }
    if (kind === 'array') {
      var elem = type.elem;
      var count = type.len || 0;
      var esize = elem && elem.size ? elem.size : 0;
      if (!esize) return '[...]';
      var out = [];
      var limit = Math.min(count, 64);
      for (var ai = 0; ai < limit; ai++) {
        if (off + ai * esize + esize > bytes.length) {
          out.push('...');
          break;
        }
        out.push(decodeValue(elem, bytes, off + ai * esize, depth + 1));
      }
      if (count > limit) out.push('... (' + count + ' items)');
      return '[' + out.join(', ') + ']';
    }
    if (kind === 'struct' || kind === 'union') {
      var fields = type.fields || [];
      var parts = [];
      for (var fi = 0; fi < fields.length; fi++) {
        var f = fields[fi];
        var foff = off + (kind === 'union' ? 0 : (f.offset || 0));
        var ftype = f.type || { kind: 'opaque' };
        var val;
        if (f.bit_size) {
          var isize = ftype.size || 4;
          if (foff + isize > bytes.length) val = '?';
          else {
            var raw = readUnsigned(bytes, foff, isize);
            var mask = (1n << BigInt(f.bit_size)) - 1n;
            var bv = (raw >> BigInt(f.bit_offset || 0)) & mask;
            if (ftype.signed && bv >= (1n << BigInt(f.bit_size - 1))) {
              bv -= (1n << BigInt(f.bit_size));
            }
            val = bv.toString();
          }
        } else {
          val = decodeValue(ftype, bytes, foff, depth + 1);
        }
        parts.push(f.name + ': ' + val);
      }
      return '{' + parts.join(', ') + '}';
    }
    if (size <= 0) size = 1;
    if (off + size > bytes.length) return '?';
    if (kind === 'char') {
      var cv = type.signed ? readSigned(bytes, off, size) : readUnsigned(bytes, off, size);
      return formatChar(Number(cv));
    }
    if (kind === 'bool') {
      return readUnsigned(bytes, off, size) !== 0n ? 'true' : 'false';
    }
    if (kind === 'enum') {
      var ev = type.signed ? readSigned(bytes, off, size) : readUnsigned(bytes, off, size);
      var vals = type.values || [];
      for (var vi = 0; vi < vals.length; vi++) {
        if (String(vals[vi].value) === ev.toString()) return vals[vi].name;
      }
      return ev.toString();
    }
    if (kind === 'int') {
      var iv = type.signed ? readSigned(bytes, off, size) : readUnsigned(bytes, off, size);
      return iv.toString();
    }
    if (kind === 'float') return formatFloat(readFloat(bytes, off, 4));
    if (kind === 'double') return formatFloat(readFloat(bytes, off, 8));
    if (kind === 'ptr') {
      var pv = readUnsigned(bytes, off, size);
      return pv === 0n ? 'null' : '0x' + pv.toString(16);
    }
    return '<' + kind + '>';
  }

  function buildModel(meta, events, exitCode) {
    meta = meta || {};
    events = events || [];
    var files = meta.files || [];
    var functions = meta.functions || [];
    var vars = meta.vars || [];
    var sites = meta.sites || [];

    var steps = [];
    var frames = [];
    var frameById = Object.create(null);
    var frameStack = [];
    var varHistory = Object.create(null);
    var stepsByLine = Object.create(null);
    var siteCounts = Object.create(null);
    var lastSiteId = null;

    function snapshotStack() {
      var out = [];
      for (var i = 0; i < frameStack.length; i++) {
        var f = frameStack[i];
        out.push({ frameId: f.frameId, fn: f.fn, siteId: f.lastSite });
      }
      return out;
    }

    function pushVar(frameId, varId, hex, stepIndex) {
      var key = frameId + ':' + varId;
      var hist = varHistory[key];
      if (!hist) hist = varHistory[key] = [];
      var last = hist.length ? hist[hist.length - 1] : null;
      if (last && last.step === stepIndex && last.hex === hex) return;
      hist.push({ step: stepIndex, hex: hex });
    }

    for (var ei = 0; ei < events.length; ei++) {
      var ev = events[ei];
      if (!ev || !ev.k) continue;
      if (ev.k === 'enter') {
        var nf = {
          frameId: ev.fr,
          fn: ev.fn,
          lastSite: null,
          enterEvent: ei
        };
        frameStack.push(nf);
        frameById[ev.fr] = nf;
        frames.push(nf);
      } else if (ev.k === 'leave') {
        var idx = -1;
        for (var li = frameStack.length - 1; li >= 0; li--) {
          if (frameStack[li].frameId === ev.fr) { idx = li; break; }
        }
        if (idx >= 0) frameStack.splice(idx, 1);
      } else if (ev.k === 'line') {
        var stepIndex = steps.length;
        var site = sites[ev.site] || null;
        var frame = frameById[ev.fr] || null;
        var changed = [];
        if (ev.vars && ev.vars.length) {
          for (var vi = 0; vi < ev.vars.length; vi++) {
            var pair = ev.vars[vi];
            pushVar(ev.fr, pair[0], pair[1], stepIndex);
            changed.push(pair[0]);
          }
        }
        if (frame && site) frame.lastSite = ev.site;
        lastSiteId = ev.site;
        var occ = (siteCounts[ev.site] || 0) + 1;
        siteCounts[ev.site] = occ;
        var stack = snapshotStack();
        var lineKey = site ? (site.file + ':' + site.line) : null;
        if (lineKey) {
          if (!stepsByLine[lineKey]) stepsByLine[lineKey] = [];
          stepsByLine[lineKey].push(stepIndex);
        }
        steps.push({
          index: stepIndex,
          kind: 'line',
          event: ev,
          siteId: ev.site,
          site: site,
          frameId: ev.fr,
          fn: site ? site.fn : (frame ? frame.fn : -1),
          fileId: site ? site.file : -1,
          line: site ? site.line : 0,
          stack: stack,
          currentSiteId: ev.site,
          varsChanged: changed,
          siteOccurrence: occ,
          rawEventIndex: ei
        });
      } else if (ev.k === 'out') {
        var stepIndex2 = steps.length;
        var streamId = ev.s === 2 ? 2 : 1;
        steps.push({
          index: stepIndex2,
          kind: 'out',
          event: ev,
          streamId: streamId,
          stream: streamId === 2 ? 'stderr' : 'stdout',
          text: ev.x || '',
          stack: snapshotStack(),
          currentSiteId: lastSiteId,
          siteId: lastSiteId,
          fileId: -1,
          line: 0,
          rawEventIndex: ei
        });
      }
    }

    var outSteps = [];
    for (var si = 0; si < steps.length; si++) {
      if (steps[si].kind === 'out') outSteps.push(si);
    }

    function findLatest(hist, stepIndex) {
      if (!hist || !hist.length) return null;
      var lo = 0, hi = hist.length - 1, ans = -1;
      while (lo <= hi) {
        var mid = (lo + hi) >> 1;
        if (hist[mid].step <= stepIndex) {
          ans = mid;
          lo = mid + 1;
        } else {
          hi = mid - 1;
        }
      }
      return ans >= 0 ? hist[ans] : null;
    }

    function getValueHex(frameId, varId, stepIndex) {
      var e = findLatest(varHistory[frameId + ':' + varId], stepIndex);
      return e ? e.hex : null;
    }

    function getVarHistory(frameId, varId) {
      return (varHistory[frameId + ':' + varId] || []).slice();
    }

    function getStack(stepIndex) {
      var s = steps[stepIndex];
      return s && s.stack ? s.stack : [];
    }

    function getCurrentSite(stepIndex) {
      var s = steps[stepIndex];
      if (!s) return null;
      var siteId = s.kind === 'line' ? s.siteId : s.currentSiteId;
      return siteId === null || siteId === undefined ? null : (sites[siteId] || null);
    }

    function getFrameVars(stepIndex, frameId) {
      if (frameId === undefined || frameId === null) {
        var st = getStack(stepIndex);
        if (st.length) frameId = st[st.length - 1].frameId;
      }
      var stack = getStack(stepIndex);
      var stackEntry = null;
      for (var i = 0; i < stack.length; i++) {
        if (stack[i].frameId === frameId) { stackEntry = stack[i]; break; }
      }
      if (!stackEntry || stackEntry.siteId === null || stackEntry.siteId === undefined) return [];
      var site = sites[stackEntry.siteId];
      if (!site || !site.vars) return [];
      var result = [];
      for (var j = 0; j < site.vars.length; j++) {
        var vid = site.vars[j];
        var vmeta = vars[vid];
        if (!vmeta) continue;
        var hist = varHistory[frameId + ':' + vid] || [];
        var hex = getValueHex(frameId, vid, stepIndex);
        var changed = false;
        if (hist.length) {
          var latest = findLatest(hist, stepIndex);
          if (latest && latest.step === stepIndex) changed = true;
        }
        var value = hex === null ? '--' : formatValue(vid, hex);
        result.push({
          id: vid,
          name: vmeta.name,
          type: vmeta.type,
          size: vmeta.size,
          hex: hex,
          value: value,
          changed: changed
        });
      }
      return result;
    }

    function formatValue(varId, hex) {
      var vmeta = vars[varId];
      if (!vmeta) return '?';
      var bytes = toBytes(hex);
      if (!bytes.length) return '--';
      return decodeValue(vmeta.type, bytes, 0, 0);
    }

    function collectOutput(stepIndex, filter) {
      var selected = [];
      for (var i = 0; i < outSteps.length; i++) {
        var idx = outSteps[i];
        if (idx > stepIndex) break;
        var st = steps[idx];
        if (!filter || filter === 'all' || st.stream === filter) {
          selected.push({ stepIndex: idx, stream: st.stream, text: st.text });
        }
      }
      return selected;
    }

    function getOutputText(stepIndex, filter) {
      var segs = collectOutput(stepIndex, filter);
      var out = '';
      for (var i = 0; i < segs.length; i++) out += segs[i].text;
      return out;
    }

    function stepForLine(fileId, line, currentStep) {
      var arr = stepsByLine[fileId + ':' + line];
      if (!arr || !arr.length) return -1;
      if (currentStep === undefined) return arr[0];
      var best = arr[0];
      for (var i = 0; i < arr.length; i++) {
        if (arr[i] >= currentStep) return arr[i];
        best = arr[i];
      }
      return best;
    }

    function stepForLineLast(fileId, line) {
      var arr = stepsByLine[fileId + ':' + line];
      return arr && arr.length ? arr[arr.length - 1] : -1;
    }

    function lineSteps(fileId, line) {
      return (stepsByLine[fileId + ':' + line] || []).slice();
    }

    return {
      meta: meta,
      events: events,
      exitCode: exitCode === undefined || exitCode === null ? 0 : exitCode,
      files: files,
      functions: functions,
      vars: vars,
      sites: sites,
      steps: steps,
      outSteps: outSteps,
      frames: frames,
      varHistory: varHistory,
      stepsByLine: stepsByLine,
      getStack: getStack,
      getCurrentSite: getCurrentSite,
      getFrameVars: getFrameVars,
      getValueHex: getValueHex,
      getVarHistory: getVarHistory,
      getOutputText: getOutputText,
      collectOutput: collectOutput,
      formatValue: formatValue,
      stepForLine: stepForLine,
      stepForLineLast: stepForLineLast,
      lineSteps: lineSteps,
      decodeValue: decodeValue,
      encodeValue: function (varId, text) { return encodeValue(vars[varId], text); },
      editableValue: function (varId, hex) { return editableValue(vars[varId], hex); },
      buildRerunArgv: function (overrides) { return buildRerunArgv(meta, overrides); },
      quoteCommandArg: quoteCommandArg,
      _toBytes: toBytes
    };
  }

  var api = {
    buildModel: buildModel,
    decodeValue: decodeValue,
    formatChar: formatChar,
    toBytes: toBytes,
    encodeValue: encodeValue,
    editableValue: editableValue,
    formatOverrideSpec: formatOverrideSpec,
    buildRerunArgv: buildRerunArgv,
    quoteCommandArg: quoteCommandArg
  };

  if (typeof module !== 'undefined' && module.exports) {
    module.exports = api;
  } else {
    global.OmniModel = api;
  }
})(typeof window !== 'undefined' ? window : globalThis);
