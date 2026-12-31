(function () {
  "use strict";

  const root = document.documentElement;
  const toggle = document.getElementById("theme-toggle");
  const iconSun = document.getElementById("icon-sun");
  const iconMoon = document.getElementById("icon-moon");

  function setTheme(mode) {
    root.setAttribute("data-theme", mode);
    if (iconSun && iconMoon) {
      iconSun.hidden = mode === "light";
      iconMoon.hidden = mode === "dark";
    }
    try { localStorage.setItem("dynamic-theme", mode); } catch (_) {}
  }

  let saved = null;
  try { saved = localStorage.getItem("dynamic-theme"); } catch (_) {}
  const prefersLight = window.matchMedia && window.matchMedia("(prefers-color-scheme: light)").matches;
  setTheme(saved === "light" || saved === "dark" ? saved : (prefersLight ? "light" : "dark"));

  if (toggle) {
    toggle.addEventListener("click", function () {
      setTheme(root.getAttribute("data-theme") === "dark" ? "light" : "dark");
    });
  }

  document.querySelectorAll(".copy-btn").forEach(function (btn) {
    btn.addEventListener("click", function () {
      const target = document.getElementById(btn.getAttribute("data-copy"));
      if (!target || !navigator.clipboard) return;
      navigator.clipboard.writeText(target.textContent.trim()).then(function () {
        const old = btn.textContent;
        btn.textContent = "Copied";
        setTimeout(function () { btn.textContent = old; }, 1200);
      }).catch(function () {});
    });
  });

  function detectOS() {
    const ua = (navigator.userAgent || "").toLowerCase();
    if (ua.includes("win")) return "windows";
    if (ua.includes("linux")) return "linux";
    if (ua.includes("mac")) return "macos";
    return null;
  }

  function applyPlatform(key, data) {
    const map = { windows: "win", linux: "linux", macos: "mac" };
    const p = map[key];
    if (!p || !data) return;
    const note = document.getElementById(p + "-note");
    const btn = document.getElementById(p + "-btn");
    const sha = document.getElementById(p + "-sha");
    const badge = document.getElementById(p + "-status");
    if (note && data.note) note.textContent = data.note;
    if (data.downloadUrl && btn) {
      btn.href = data.downloadUrl;
      btn.textContent = "Download for " + data.label;
      btn.classList.remove("btn-secondary");
      btn.classList.add("btn-primary");
      if (badge) {
        badge.textContent = "Release ready";
        badge.className = "status status-emerald";
      }
    }
    if (data.sha256 && sha) {
      sha.hidden = false;
      sha.textContent = "SHA-256: " + data.sha256;
    }
  }

  function hydrate(meta) {
    if (!meta || typeof meta !== "object") return;
    const v = document.getElementById("meta-version");
    const ch = document.getElementById("meta-channel");
    const c = document.getElementById("meta-commit");
    const upd = document.getElementById("meta-updated");
    const ciLink = document.getElementById("ci-link");
    const ciSum = document.getElementById("ci-summary");
    if (v && meta.version) v.textContent = "v" + meta.version;
    if (ch && meta.channel) ch.textContent = meta.channel.charAt(0).toUpperCase() + meta.channel.slice(1);
    if (c && meta.commit) c.textContent = meta.commit;
    if (upd && meta.updatedAt) {
      const dt = new Date(meta.updatedAt);
      if (!Number.isNaN(dt.getTime())) {
        upd.textContent = "Last updated " + dt.toISOString().replace("T", " ").slice(0, 16) + " UTC" +
          (meta.releaseTag ? " · Release " + meta.releaseTag : " · Tracking main");
      }
    }
    if (meta.ci) {
      if (ciLink && meta.ci.linuxRunUrl) ciLink.href = meta.ci.linuxRunUrl;
      if (ciSum && meta.ci.linuxStatus) {
        ciSum.textContent = "Linux GTK4 + WebKitGTK 6.0 CI: " + meta.ci.linuxStatus +
          " · Windows build: " + (meta.ci.windowsStatus || "pending");
      }
    }
    if (meta.platforms) {
      Object.keys(meta.platforms).forEach(function (k) {
        applyPlatform(k, meta.platforms[k]);
      });
      const os = detectOS();
      if (os && meta.platforms[os]) {
        const card = document.getElementById("card-" + os);
        if (card) card.classList.add("is-recommended");
        const cta = document.getElementById("primary-cta");
        const ctaLabel = document.getElementById("primary-cta-label");
        if (cta && ctaLabel) {
          if (meta.platforms[os].downloadUrl) {
            cta.href = meta.platforms[os].downloadUrl;
            ctaLabel.textContent = "Download for " + meta.platforms[os].label;
          } else {
            cta.href = "#build";
            ctaLabel.textContent = "Get " + meta.platforms[os].label;
          }
        }
      }
    }
  }

  fetch("./releases.json", { cache: "no-store" })
    .then(function (r) { return r.ok ? r.json() : null; })
    .then(hydrate)
    .catch(function () {});
})();
