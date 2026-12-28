/* Ĉ (c cap) site interactions: light syntax highlighting, tabs, copy, filters. */
(function () {
  "use strict";

  var KEYWORDS = new Set([
    "fn", "let", "layer", "module", "import", "export", "asmalias",
    "struct", "class", "enum", "union", "typedef", "static", "inline",
    "extern", "return", "if", "else", "for", "while", "do", "switch",
    "case", "default", "break", "continue", "goto", "defer", "assert",
    "version", "this", "in", "out", "lambda", "move", "shared", "atomic",
    "thread_local", "alignas", "alignof", "cast", "null", "true", "false",
    "sizeof", "const", "volatile", "new", "refined", "where", "invariant"
  ]);

  var TYPES = new Set([
    "int", "void", "char", "short", "long", "float", "double", "bool",
    "string", "pointer", "size_t", "uint", "unsigned", "signed", "auto",
    "int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64"
  ]);

  function escapeHtml(value) {
    return value
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function span(cls, text) {
    return '<span class="tok-' + cls + '">' + escapeHtml(text) + "</span>";
  }

  function highlight(src) {
    var out = "";
    var i = 0;
    var n = src.length;

    while (i < n) {
      var c = src[i];
      var next = src[i + 1];

      /* line comment */
      if (c === "/" && next === "/") {
        var j = src.indexOf("\n", i);
        if (j === -1) j = n;
        out += span("com", src.slice(i, j));
        i = j;
        continue;
      }

      /* block comment */
      if (c === "/" && next === "*") {
        var end = src.indexOf("*/", i + 2);
        end = end === -1 ? n : end + 2;
        out += span("com", src.slice(i, end));
        i = end;
        continue;
      }

      /* nested /+ +/ comment */
      if (c === "/" && next === "+") {
        var depth = 1;
        var k = i + 2;
        while (k < n && depth > 0) {
          if (src[k] === "/" && src[k + 1] === "+") {
            depth++;
            k += 2;
          } else if (src[k] === "+" && src[k + 1] === "/") {
            depth--;
            k += 2;
          } else {
            k++;
          }
        }
        out += span("com", src.slice(i, k));
        i = k;
        continue;
      }

      /* strings, raw strings r"..." and heredocs q{...} */
      if (c === '"' || ((c === "r" || c === "q") && next === '"') || (c === "q" && next === "{")) {
        var start = i;
        if (c === "q" && next === "{") {
          var h = i + 2;
          while (h < n && src[h] !== "}") h++;
          if (h < n) h++;
          out += span("str", src.slice(start, h));
          i = h;
          continue;
        }
        if (c === "r" || c === "q") i++;
        var s = i + 1;
        while (s < n) {
          if (src[s] === "\\") { s += 2; continue; }
          if (src[s] === '"') { s++; break; }
          s++;
        }
        out += span("str", src.slice(start, s));
        i = s;
        continue;
      }

      /* decorator */
      if (c === "@") {
        var d = i + 1;
        while (d < n && /[A-Za-z0-9_]/.test(src[d])) d++;
        out += span("dec", src.slice(i, d));
        i = d;
        continue;
      }

      /* identifiers / keywords */
      if (/[A-Za-z_]/.test(c)) {
        var w = i + 1;
        while (w < n && /[A-Za-z0-9_]/.test(src[w])) w++;
        var word = src.slice(i, w);
        if (KEYWORDS.has(word)) out += span("kw", word);
        else if (TYPES.has(word)) out += span("type", word);
        else if (src[w] === "(") out += span("fn", word);
        else out += escapeHtml(word);
        i = w;
        continue;
      }

      /* numbers */
      if (/[0-9]/.test(c)) {
        var num = i + 1;
        while (num < n && /[0-9a-fA-FxX._]/.test(src[num])) num++;
        out += span("num", src.slice(i, num));
        i = num;
        continue;
      }

      out += escapeHtml(c);
      i++;
    }
    return out;
  }

  function setupHighlighting() {
    var blocks = document.querySelectorAll("code.js-code");
    for (var i = 0; i < blocks.length; i++) {
      var el = blocks[i];
      var raw = el.textContent;
      el.dataset.raw = raw;
      el.innerHTML = highlight(raw);
    }
  }

  function copyText(text) {
    if (navigator.clipboard && navigator.clipboard.writeText) {
      return navigator.clipboard.writeText(text);
    }
    return new Promise(function (resolve, reject) {
      try {
        var area = document.createElement("textarea");
        area.value = text;
        area.setAttribute("readonly", "");
        area.style.position = "fixed";
        area.style.opacity = "0";
        document.body.appendChild(area);
        area.select();
        var ok = document.execCommand("copy");
        document.body.removeChild(area);
        if (ok) resolve(); else reject(new Error("copy failed"));
      } catch (err) {
        reject(err);
      }
    });
  }

  function setupCopyButtons() {
    var buttons = document.querySelectorAll("[data-copy]");
    for (var i = 0; i < buttons.length; i++) {
      (function (btn) {
        btn.addEventListener("click", function () {
          var scope = btn.closest(".code-card, .scenario-panel, .gallery-panel, .terminal-card, .quickstart-card");
          var code = scope ? scope.querySelector("code") : null;
          if (!code) return;
          var text = code.dataset.raw || code.textContent;
          var original = btn.textContent;
          copyText(text).then(function () {
            btn.textContent = "Copied";
            btn.classList.add("is-copied");
            window.setTimeout(function () {
              btn.textContent = original;
              btn.classList.remove("is-copied");
            }, 1400);
          }).catch(function () {
            btn.textContent = "Select";
            window.setTimeout(function () { btn.textContent = original; }, 1400);
          });
        });
      })(buttons[i]);
    }
  }

  function setupTabs(tabAttr, panelAttr, onSelect) {
    var tabs = Array.prototype.slice.call(document.querySelectorAll("[" + tabAttr + "]"));
    var panels = Array.prototype.slice.call(document.querySelectorAll("[" + panelAttr + "]"));
    if (!tabs.length || !panels.length) return;

    tabs.forEach(function (tab) {
      tab.addEventListener("click", function () {
        var key = tab.getAttribute(tabAttr);
        tabs.forEach(function (t) {
          var active = t === tab;
          t.classList.toggle("is-active", active);
          t.setAttribute("aria-selected", active ? "true" : "false");
        });
        panels.forEach(function (panel) {
          var active = panel.getAttribute(panelAttr) === key;
          panel.classList.toggle("is-active", active);
          if (active) panel.removeAttribute("hidden");
          else panel.setAttribute("hidden", "");
        });
        if (onSelect) onSelect(key);
      });
    });
  }

  function setupScenarioTabs() {
    var status = document.getElementById("diagram-status");
    var demo = document.querySelector(".capsular-demo");
    var labels = {
      allowed: "Allowed \u00b7 ui lists db in its layer dependencies",
      socket: "Allowed \u00b7 socket parameters can be forwarded through capsules",
      violation: "Denied \u00b7 Capsule Violation: query is not in render's socket list"
    };

    setupTabs("data-scenario-tab", "data-scenario-panel", function (key) {
      if (!status || !demo) return;
      demo.setAttribute("data-scenario", key);
      status.textContent = labels[key] || "";
      status.className = "diagram-status " + (key === "violation" ? "fail" : "ok");
    });
  }

  function setupFilters() {
    var buttons = Array.prototype.slice.call(document.querySelectorAll(".filter-btn"));
    var cards = Array.prototype.slice.call(document.querySelectorAll(".feature-card"));
    var count = document.getElementById("filter-count");
    if (!buttons.length) return;

    buttons.forEach(function (btn) {
      btn.addEventListener("click", function () {
        var filter = btn.getAttribute("data-filter");
        var visible = 0;
        buttons.forEach(function (b) {
          var active = b === btn;
          b.classList.toggle("is-active", active);
          b.setAttribute("aria-pressed", active ? "true" : "false");
        });
        cards.forEach(function (card) {
          var cats = (card.getAttribute("data-cat") || "").split(/\s+/);
          var show = filter === "all" || cats.indexOf(filter) !== -1;
          card.classList.toggle("is-hidden", !show);
          if (show) visible++;
        });
        if (count) count.textContent = visible + (visible === 1 ? " feature" : " features");
      });
    });
  }

  function setupPosLab() {
    var input = document.getElementById("pos-value");
    var button = document.getElementById("check-pos");
    var output = document.getElementById("pos-output");
    if (!input || !button || !output) return;

    function runCheck() {
      var raw = input.value.trim();
      var value = Number(raw);
      if (raw === "" || !isFinite(value) || Math.floor(value) !== value) {
        output.className = "lab-output fail";
        output.textContent = "Runtime check failed: Pos expects an integer value.";
        return;
      }
      if (value > 0) {
        output.className = "lab-output ok";
        output.textContent = "Pos(" + value + "): check passed \u2014 this > 0";
      } else {
        output.className = "lab-output fail";
        output.textContent = "Pos(" + value + "): runtime check failed \u2014 this > 0 violated";
      }
    }

    button.addEventListener("click", runCheck);
    input.addEventListener("keydown", function (event) {
      if (event.key === "Enter") runCheck();
    });
    input.addEventListener("input", runCheck);
  }

  function setupNav() {
    var toggle = document.querySelector(".nav-toggle");
    var links = document.getElementById("nav-links");
    if (toggle && links) {
      toggle.addEventListener("click", function () {
        var open = links.classList.toggle("open");
        toggle.setAttribute("aria-expanded", open ? "true" : "false");
      });
      links.querySelectorAll("a").forEach(function (link) {
        link.addEventListener("click", function () {
          links.classList.remove("open");
          toggle.setAttribute("aria-expanded", "false");
        });
      });
    }

    var navLinks = Array.prototype.slice.call(document.querySelectorAll('.nav-links a[href^="#"]'));
    var targets = navLinks
      .map(function (link) { return document.querySelector(link.getAttribute("href")); })
      .filter(Boolean);
    if (!("IntersectionObserver" in window) || !targets.length) return;

    var observer = new IntersectionObserver(function (entries) {
      entries.forEach(function (entry) {
        if (!entry.isIntersecting) return;
        navLinks.forEach(function (link) {
          var active = link.getAttribute("href") === "#" + entry.target.id;
          link.classList.toggle("active", active);
        });
      });
    }, { rootMargin: "-25% 0px -65% 0px", threshold: 0 });

    targets.forEach(function (section) { observer.observe(section); });
  }

  setupHighlighting();
  setupCopyButtons();
  setupTabs("data-gallery-tab", "data-gallery-panel");
  setupScenarioTabs();
  setupFilters();
  setupPosLab();
  setupNav();
})();
