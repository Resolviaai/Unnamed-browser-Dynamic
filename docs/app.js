(function () {
  "use strict";
  var root = document.documentElement;

  function $(sel, ctx) { return (ctx || document).querySelector(sel); }
  function $all(sel, ctx) { return Array.prototype.slice.call((ctx || document).querySelectorAll(sel)); }

  /* Theme: localStorage choice wins, otherwise follow the OS setting. */
  var toggle = $("#theme-toggle"), iconSun = $("#icon-sun"), iconMoon = $("#icon-moon");
  var media = window.matchMedia ? window.matchMedia("(prefers-color-scheme: light)") : null;
  var THEME_KEY = "dynamic-theme";

  function effectiveTheme() {
    var saved = root.getAttribute("data-theme");
    if (saved === "light" || saved === "dark") return saved;
    return media && media.matches ? "light" : "dark";
  }
  function paintTheme() {
    var t = effectiveTheme();
    if (iconSun) iconSun.hidden = t === "light";
    if (iconMoon) iconMoon.hidden = t !== "light";
    if (toggle) toggle.setAttribute("aria-label", t === "dark" ? "Switch to light theme" : "Switch to dark theme");
  }
  try {
    var savedTheme = window.localStorage.getItem(THEME_KEY);
    if (savedTheme === "light" || savedTheme === "dark") root.setAttribute("data-theme", savedTheme);
  } catch (_) {}
  paintTheme();
  if (toggle) {
    toggle.addEventListener("click", function () {
      var next = effectiveTheme() === "dark" ? "light" : "dark";
      root.setAttribute("data-theme", next);
      try { window.localStorage.setItem(THEME_KEY, next); } catch (_) {}
      paintTheme();
    });
  }
  if (media && media.addEventListener) media.addEventListener("change", paintTheme);

  /* Copy buttons: async Clipboard API, with a textarea fallback. */
  var copyStatus = $("#copy-status");
  function copyText(text) {
    function fallback() {
      try {
        var ta = document.createElement("textarea");
        ta.value = text;
        ta.setAttribute("readonly", "");
        ta.style.position = "fixed";
        ta.style.opacity = "0";
        document.body.appendChild(ta);
        ta.select();
        var ok = document.execCommand("copy");
        document.body.removeChild(ta);
        return Promise.resolve(ok);
      } catch (_) { return Promise.resolve(false); }
    }
    if (navigator.clipboard && navigator.clipboard.writeText) {
      return navigator.clipboard.writeText(text).then(function () { return true; }, fallback);
    }
    return fallback();
  }
  $all("[data-copy]").forEach(function (btn) {
    btn.addEventListener("click", function () {
      var target = document.getElementById(btn.getAttribute("data-copy"));
      if (!target) return;
      var original = btn.textContent;
      copyText(target.textContent.trim()).then(function (ok) {
        btn.textContent = ok ? "Copied" : "Copy failed";
        if (copyStatus) copyStatus.textContent = ok ? "Copied to clipboard." : "Copy failed. Select the text and copy it manually.";
        window.setTimeout(function () { btn.textContent = original; }, 1600);
      });
    });
  });

  /* OS detection: highlight the matching card and point the hero CTA at it. */
  var OS_LABELS = { windows: "Windows", macos: "macOS", linux: "Linux" };
  function detectOS() {
    var plat = "";
    try { plat = (navigator.userAgentData && navigator.userAgentData.platform) || ""; } catch (_) {}
    var s = ((navigator.userAgent || "") + " " + plat).toLowerCase();
    if (/iphone|ipad|ipod|android/.test(s)) return null;
    if (s.indexOf("windows") !== -1 || s.indexOf("win32") !== -1 || s.indexOf("win64") !== -1) return "windows";
    if (s.indexOf("macintosh") !== -1 || s.indexOf("mac os") !== -1 || s.indexOf("darwin") !== -1) return "macos";
    if (s.indexOf("linux") !== -1) return "linux";
    return null;
  }
  var detectedOS = detectOS();
  function highlightOS() {
    if (!detectedOS || !OS_LABELS[detectedOS]) return;
    var card = document.querySelector('.os-card[data-os="' + detectedOS + '"]');
    if (card) {
      card.classList.add("is-recommended");
      var badge = $("[data-os-badge]", card);
      if (badge) badge.hidden = false;
    }
    var cta = $("#primary-cta"), label = $("#primary-cta-label"), note = $("#detected-note");
    if (cta) cta.setAttribute("href", "#download-" + detectedOS);
    if (label) label.textContent = "Get it for " + OS_LABELS[detectedOS];
    if (note) note.textContent = "Detected " + OS_LABELS[detectedOS] + " — its card is highlighted below.";
  }
  highlightOS();

  /* releases.json: refresh version, notes, and real download links only. */
  function safeHttps(url) {
    if (typeof url !== "string") return null;
    try {
      var u = new URL(url);
      return u.protocol === "https:" ? u.href : null;
    } catch (_) { return null; }
  }
  function hydrate(meta) {
    if (!meta || typeof meta !== "object") return;
    var versionEl = $("#meta-version");
    if (versionEl && meta.version) {
      var parts = ["v" + meta.version];
      if (meta.channel) parts.push(String(meta.channel).charAt(0).toUpperCase() + String(meta.channel).slice(1));
      if (meta.commit) parts.push(String(meta.commit));
      versionEl.textContent = parts.join(" · ");
    }
    var updatedEl = $("#meta-updated");
    if (updatedEl && meta.updatedAt) {
      var d = new Date(meta.updatedAt);
      if (!isNaN(d.getTime())) updatedEl.textContent = "Release metadata updated " + d.toISOString().slice(0, 10) + ".";
    }
    var releaseUrl = safeHttps(meta.releaseUrl);
    var releasesLink = $("#releases-link");
    if (releasesLink && releaseUrl) releasesLink.setAttribute("href", releaseUrl);

    var platforms = meta.platforms || {};
    $all(".os-card").forEach(function (card) {
      var data = platforms[card.getAttribute("data-os")];
      if (!data) return;
      var note = $("[data-note]", card);
      if (note && typeof data.note === "string" && data.note) note.textContent = data.note;
      var url = safeHttps(data.downloadUrl);
      if (url) {
        var btn = $("[data-download]", card);
        if (btn) {
          btn.setAttribute("href", url);
          btn.textContent = "Download for " + (data.label || card.getAttribute("data-os"));
          btn.className = "btn primary block";
        }
        var badge = $("[data-badge]", card);
        if (badge) badge.textContent = data.status === "prerelease" ? "Prerelease" : "Download available";
        var sha = $("[data-sha]", card);
        if (sha && typeof data.sha256 === "string" && /^[a-f0-9]{64}$/i.test(data.sha256)) {
          sha.hidden = false;
          sha.textContent = "SHA-256: " + data.sha256;
        }
      }
    });

    if (detectedOS && platforms[detectedOS]) {
      var url2 = safeHttps(platforms[detectedOS].downloadUrl);
      var ctaLabel = $("#primary-cta-label");
      var cta = $("#primary-cta");
      if (url2 && cta && ctaLabel) {
        var note = $("#detected-note");
        if (note && platforms[detectedOS].status === "prerelease")
          note.textContent = "Experimental build. Check compatibility and verify the checksum before installing.";
        cta.setAttribute("href", url2);
        ctaLabel.textContent = "Download for " + (platforms[detectedOS].label || OS_LABELS[detectedOS]);
      }
    }
  }
  if (window.fetch) {
    window.fetch("./releases.json").then(function (r) {
      return r && r.ok ? r.json() : null;
    }).then(hydrate).catch(function () {});
  }
})();
