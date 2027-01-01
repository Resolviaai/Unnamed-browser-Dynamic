// Serves Search's built-in internal pages (search://settings, bookmarks, history,
// downloads, passwords, archive, import, release-notes) using exact Design.swift tokens,
// WCAG AA >= 4.5:1 Light & Dark contrast, crisp 1.5px vector SVG icons, zero inline onclick
// JS interpolation (P0 BUG-01 fix: data-* attributes + delegated listeners), focus-preserving
// live search inputs, profile-managed password controls and per-site permissions.
#pragma once
#include <string>

namespace search_pages {

inline const std::string& kInternalHtmlStr() {
    static const std::string s = std::string(R"SHTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'nonce-__SEARCH_NONCE__'; style-src 'unsafe-inline'; img-src data:; base-uri 'none'; form-action 'none'; frame-src 'none'; object-src 'none'">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SAPPION</title>
<style>
:root{
  color-scheme:light;
  --ground:#ffffff;--frame:#f4f4f4;--ink:#171717;--muted:#666666;--faint:#a6a6a6;
  --hairline:rgba(0,0,0,.095);--wash:rgba(0,0,0,.068);--hover:rgba(0,0,0,.044);
  --card:#fafafa;--field:rgba(0,0,0,.038);--accent:#171717;--accent-ink:#ffffff;
  --safe:#127336;--unsafe:#a34705;--danger:#c22630;--focus:#525252;--radius:10px;
}
[data-theme="dark"]{
  color-scheme:dark;
  --ground:#1c1c1c;--frame:#131313;--ink:#ededed;--muted:#9e9e9e;--faint:#5e5e5e;
  --hairline:rgba(255,255,255,.10);--wash:rgba(255,255,255,.092);--hover:rgba(255,255,255,.062);
  --card:#232323;--field:rgba(255,255,255,.055);--accent:#ededed;--accent-ink:#171717;
  --safe:#4fde84;--unsafe:#fac02e;--danger:#f56b73;--focus:#a8a8a8;
}
*{box-sizing:border-box;margin:0;padding:0}
html,body{height:100%;background:var(--ground);color:var(--ink);font:13px/1.45 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;-webkit-font-smoothing:antialiased;overflow:hidden}
.shell{display:flex;height:100%;width:100%}
.rail{width:236px;min-width:236px;background:var(--frame);border-right:1px solid var(--hairline);display:flex;flex-direction:column;padding:14px 10px;gap:8px;overflow-y:auto}
.rail-search{position:relative;flex:none;margin-bottom:4px}
.rail-search svg{position:absolute;width:14px;height:14px;left:9px;top:50%;transform:translateY(-50%);color:var(--muted);pointer-events:none}
.rail-search input[type="text"]{width:100%;height:30px;border:1px solid var(--hairline);border-radius:7px;background:var(--ground);color:var(--ink);font:inherit;font-size:12.5px;padding:0 10px 0 32px;outline:none;transition:border-color .12s ease-out}
.rail-search input:focus{border-color:var(--focus)}
.rail-group{display:flex;flex-direction:column;gap:1px;padding-bottom:8px;border-bottom:1px solid var(--hairline)}
.rail-group:last-child{border-bottom:none}
.nav-item{display:flex;align-items:center;gap:9px;height:30px;padding:0 9px;border-radius:7px;border:none;background:transparent;color:var(--muted);font:inherit;font-size:12.5px;cursor:pointer;text-align:left;width:100%;transition:background .1s ease-out,color .1s ease-out}
.nav-item:hover{background:var(--hover);color:var(--ink)}
.nav-item.active{background:var(--wash);color:var(--ink);font-weight:500}
.nav-item svg{width:15px;height:15px;flex-shrink:0;opacity:.9}
.main{flex:1;overflow-y:auto;padding:34px 42px 80px}
.page{max-width:740px;margin:0 auto}
.page-title{font-size:22px;font-weight:600;letter-spacing:-.02em;margin-bottom:6px}
.page-sub{color:var(--muted);font-size:13px;margin-bottom:22px}
.group-label{font-size:11.5px;font-weight:600;color:var(--muted);letter-spacing:.02em;margin:22px 0 8px 2px}
.card{background:var(--card);border:1px solid var(--hairline);border-radius:var(--radius);overflow:hidden}
.row{display:flex;align-items:center;justify-content:space-between;gap:16px;min-height:46px;padding:10px 15px;border-bottom:1px solid var(--hairline)}
.row:last-child{border-bottom:none}
.row-info{display:flex;flex-direction:column;gap:2px;min-width:0}
.row-title{font-size:13px;font-weight:500;color:var(--ink)}
.row-desc{font-size:11.5px;color:var(--muted);line-height:1.35}
.row-ctrl{display:flex;align-items:center;gap:8px;flex-shrink:0;flex-wrap:wrap}
button:focus-visible,select:focus-visible,input:focus-visible,textarea:focus-visible,.swatch:focus-visible{outline:2px solid var(--focus);outline-offset:2px}
.sw{position:relative;width:36px;height:20px;border-radius:999px;background:var(--faint);border:none;cursor:pointer;transition:background .14s ease-out;flex-shrink:0}
.sw::after{content:"";position:absolute;top:2px;left:2px;width:16px;height:16px;border-radius:50%;background:#fff;transition:transform .14s ease-out;box-shadow:0 1px 2px rgba(0,0,0,.22)}
.sw.on{background:var(--accent)}
[data-theme="dark"] .sw.on::after{background:#171717}
.sw.on::after{transform:translateX(16px)}
.seg{display:inline-flex;background:var(--field);border:1px solid var(--hairline);border-radius:7px;padding:2px;gap:2px}
.seg button{border:none;background:transparent;color:var(--muted);font:inherit;font-size:12px;padding:4px 10px;border-radius:5px;cursor:pointer;transition:background .1s ease-out,color .1s ease-out}
.seg button:hover{color:var(--ink)}
.seg button.active{background:var(--ground);color:var(--ink);font-weight:500;box-shadow:0 1px 2px rgba(0,0,0,.08)}
select,input[type="text"],input[type="url"],input[type="number"],textarea{height:30px;padding:0 9px;border-radius:7px;border:1px solid var(--hairline);background:var(--ground);color:var(--ink);font:inherit;font-size:12.5px;outline:none;transition:border-color .12s ease-out}
textarea{height:110px;padding:8px 10px;width:100%;resize:vertical;font-family:"Cascadia Code","Consolas",monospace;font-size:12px;line-height:1.45}
select:focus,input:focus,textarea:focus{border-color:var(--focus)}
@media (forced-colors:none){
  *{scrollbar-width:thin;scrollbar-color:var(--muted) transparent}
  select{cursor:pointer;max-width:100%;text-overflow:ellipsis}
  select:hover{border-color:var(--muted)}
  @supports (appearance:base-select){
    select,select::picker(select){appearance:base-select}
    select{display:inline-flex;align-items:center;gap:10px}
    select::picker(select){padding:4px;border:1px solid var(--hairline);border-radius:var(--radius);background:var(--card);color:var(--ink);font:inherit;box-shadow:0 4px 16px #0002}
    select option{padding:6px 9px;border-radius:6px;gap:8px;cursor:pointer}
    select option:checked{background:var(--wash)}
    select option:is(:hover,:focus-visible){background:var(--hover);outline:1px solid var(--focus);outline-offset:-1px}
  }
}
@media (forced-colors:active){:is(input,select,button,textarea):focus-visible{outline:2px solid Highlight}}
@media (prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
.btn{height:30px;padding:0 12px;border-radius:7px;border:1px solid var(--hairline);background:var(--ground);color:var(--ink);font:inherit;font-size:12.5px;font-weight:500;cursor:pointer;transition:background .1s ease-out,transform .08s ease-out}
.btn:hover{background:var(--hover)}
.btn:active{transform:scale(.97)}
.btn-primary{background:var(--accent);color:var(--accent-ink);border-color:transparent}
.btn-primary:hover{opacity:.9;background:var(--accent)}
.btn-danger{color:var(--danger)}
.btn-sm{height:26px;padding:0 9px;font-size:12px}
.badge{font-size:11px;font-weight:500;padding:2px 8px;border-radius:999px;border:1px solid var(--hairline);color:var(--muted);white-space:nowrap}
.badge.ok{color:var(--safe);border-color:color-mix(in srgb,var(--safe) 40%,transparent)}
.badge.warn{color:var(--unsafe);border-color:color-mix(in srgb,var(--unsafe) 40%,transparent)}
.badge.err{color:var(--danger);border-color:color-mix(in srgb,var(--danger) 40%,transparent)}
.list-toolbar{display:flex;align-items:center;gap:8px;margin-bottom:14px;flex-wrap:wrap}
.list-toolbar input[type="text"]{flex:1;min-width:180px}
.item-row{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:10px 14px;border-bottom:1px solid var(--hairline);transition:background .1s ease-out}
.item-row:last-child{border-bottom:none}
.item-row:hover{background:var(--hover)}
.item-meta{display:flex;flex-direction:column;min-width:0;flex:1;cursor:pointer;gap:2px}
.item-title{font-weight:500;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.item-sub{font-size:11.5px;color:var(--muted);white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.item-actions{display:flex;align-items:center;gap:6px;flex-shrink:0;flex-wrap:wrap}
.empty{padding:32px 20px;text-align:center;color:var(--muted);font-size:13px}
.kbd{display:inline-block;padding:1px 6px;border-radius:5px;border:1px solid var(--hairline);background:var(--ground);font:11.5px/1.5 "Cascadia Code","Consolas",monospace;color:var(--ink)}
.toast{position:fixed;bottom:18px;right:22px;background:var(--accent);color:var(--accent-ink);padding:8px 14px;border-radius:8px;font-size:12.5px;font-weight:500;opacity:0;transform:translateY(8px);pointer-events:none;transition:opacity .16s ease-out,transform .16s ease-out}
.toast.show{opacity:1;transform:translateY(0)}
.grid-add{display:grid;grid-template-columns:1fr 1fr 1fr auto;gap:8px;padding:12px 14px;border-bottom:1px solid var(--hairline)}
.brand-head{display:flex;align-items:center;gap:14px;margin-bottom:20px}
.brand-mark{width:46px;height:46px;border-radius:12px;background:var(--accent);color:var(--accent-ink);display:flex;align-items:center;justify-content:center;font-weight:700;font-size:22px;letter-spacing:-.04em}
.theme-swatches{display:grid;grid-template-columns:repeat(auto-fit,minmax(92px,1fr));gap:10px;padding:14px}
.swatch{height:52px;border-radius:9px;border:2px solid var(--hairline);cursor:pointer;display:flex;align-items:flex-end;padding:5px 7px;font-size:10.5px;font-weight:500;color:var(--ink)}
.swatch.active{outline:2px solid var(--ink);outline-offset:2px}
.swatch span{background:#111b;color:white;padding:2px 6px;border-radius:5px;font-size:12px}
.preview{height:128px;display:grid;place-content:center;justify-items:center;gap:8px;text-align:center}
.preview b,.preview span{background:#171717aa;color:white;padding:5px 12px;border-radius:9px}
.preview span{min-width:180px;font-size:11.5px}
.links, .color-pair, .binding{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.links input{min-width:100px;width:0;flex:1}
.links input[type=url]{flex:2}
.color-pair label{display:flex;gap:6px;align-items:center}
.color-pair input{cursor:pointer;border:1px solid var(--hairline);border-radius:6px;background:var(--ground)}
.binding select{width:150px}
.btn:disabled{opacity:.5;cursor:default}
.profile-card{display:flex;gap:14px;align-items:center;padding:18px;background:var(--frame);overflow-wrap:anywhere}
.profile-card svg{width:26px;height:26px;flex:none}
@media(max-width:930px){.rail{width:202px;min-width:202px}.main{padding:24px 18px 48px;min-width:0}.row{gap:8px}}
@media(max-width:640px){
 .shell{flex-direction:column}.rail{width:100%;min-width:0;flex:none;max-height:116px;display:grid;grid-template-columns:repeat(5,max-content);padding:9px;gap:4px;overflow:auto}
 .rail-search{grid-column:1/-1;position:sticky;left:0;width:calc(100vw - 22px)}
 .rail-group{flex-direction:row;border:0;padding:0}.nav-item{white-space:nowrap}
 .main{padding:16px 10px 44px}.binding select{max-width:100%}.preview span{min-width:0}
}
@media(max-width:760px){.row{flex-wrap:wrap;gap:9px}.seg{flex-wrap:wrap}.row-ctrl{max-width:100%}}
.dot{width:10px;height:10px;border-radius:50%;flex-shrink:0;display:inline-block}
.prog{width:100%;height:4px;border-radius:2px;background:var(--wash);overflow:hidden;margin-top:4px}
.prog-fill{height:100%;background:var(--safe);border-radius:2px;transition:width .16s ease-out}
.checks{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:8px;padding:12px 15px;border-bottom:1px solid var(--hairline)}
.chk{display:flex;align-items:center;gap:7px;font-size:12.5px;color:var(--ink);cursor:pointer;user-select:none}
.chk input{accent-color:var(--accent);width:14px;height:14px}
.metrics{display:grid;grid-template-columns:repeat(4,1fr);gap:8px;padding:12px 14px;border-bottom:1px solid var(--hairline)}
.metric{background:var(--ground);border:1px solid var(--hairline);border-radius:8px;padding:8px 10px;text-align:right}
.metric-k{font-size:11px;color:var(--muted);text-align:left}
.metric-v{font-size:14px;font-weight:600;color:var(--ink);font-variant-numeric:tabular-nums;margin-top:2px}
.mono{font-family:"Cascadia Code","Consolas",monospace;font-size:12px}
.warn-bar{padding:9px 14px;font-size:12px;color:var(--unsafe);border-bottom:1px solid var(--hairline);background:color-mix(in srgb,var(--unsafe) 7%,transparent)}
.gen-box{display:flex;align-items:center;gap:8px;padding:10px 14px;border-bottom:1px solid var(--hairline);flex-wrap:wrap}
.reduce-motion *{transition:none!important;animation:none!important}
@media (prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
</style>
</head>
<body>
<template id="shortcutCatalog">__SAPPION_KEYS__</template>
)SHTML")
    + std::string(R"SHTML(<div class="shell">
  <aside class="rail" id="rail"></aside>
  <main class="main" id="mainScroll"><div class="page" id="view"></div></main>
</div>
<div class="toast" id="toast"></div>
<script nonce="__SEARCH_NONCE__">
const ICONS = {
  search:'<svg viewBox="0 0 16 16" width="13" height="13" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round"><circle cx="7" cy="7" r="4.5"/><path d="M10.5 10.5L14 14"/></svg>',
  sparkle:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M8 1.5l1.6 4.9L14.5 8l-4.9 1.6L8 14.5l-1.6-4.9L1.5 8l4.9-1.6z"/></svg>',
  gear:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><circle cx="8" cy="8" r="2.2"/><path d="M8 1.8v1.4M8 12.8v1.4M1.8 8h1.4M12.8 8h1.4M3.6 3.6l1 1M11.4 11.4l1 1M12.4 3.6l-1 1M4.6 11.4l-1 1"/></svg>',
  brush:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M13.5 2.5L7 9M5 8.5c-1.8 0-2.5 1.5-2.5 3 0 .8-.5 1.5-1 2 1.8.4 4.5.2 5.5-1.5.5-1 .3-3.5-2-3.5z"/></svg>',
  frame:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="2" y="2.5" width="12" height="11" rx="2"/><path d="M2 10.5l3.5-3 3 2.5 2.5-2 3 2.5"/></svg>',
  tabs:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="2" y="4.5" width="9.5" height="9" rx="1.8"/><path d="M5 4.5V3a1 1 0 011-1h7a1 1 0 011 1v7a1 1 0 01-1 1h-1.5"/></svg>',
  globe:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><circle cx="8" cy="8" r="6"/><path d="M2.2 8h11.6M8 2a9.5 9.5 0 010 12M8 2a9.5 9.5 0 000 12"/></svg>',
  stack:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M2 6l6-3.5L14 6 8 9.5zM2 9.5l6 3.5 6-3.5"/></svg>',
  user:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><circle cx="8" cy="5.2" r="2.6"/><path d="M2.8 13.5c.8-2.6 2.8-4 5.2-4s4.4 1.4 5.2 4"/></svg>',
  key:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"><circle cx="5.5" cy="8" r="3"/><path d="M8.5 8H14M12 8v2.2M14 8v1.5"/></svg>',
  shield:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M8 1.8l5 2v4c0 3.3-2.1 5.6-5 6.4-2.9-.8-5-3.1-5-6.4v-4z"/></svg>',
  lock:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="3" y="7" width="10" height="7" rx="1.5"/><path d="M5.2 7V5a2.8 2.8 0 015.6 0v2"/></svg>',
  bolt:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M9 1.5L3.5 9H8l-1 5.5L12.5 7H8z"/></svg>',
  puzzle:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M6.5 2.5a1.5 1.5 0 013 0V4h2.5a1 1 0 011 1v2.5h1.5a1.5 1.5 0 010 3H13V13a1 1 0 01-1 1H3a1 1 0 01-1-1V5a1 1 0 011-1h3.5z"/></svg>',
  kbd:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="1.5" y="3.5" width="13" height="9" rx="1.8"/><path d="M4 6.5h1M7 6.5h1M10 6.5h2M4 9.5h8"/></svg>',
  info:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"><circle cx="8" cy="8" r="6"/><path d="M8 7.5v3.5M8 5h.01"/></svg>',
  bookmark:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linejoin="round"><path d="M4 2.5h8a.5.5 0 01.5.5v11l-4.5-3-4.5 3V3a.5.5 0 01.5-.5z"/></svg>',
  clock:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"><circle cx="8" cy="8" r="6"/><path d="M8 4.8V8l2.5 1.8"/></svg>',
  download:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M8 2.5v7.5M5 7l3 3 3-3M2.5 12.5h11"/></svg>',
  archive:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4"><rect x="2" y="2.5" width="12" height="3" rx="1"/><path d="M3 5.5v7a1 1 0 001 1h8a1 1 0 001-1v-7M6.5 8.5h3"/></svg>',
  imp:'<svg viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.4" stroke-linecap="round"><path d="M8 2v7.5M5 6.5l3 3 3-3M2.5 10.5v2a1 1 0 001 1h9a1 1 0 001-1v-2"/></svg>',
};

const SPACE_COLORS = ['#6b707d','#3b7aeb','#299966','#e0801f','#d64557','#8f57db'];
const PERM_KINDS = [
  ['camera','Camera'],['microphone','Microphone'],['geolocation','Location'],
  ['notifications','Notifications'],['clipboardRead','Clipboard'],['autoplay','Autoplay'],
  ['midi','MIDI'],['popups','Popups'],['thirdPartyCookies','Third-party cookies'],['shield','Shield']
];

const catalogText = document.getElementById('shortcutCatalog').content.textContent;
const catalog = catalogText.startsWith('{') ? JSON.parse(catalogText) : {bindings:[],keyChoices:[]};
const STATE = {
  route: 'settings',
  page: 'general',
  query: '',
  prefs: {},
  bookmarks: [],
  history: [],
  downloads: [],
  spaces: [],
  profiles: [],
  activeProfileId: 'Default',
  permissions: [],
  httpExceptions: [],
  extensionActive: false,
  extensionRequested: false,
  extensions: null,
  extensionError: false,
  archive: [],
  hidden: {},
  customFilters: '',
  memory: null,
  helloAvailable: false, profileName:'', bindings:catalog.bindings, keyChoices:catalog.keyChoices,
  shieldRules: 0,
  version: '2.0.0-win',
  confirmKey: '',
  clearFlags: {history:true, cookies:true, cache:true, storage:false, downloads:false, range:'all'}
};

function send(type, payload={}) {
  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.postMessage(Object.assign({type}, payload));
  }
}

function toast(msg) {
  const el = document.getElementById('toast');
  if (!el) return;
  el.textContent = msg;
  el.classList.add('show');
  clearTimeout(window.__t);
  window.__t = setTimeout(() => el.classList.remove('show'), 2200);
}

function applyTheme() {
  const look = STATE.prefs.look || 'system';
  const isDark = look === 'dark' || (look === 'system' && window.matchMedia('(prefers-color-scheme: dark)').matches);
  document.documentElement.setAttribute('data-theme', isDark ? 'dark' : 'light');
  document.documentElement.classList.toggle('reduce-motion', Boolean(STATE.prefs['motion.reduce'] || STATE.prefs['ui.animations'] === false));
}
window.matchMedia('(prefers-color-scheme: dark)').addEventListener('change', applyTheme);

function setPref(key, value) {
  if (key === 'motion.reduce') STATE.prefs['ui.animations'] = !value;
  STATE.prefs[key] = value;
  send('setPref', {key, value});
  if (key === 'look' || key === 'motion.reduce' || key === 'ui.animations') applyTheme();
  renderView();
  if (STATE.route === 'settings' && key === 'settings.page') updateRailActive();
}

function esc(s) {
  return String(s ?? '').replace(/[&<>"']/g, c => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
}

function safeUrl(u) {
  const s = String(u || '').trim();
  return /^https?:\/\//i.test(s) ? s : '';
}

function fmtBytes(b) {
  b = Number(b || 0);
  if (b >= 1073741824) return (b / 1073741824).toFixed(2) + ' GB';
  if (b >= 1048576) return (b / 1048576).toFixed(1) + ' MB';
  if (b >= 1024) return (b / 1024).toFixed(0) + ' KB';
  return b + ' B';
}

function fmtEta(sec) {
  sec = Number(sec);
  if (!isFinite(sec) || sec < 0) return '';
  if (sec < 60) return Math.round(sec) + 's';
  if (sec < 3600) return Math.floor(sec / 60) + 'm ' + Math.round(sec % 60) + 's';
  return Math.floor(sec / 3600) + 'h ' + Math.floor((sec % 3600) / 60) + 'm';
}

const SETTINGS_PAGES = [
  [
    {id:'whatsNew', title:"What's New", icon:'sparkle'},
    {id:'general', title:'General', icon:'gear'},
    {id:'appearance', title:'Appearance', icon:'brush'},
    {id:'themes', title:'Themes', icon:'frame'},
    {id:'tabs', title:'Tabs', icon:'tabs'},
    {id:'performance', title:'Performance & Memory', icon:'bolt'},
    {id:'browsing', title:'Browsing', icon:'globe'},
    {id:'spaces', title:'Spaces & Pins', icon:'stack'},
    {id:'profiles', title:'Profiles', icon:'user'},
  ],
  [
    {id:'passwords', title:'Passwords', icon:'key'},
    {id:'privacy', title:'Privacy & Security', icon:'shield'},
    {id:'permissions', title:'Site Permissions', icon:'lock'},
    {id:'extensions', title:'Extensions', icon:'puzzle'},
    {id:'keyboard', title:'Keyboard & Mouse', icon:'kbd'},
  ],
  [
    {id:'about', title:'About', icon:'info'},
  ]
];
function keyLabel(original) { return esc(STATE.prefs['keyboard.bindings']?.[original] || original); }

const TOOL_PAGES = [
  {route:'bookmarks', title:'Bookmarks', icon:'bookmark'},
  {route:'history', title:'History', icon:'clock'},
  {route:'downloads', title:'Downloads', icon:'download'},
  {route:'archive', title:'Archived Tabs', icon:'archive'},
  {route:'import', title:'Bring Things Over', icon:'imp'},
];

function swRow(title, desc, key, def=false) {
  const on = Boolean(STATE.prefs[key] ?? def);
  return `<div class="row" data-search="${esc(title+' '+desc)}">
    <div class="row-info"><div class="row-title">${esc(title)}</div>${desc?`<div class="row-desc">${esc(desc)}</div>`:''}</div>
    <div class="row-ctrl"><button class="sw ${on?'on':''}" role="switch" aria-label="${esc(title)}" aria-checked="${on}" data-action="togglePref" data-key="${esc(key)}" data-def="${def?'1':'0'}"></button></div>
  </div>`;
}

function segRow(title, desc, key, options, def, isBool=false) {
  const raw = STATE.prefs[key] ?? def;
  const cur = isBool ? (raw ? 'true' : 'false') : String(raw);
  return `<div class="row" data-search="${esc(title+' '+desc)}">
    <div class="row-info"><div class="row-title">${esc(title)}</div>${desc?`<div class="row-desc">${esc(desc)}</div>`:''}</div>
    <div class="row-ctrl"><div class="seg">${options.map(([val,label])=>`<button class="${cur===String(val)?'active':''}" data-action="setPref" data-key="${esc(key)}" data-val="${esc(val)}" ${isBool?'data-bool="1"':''}>${esc(label)}</button>`).join('')}</div></div>
  </div>`;
}

function selRow(title, desc, key, options, def, isNum=false) {
  const cur = String(STATE.prefs[key] ?? def);
  return `<div class="row" data-search="${esc(title+' '+desc)}">
    <div class="row-info"><div class="row-title">${esc(title)}</div>${desc?`<div class="row-desc">${esc(desc)}</div>`:''}</div>
    <div class="row-ctrl"><select aria-label="${esc(title)}" data-action="setPrefSel" data-key="${esc(key)}" ${isNum?'data-num="1"':''}>${options.map(([val,label])=>`<option value="${esc(val)}" ${cur===String(val)?'selected':''}>${esc(label)}</option>`).join('')}</select></div>
  </div>`;
}

function actionRow(title, desc, btnText, action, extraAttrs='', cls='') {
  return `<div class="row" data-search="${esc(title+' '+desc)}">
    <div class="row-info"><div class="row-title">${esc(title)}</div>${desc?`<div class="row-desc">${esc(desc)}</div>`:''}</div>
    <div class="row-ctrl"><button class="btn ${cls}" data-action="${esc(action)}" ${extraAttrs}>${esc(btnText)}</button></div>
  </div>`;
}

function updateRailActive() {
  const isSettings = STATE.route === 'settings';
  document.querySelectorAll('#rail .nav-item').forEach(btn => {
    const r = btn.dataset.route;
    const p = btn.dataset.page;
    const active = r === 'settings' ? (isSettings && p === STATE.page) : (STATE.route === r);
    btn.classList.toggle('active', active);
  });
}

function ensureRail() {
  const rail = document.getElementById('rail');
  if (rail.dataset.built === '1') {
    updateRailActive();
    const rs = document.getElementById('railSearch');
    if (rs && document.activeElement !== rs && rs.value !== STATE.query) rs.value = STATE.query;
    return;
  }
  let html = `<div class="rail-search">${ICONS.search}<input id="railSearch" type="text" aria-label="Find a setting" placeholder="Find a setting…" value="${esc(STATE.query)}" data-input="search"></div>`;
  for (const grp of SETTINGS_PAGES) {
    html += `<div class="rail-group">` + grp.map(p =>
      `<button class="nav-item" data-action="go" data-route="settings" data-page="${esc(p.id)}">${ICONS[p.icon]}<span>${esc(p.title)}</span></button>`
    ).join('') + `</div>`;
  }
  html += `<div class="rail-group">` + TOOL_PAGES.map(p =>
    `<button class="nav-item" data-action="go" data-route="${esc(p.route)}">${ICONS[p.icon]}<span>${esc(p.title)}</span></button>`
  ).join('') + `</div>`;
  rail.innerHTML = html;
  rail.dataset.built = '1';
)SHTML")
    + std::string(R"SHTML(  updateRailActive();
}

function go(route, page) {
  STATE.query = '';
  STATE.confirmKey = '';
  if (window.chrome?.webview) {
    send('internalRoute', {route, page:page || ''});
    return;
  }
  STATE.route = route;
  STATE.page = page || '';
  const rs = document.getElementById('railSearch');
  if (rs) rs.value = '';
  updateRailActive();
  renderView();
}
function renderSettingsPage(id) {
  switch (id) {
    case 'whatsNew':
      return `<div class="page-title">What's New</div><div class="page-sub">SAPPION for Windows</div>
        <div class="card">
          ${actionRow('Personalize new tabs', 'Pick a gradient and pin up to six sites below the search box.', 'Themes', 'go', 'data-route="settings" data-page="themes"')}
          ${actionRow('Keyboard shortcuts', 'Change a key combination or restore the defaults.', 'Shortcuts', 'go', 'data-route="settings" data-page="keyboard"')}
          <div class="row"><div class="row-info"><div class="row-title">Two independent search boxes</div><div class="row-desc">Type in the middle of a new tab or in the address bar. Each keeps its own draft while you switch between them.</div></div></div>
        </div>`;

    case 'general':
      return `<div class="page-title">General</div><div class="page-sub">Startup and download preferences.</div>
        <div class="group-label">Your browser</div>
        <div class="card">
          ${swRow('Start with a blank tab', 'Off restores your previous normal tabs, groups, and spaces on launch.', 'start.fresh', false)}
          ${swRow('Confirm before quitting', 'Ask before closing a window with multiple tabs open.', 'quit.confirm', false)}
        </div>
        <div class="group-label">Downloads</div>
        <div class="card">
          ${actionRow('Downloads folder', STATE.prefs.downloads || 'Default Windows Downloads folder', 'Open Folder', 'send', 'data-rpc="openDownloadsFolder"')}
          ${swRow('Ask where to save each file', 'Show the save dialog before downloading.', 'downloads.ask', false)}
          ${swRow('Show PDF toolbar', 'Display built-in print, save, and zoom controls inside PDF files.', 'pdf.toolbar', true)}
          ${swRow('Open PDF downloads in a tab', 'Show PDFs the site sends as downloads in a tab instead of saving them.', 'pdf.openInTab', false)}
          ${selRow('Max parallel connections', 'Segments per large Range-capable download (1–16).', 'downloads.maxConnections', [['1','1'],['2','2'],['4','4'],['6','6'],['8','8 (default)'],['12','12'],['16','16']], 8, true)}
        </div>`;

    case 'appearance':
      return `<div class="page-title">Appearance</div><div class="page-sub">Light, dark, tab layout, animations, and window layout.</div>
        <div class="group-label">Light and dark</div>
        <div class="card">
          ${segRow('Theme', 'Follow Windows or pick Light / Dark.', 'look', [['light','Light'],['dark','Dark'],['system','System']], 'system')}
          ${swRow('Dusk (auto-darken bright pages)', 'Applies a quiet dark filter to light web pages.', 'pages.dusk', false)}
          ${swRow('Reduce motion', 'Skip transitions in the browser and Settings.', 'motion.reduce', false)}
        </div>
        <div class="group-label">Window</div>
        <div class="card">
          ${segRow('Tab layout', 'Down the side or across the top.', 'sidebar', [['true','Sidebar'],['false','Top strip']], STATE.prefs.sidebar!==false?'true':'false', true)}
          ${segRow('Sidebar edge', 'Place the tab column on the left or right.', 'sidebar.position', [['left','Left'],['right','Right']], 'left')}
          ${swRow('Fold sidebar away', 'Hide the column smoothly until toggled.', 'sidebar.folded', false)}
          ${swRow('Page as a rounded card', 'Frame the page inside an 8px gap with a crisp hairline edge.', 'layout.cards', true)}
          ${swRow('Compact top tab strip', 'Shorter 36px tab strip when tabs are across the top.', 'tabs.compact', false)}
          ${swRow('Show bookmarks bar', 'Quick strip of saved bookmarks above the page.', 'bookmarks.bar', false)}
        </div>
        <div class="group-label">Tabs</div>
        <div class="card">
          ${swRow('Roomier tabs', 'Taller 36px rows and larger pinned squares.', 'sidebar.roomy', false)}
          ${swRow('High contrast tab titles', 'Full ink on inactive tab rows instead of muted grey.', 'tabs.highContrast', false)}
          ${swRow('Show site host in row', 'Display domain beside or beneath tab titles.', 'tabs.address', true)}
          ${segRow('Tab marks', 'Site icons or clean letter monograms.', 'glyph', [['icons','Site icons'],['letters','Letters']], 'icons')}
          ${segRow('Pinned square corners', 'Choose the shape of pinned tabs.', 'pins.corner', [['sharp','Sharp'],['boxy','Boxy'],['rounded','Rounded'],['round','Round']], 'rounded')}
        </div>`;

    case 'themes': {
      const p=STATE.prefs, cur=p['home.theme'] || 'off', dir=p['home.direction'] || 'diagonal';
      const start=p['home.start'] || '#112638', end=p['home.end'] || '#336a73';
      const angle=dir==='vertical'?180:dir==='horizontal'?90:135;
      const palettes=[
        ['off','Plain','var(--ground)','var(--ground)'],['minimal','Quiet','var(--ground)','var(--frame)'],
        ['aurora','Aurora','#0f2027','#2c5364'],['dusk','Dusk','#2b1055','#657fc7'],
        ['paper','Paper','#f6f1e7','#e8dfd1'],['forest','Forest','#134e4a','#0f172a'],
        ['ocean','Ocean','#082056','#087f91'],['rose','Rose','#ffe2e6','#e4d8fc'],
        ['graphite','Graphite','#343842','#101114'],['grid','Grid','var(--ground)','var(--frame)'],
        ['custom','Custom',start,end]
      ];
      const bg=([k,n,a,b])=> (k==='grid'?'radial-gradient(#8885 1px,transparent 1px) 0 0 / 18px 18px,':'')+
        `linear-gradient(${angle}deg,${a},${b})`;
      const links=p['home.links'] || [];
      return `<div class="page-title">Themes</div><div class="page-sub">Personalize the background and shortcuts on new tabs.</div>
        <div class="card">
          <div class="preview" style="background:${esc(bg(palettes.find(a=>a[0]===cur)||palettes[0]))}">${p['home.brand']===false?'':'<b>SAPPION</b>'}<span>Search or enter address</span></div>
          <div class="theme-swatches">${palettes.map(a=>`<button class="swatch ${a[0]===cur?'active':''}" aria-pressed="${a[0]===cur}" style="background:${esc(bg(a))}" data-action="setPref" data-key="home.theme" data-val="${a[0]}"><span>${a[1]}</span></button>`).join('')}</div>
          <div class="row"><div class="row-info"><div class="row-title">Custom colors</div><div class="row-desc">Choosing a color activates the custom theme.</div></div>
            <div class="color-pair"><label>Start<input type="color" data-change="color" data-key="home.start" value="${esc(start)}"></label><label>End<input type="color" data-change="color" data-key="home.end" value="${esc(end)}"></label></div></div>
          ${segRow('Gradient direction', 'Applies to all gradient backgrounds.', 'home.direction', [['diagonal','Diagonal'],['horizontal','Across'],['vertical','Down']], 'diagonal')}
          ${swRow('Show SAPPION', 'Display the name above the search field.', 'home.brand', true)}
          ${swRow('Keyboard hints', 'Show your assigned shortcuts under the search field.', 'home.grid', true)}
        </div>
        <div class="group-label">Website shortcuts (${links.length}/6)</div>
        <div class="card">${[...links,...(links.length<6?[{name:'',url:''}]:[])].map((l,i)=>`
          <form class="row links" data-index="${i}">
            <input type="text" maxlength="24" placeholder="Name" aria-label="Shortcut name ${i+1}" value="${esc(l.name)}" required>
            <input type="url" maxlength="2048" placeholder="https://example.com" aria-label="Shortcut address ${i+1}" value="${esc(l.url)}" required>
            <button class="btn" type="submit">${l.url?'Save':'Add'}</button>
            ${l.url?`<button class="btn btn-danger" type="button" data-action="unlink" data-index="${i}">Remove</button>`:''}
          </form>`).join('')}</div>`;
    }

    case 'tabs':
      return `<div class="page-title">Tabs</div><div class="page-sub">Choose where tabs open and which tab becomes active when you close one.</div>
        <div class="group-label">New tabs</div>
        <div class="card">
          ${segRow('Where new tabs appear', 'Position inside the tab list.', 'tabs.newPlace', [['next','Next to active'],['top','Top'],['end','End']], 'next')}
          ${swRow('Drag tab to split view', 'Allow splitting pages side by side.', 'tabs.dropOnto', true)}
        </div>
        <div class="group-label">Closing and switching</div>
        <div class="card">
          ${swRow('Return to previously active tab on close', 'Jump back to the tab you used before.', 'tabs.closeGoesBack', false)}
          ${swRow('Keep window open after last tab closes', 'Open a fresh blank tab instead of quitting.', 'tabs.keepWindow', false)}
          ${actionRow('Archived tabs', `${STATE.archiveCount || 0} recently closed tab(s)`, 'View Archive', 'go', 'data-route="archive"')}
        </div>`;

    case 'performance': {
      const m = STATE.memory;
      return `<div class="page-title">Performance &amp; Memory</div><div class="page-sub">Check memory use and choose when inactive tabs go to sleep.</div>
        <div class="card">
          <div class="metrics">
            <div class="metric"><div class="metric-k">Private Bytes</div><div class="metric-v">${m ? esc(fmtBytes(m.privateBytes)) : '—'}</div></div>
            <div class="metric"><div class="metric-k">Working Set</div><div class="metric-v">${m ? esc(fmtBytes(m.privateWs)) : '—'}</div></div>
            <div class="metric"><div class="metric-k">Processes</div><div class="metric-v">${m ? esc(m.processCount) : '—'}</div></div>
            <div class="metric"><div class="metric-k">Live Budget</div><div class="metric-v">${m ? esc(m.liveTabs + ' / ' + m.budget) : 'Auto'}</div></div>
          </div>
          ${actionRow('Memory snapshot', m ? `Tier: ${m.ramGb || '?'} GB RAM · Shell: ${fmtBytes(m.shellBytes || 0)}` : 'Click Refresh to sample owned SAPPION & WebView2 processes once.', 'Refresh Snapshot', 'send', 'data-rpc="refreshMemory"')}
        </div>
        <div class="group-label">Tuning</div>
        <div class="card">
          ${selRow('Live tab budget override', 'Target active tab count. Idle tabs suspend sooner under pressure to preserve unsaved edits.', 'tabs.liveBudget', [['0','Auto (by RAM)'],['4','4 (Low RAM)'],['7','7 (8 GB)'],['10','10 (16 GB)'],['16','16 (32 GB)'],['20','20 (64 GB+)']], 0, true)}
          ${swRow('Put inactive tabs to sleep', 'Lowers background WebView2 memory target and suspends idle tabs.', 'tabs.sleep', true)}
          ${swRow('Dim sleeping tabs', 'Slightly fade suspended tabs in the sidebar.', 'tabs.sleep.dim', true)}
          ${selRow('Tab sleep timeout', 'Minutes before idle background tabs call TrySuspend.', 'tabs.sleep.minutes', [['5','5 minutes'],['10','10 minutes'],['30','30 minutes'],['60','1 hour'],['120','2 hours']], 30, true)}
        </div>`;
    }

    case 'browsing':
      return `<div class="page-title">Browsing</div><div class="page-sub">Search engine, reading mode, video, and page defaults.</div>
        <div class="group-label">Searching</div>
        <div class="card">
          ${selRow('Search engine', 'Used when you type words instead of an address.', 'search.engine', [
            ['google','Google'],['duckduckgo','DuckDuckGo'],['bing','Bing'],['ecosia','Ecosia'],
            ['startpage','Startpage'],['kagi','Kagi'],['brave','Brave Search'],['qwant','Qwant'],['custom','Custom']
          ], 'google')}
          ${STATE.prefs['search.engine']==='custom' ? `<div class="row"><div class="row-info"><div class="row-title">Custom search URL</div><div class="row-desc">Use %s where the search words go.</div></div><div class="row-ctrl"><input type="text" style="width:280px" value="${esc(STATE.prefs['search.custom']||'')}" placeholder="https://example.com/?q=%s" data-change="setPref" data-key="search.custom"></div></div>` : ''}
          ${swRow('Suggestions from search engine', 'Off by default for privacy. Never sent in private tabs.', 'search.suggest', false)}
        </div>
        <div class="group-label">Reading &amp; Pages</div>
        <div class="card">
          ${swRow('Reading mode follows window theme', 'Switch article light/dark automatically with SAPPION.', 'reader.follows', true)}
)SHTML")
    + std::string(R"SHTML(          ${selRow('Default page zoom', 'Zoom applied to web pages.', 'pageZoom', [
            ['0.8','80%'],['0.9','90%'],['1','100%'],['1.1','110%'],['1.25','125%'],['1.5','150%']
          ], String(STATE.prefs.pageZoom||1), true)}
          ${swRow('Autofill contact information', 'Suggest names and addresses in normal tabs.', 'passwords.fill', false)}
          ${swRow('Picture-in-Picture toggle', 'Float the largest video on the page.', 'links.peek', true)}
        </div>`;

    case 'spaces':
      return `<div class="page-title">Spaces &amp; Pins</div><div class="page-sub">Separate workspaces with subtle color washes on the frame.</div>
        <div class="card">
          ${swRow('Enable Spaces', 'Group tabs under named workspaces like Personal and Work.', 'spaces', true)}
          ${STATE.spaces.map(s => `<div class="row"><div class="row-info"><div class="row-title"><span class="dot" style="background:${SPACE_COLORS[s.colour%6]};margin-right:8px;vertical-align:middle"></span>${esc(s.name)}</div><div class="row-desc">Workspace color #${esc(s.colour)}</div></div><div class="row-ctrl"><button class="btn btn-sm" data-action="send" data-rpc="switchSpace" data-id="${esc(s.id)}">Switch</button>${s.isFirst?'':`<button class="btn btn-sm btn-danger" data-action="send" data-rpc="deleteSpace" data-id="${esc(s.id)}">Remove</button>`}</div></div>`).join('')}
          <div class="row">
            <input id="newSpaceName" type="text" placeholder="New space name…" style="width:200px">
            <div class="row-ctrl">
              <select id="newSpaceColor"><option value="1">Blue</option><option value="2">Green</option><option value="3">Orange</option><option value="4">Red</option><option value="5">Violet</option><option value="0">Neutral</option></select>
              <button class="btn btn-primary" data-action="addSpace">Add Space</button>
            </div>
          </div>
        </div>`;

    case 'profiles':
      return `<div class="page-title">Profiles</div><div class="page-sub">Profiles keep cookies, saved sign-ins, bookmarks and history separate. Appearance and shortcuts are shared.</div>
        <div class="card">
          ${STATE.profiles.length === 0 ? `<div class="row"><div class="row-info"><div class="row-title"><span class="dot" style="background:${SPACE_COLORS[0]};margin-right:8px;vertical-align:middle"></span>Default</div><div class="row-desc">Active profile</div></div><span class="badge ok">Active</span></div>` :
            STATE.profiles.map(p => {
              const isAct = p.id === STATE.activeProfileId || p.active;
              return `<div class="row"><div class="row-info"><div class="row-title"><span class="dot" style="background:${SPACE_COLORS[(p.colour||0)%6]};margin-right:8px;vertical-align:middle"></span>${esc(p.name)}</div><div class="row-desc">${esc(p.id)}${p.isDefault?' · Default':''}</div></div><div class="row-ctrl">${isAct?'<span class="badge ok">Active</span>':`<button class="btn btn-sm" data-action="send" data-rpc="switchProfile" data-id="${esc(p.id)}">Switch</button>`}${p.isDefault?'':`<button class="btn btn-sm btn-danger" data-action="confirmDeleteProfile" data-id="${esc(p.id)}">${STATE.confirmKey==='prof:'+p.id?'Confirm Delete':'Delete'}</button>`}</div></div>`;
            }).join('')}
          <div class="row">
            <input id="newProfName" type="text" placeholder="New profile name (e.g. Work)" style="width:220px">
            <div class="row-ctrl">
              <select id="newProfColor"><option value="1">Blue</option><option value="2">Green</option><option value="3">Orange</option><option value="4">Red</option><option value="5">Violet</option><option value="0">Neutral</option></select>
              <button class="btn btn-primary" data-action="createProfile">Create Profile</button>
            </div>
          </div>
        </div>`;

    case 'passwords':
      return renderPasswordsSection();

    case 'privacy': {
      const hiddenHosts = Object.keys(STATE.hidden || {});
      const cf = STATE.clearFlags;
      const confirming = STATE.confirmKey === 'clearData';
      return `<div class="page-title">Privacy &amp; Security</div><div class="page-sub">Tracker blocking, third-party cookies, local anti-phishing, custom rules, and granular data clearing.</div>
        <div class="group-label">Blocking &amp; Protection</div>
        <div class="card">
          ${swRow('Block ads and trackers (Shield)', `${STATE.shieldRules} tracker & ad domains blocked before loading.`, 'shield', true)}
          ${segRow('Third-party cookies', 'Controls Edge tracking prevention and third-party Cookie header stripping.', 'privacy.thirdPartyCookies', [['off','Off'],['trackers','Trackers'],['all','Block all']], 'trackers')}
          ${swRow('Lookalike domain and phishing protection', '100% offline punycode, brand lookalike, and malicious URL checks.', 'privacy.phishing', true)}
          ${swRow('Microsoft SmartScreen reputation check', 'Off by default for zero-telemetry privacy. Opt-in sends URL hashes to Microsoft.', 'privacy.smartScreen', false)}
          ${swRow('Strip click tracking IDs', 'Removes fbclid, gclid, msclkid, ttclid, and utm_* parameters.', 'privacy.clickIDs', true)}
          ${swRow('Send Global Privacy Control (GPC)', 'Signals sites not to sell or share your data.', 'privacy.gpc', true)}
          ${swRow('Upgrade to HTTPS when possible', 'Failed HTTPS upgrades stop without retrying over HTTP.', 'privacy.httpsFirst', true)}
          ${swRow('Ask before allowing site permissions', 'Prompt for camera, microphone, location, and notifications.', 'notifications.ask', true)}
        </div>
        <div class="group-label">Custom filter rules (Adblock syntax)</div>
        <div class="card">
          <div class="row" style="flex-direction:column;align-items:stretch;gap:8px">
            <div class="row-desc">One rule per line: <span class="mono">||ads.example.com^</span>, <span class="mono">@@||allow.example.com^</span>, or plain domains. Stored in <span class="mono">filters.txt</span>.</div>
            <textarea id="customFiltersBox" placeholder="||example-tracker.com^&#10;@@||allowed.example.com^">${esc(STATE.customFilters)}</textarea>
            <div class="row-ctrl" style="justify-content:flex-end">
              <button class="btn" data-action="send" data-rpc="reloadCustomFilters">Reload from file</button>
              <button class="btn btn-primary" data-action="saveCustomFilters">Save Rules</button>
            </div>
          </div>
        </div>
        <div class="group-label">Hidden elements (${hiddenHosts.length} site${hiddenHosts.length===1?'':'s'})</div>
        <div class="card">
          ${hiddenHosts.length === 0 ? `<div class="empty">Nothing hidden yet. Press <span class="kbd">${keyLabel('Ctrl+Shift+H')}</span> on any site to hide banners or clutter.</div>` :
            hiddenHosts.map(h => `<div class="row"><div class="row-info"><div class="row-title">${esc(h)}</div><div class="row-desc">${(STATE.hidden[h]||[]).length} hidden rule(s)</div></div><button class="btn btn-sm btn-danger" data-action="send" data-rpc="clearHidden" data-host="${esc(h)}">Unhide all</button></div>`).join('')}
        </div>
        <div class="group-label">Clear browsing data</div>
        <div class="card">
          <div class="checks">
            <label class="chk"><input type="checkbox" data-clear-flag="history" ${cf.history?'checked':''}>Browsing history</label>
            <label class="chk"><input type="checkbox" data-clear-flag="cookies" ${cf.cookies?'checked':''}>Cookies</label>
            <label class="chk"><input type="checkbox" data-clear-flag="cache" ${cf.cache?'checked':''}>Cached files</label>
            <label class="chk"><input type="checkbox" data-clear-flag="storage" ${cf.storage?'checked':''}>Site storage</label>
            <label class="chk"><input type="checkbox" data-clear-flag="downloads" ${cf.downloads?'checked':''}>Downloads list</label>
          </div>
          <div class="row">
            <div class="row-ctrl">
              <span class="row-desc">Time range:</span>
              <select id="clearRange" data-change="clearRange">
                <option value="hour" ${cf.range==='hour'?'selected':''}>Last hour</option>
                <option value="day" ${cf.range==='day'?'selected':''}>Last 24 hours</option>
                <option value="week" ${cf.range==='week'?'selected':''}>Last 7 days</option>
                <option value="month" ${cf.range==='month'?'selected':''}>Last 4 weeks</option>
                <option value="all" ${cf.range==='all'?'selected':''}>All time</option>
              </select>
            </div>
            <div class="row-ctrl">
              ${confirming?`<button class="btn btn-sm" data-action="cancelConfirm">Cancel</button>`:''}
              <button class="btn btn-danger" data-action="clearBrowsingData">${confirming?'Confirm Clear':'Clear Selected Data'}</button>
            </div>
          </div>
        </div>`;
    }
    case 'permissions': {
      const perms = STATE.permissions || [];
      const httpEx = STATE.httpExceptions || [];
      return `<div class="page-title">Site Permissions</div><div class="page-sub">Rules apply to the exact address, including protocol and port. A bare host uses HTTPS. Private tabs do not save decisions.</div>
        <div class="card">
          <div class="grid-add" style="grid-template-columns:1.2fr 1fr .8fr auto">
            <input id="permHost" type="text" aria-label="Site address" placeholder="https://example.com:8443">
            <select id="permKind">${PERM_KINDS.map(([k,l])=>`<option value="${esc(k)}">${esc(l)}</option>`).join('')}</select>
            <select id="permDecision"><option value="allow">Allow</option><option value="deny">Block</option><option value="ask">Ask</option></select>
            <button class="btn btn-primary" data-action="addPermission">Set</button>
          </div>
          ${perms.length === 0 ? `<div class="empty">No site overrides yet. Decisions you make at prompts appear here.</div>` :
            perms.map(p => `<div class="row">
              <div class="row-info"><div class="row-title">${esc(p.host)}</div><div class="row-desc">${esc(p.label || p.kind)}</div></div>
              <div class="row-ctrl">
                <select data-change="setPerm" data-host="${esc(p.host)}" data-kind="${esc(p.kind)}">
                  <option value="ask" ${p.decision==='ask'?'selected':''}>Ask</option>
                  <option value="allow" ${p.decision==='allow'?'selected':''}>Allow</option>
                  <option value="deny" ${p.decision==='deny'?'selected':''}>Block</option>
                </select>
                <button class="btn btn-sm btn-danger" data-action="send" data-rpc="resetSitePermission" data-host="${esc(p.host)}" data-kind="${esc(p.kind)}">Reset</button>
              </div>
            </div>`).join('')}
        </div>
        ${httpEx.length ? `<div class="group-label">HTTP exceptions (${httpEx.length})</div><div class="card">${httpEx.map(h=>`<div class="row"><div class="row-info"><div class="row-title">${esc(h)}</div><div class="row-desc">Plain HTTP allowed</div></div><button class="btn btn-sm btn-danger" data-action="send" data-rpc="removeHttpException" data-host="${esc(h)}">Remove</button></div>`).join('')}</div>`:''}
        <div class="list-toolbar" style="margin-top:14px">
          <button class="btn btn-danger" data-action="confirmClearPerms">${STATE.confirmKey==='clearPerms'?'Confirm Reset All Permissions':'Reset All Permissions'}</button>
        </div>`;
    }

    case 'extensions': {
      const active = STATE.extensionActive, requested = STATE.extensionRequested;
      const pending = requested && !active, turningOff = active && !requested;
      const installed = STATE.extensions || [];
      return `<div class="page-title">Extensions</div>
        <div class="page-sub">Unpacked Manifest V3 extensions for this profile. Private browsing and Settings are isolated. Some Chrome APIs and toolbar popups are unavailable.</div>
        <div class="card">
          <div class="row">
            <div class="row-info"><div class="row-title">WebView2 extensions</div>
)SHTML")
    + std::string(R"SHTML(              <div class="row-desc">${turningOff ? 'Restart SAPPION to turn off extensions for all profiles.' : pending ? 'Close SAPPION and reopen it to finish enabling extensions.' : active ? 'Select manifest.json in a trusted local folder. Keep that folder in place.' : 'Off by default. Enabling support requires a restart.'}</div>
            </div>
            ${pending ? '<span class="badge">Restart required</span>' : `<button class="btn" data-action="send" data-rpc="loadExtension">${turningOff ? 'Keep enabled' : active ? 'Load unpacked…' : 'Enable extensions'}</button>`}
            ${requested ? '<button class="btn btn-sm" data-action="send" data-rpc="disableExtensionSupport">' + (pending ? 'Cancel' : 'Turn off support') + '</button>' : ''}
          </div>
        </div>
        ${active ? `<div class="group-label">Current profile</div><div class="card">
          ${STATE.extensionError || !installed.length ? `<div class="row"><div class="row-info"><div class="row-desc">${STATE.extensionError ? 'Unable to read extensions for this profile.' : STATE.extensions ? 'No extensions installed.' : 'Checking extensions…'}</div></div><button class="btn btn-sm" data-action="send" data-rpc="listExtensions">Refresh</button></div>` :
          installed.map(e => `<div class="row">
            <div class="row-info"><div class="row-title" style="overflow-wrap:anywhere"><bdi>${esc(e.name)}</bdi></div><div class="row-desc">${e.enabled ? 'Enabled' : 'Disabled'}</div></div>
            <button class="btn btn-sm" data-action="send" data-rpc="${e.enabled ? 'disableExtension' : 'enableExtension'}" data-id="${esc(e.id)}">${e.enabled ? 'Disable' : 'Enable'}</button>
            <button class="btn btn-sm btn-danger" data-action="removeExtension" data-id="${esc(e.id)}">${STATE.confirmKey === 'ext:' + e.id ? 'Confirm removal' : 'Remove'}</button>
          </div>`).join('')}
        </div>` : ''}`;
    }

    case 'keyboard': {
      const bindings=STATE.bindings.map(b=>({...b,key:STATE.prefs['keyboard.bindings']?.[b.original] || b.original}));
      const used=new Set(bindings.map(b=>b.key));
      return `<div class="page-title">Keyboard &amp; Mouse</div><div class="page-sub">Choose a shortcut for each action. Unavailable keys are already assigned. Ctrl+1 through Ctrl+9 select tabs.</div>
        <div class="card">
          ${swRow('Backspace goes back', 'Go back when the browser frame has focus.', 'keys.backspaceBack', false)}
          ${actionRow('Keyboard shortcuts', 'Return every command to its original key combination.', 'Restore defaults', 'send', 'data-rpc="resetShortcuts"')}
        </div>
        <div class="group-label">Browser commands</div>
        <div class="card">${bindings.map(b=>`<div class="row">
          <div class="row-info"><div class="row-title">${esc(b.name)}</div>${b.key===b.original?'':`<div class="row-desc">Default · ${esc(b.original)}</div>`}</div>
          <div class="binding"><select aria-label="${esc(b.name)}" data-change="shortcut" data-original="${esc(b.original)}">
            ${STATE.keyChoices.map(k=>`<option ${b.key===k?'selected':used.has(k)?'disabled':''}>${esc(k)}</option>`).join('')}
          </select><button class="btn btn-sm" data-action="restoreKey" data-original="${esc(b.original)}" ${used.has(b.original)?'disabled':''}>Reset</button></div>
        </div>`).join('')}</div>`;
    }
    case 'about':
      return `<div class="brand-head"><div class="brand-mark">S</div><div><div class="page-title" style="margin:0">SAPPION</div><div class="page-sub" style="margin:0">Windows · Version ${esc(STATE.version)}</div></div></div>
        <div class="card">
          ${actionRow('sappion.com','Visit the SAPPION website.', 'Open website', 'openUrl', 'data-url="https://sappion.com/" data-new-tab="1"')}
          ${swRow('Developer Tools', 'Allow inspection of web pages.', 'devtools', true)}
        </div>`;
  }
  return '';
}

function renderPasswordsSection() {
  return `<div class="page-title">Passwords</div>
    <div class="page-sub">Control how SAPPION saves sign-ins on this device.</div>
    <div class="card">
      <div class="profile-card">${ICONS.key}<div><div class="row-title">${esc(STATE.profileName || 'Current profile')}</div><div class="row-desc">Saved passwords stay separate for each profile. Private tabs always have saving turned off.</div></div></div>
      ${swRow('Offer to save passwords', 'Applies to normal tabs. Turning this off keeps existing passwords.', 'passwords.save', false)}
    </div>
    <div class="group-label">Sign-in options</div>
    <div class="card">${actionRow('Windows Hello and passkeys',STATE.helloAvailable?'Windows Hello is available on this PC. Supported sites can offer passkey sign-in.':'Check your Windows sign-in options to set up Windows Hello.', 'Open Windows settings', 'send', 'data-rpc="signInOptions"')}</div>
    <div class="group-label">Saved passwords</div>
    <div class="card">${actionRow('Remove saved passwords', 'WebView2 keeps individual logins private. Removing all saved passwords for this profile requires confirmation.', 'Remove all…', 'send', 'data-rpc="clearPasswords"', 'btn-danger')}</div>`;
}

function renderBookmarksListHtml() {
  const q = STATE.query.toLowerCase();
  const list = STATE.bookmarks.filter(b => !q || (b.title+' '+b.url+' '+(b.folder||'')).toLowerCase().includes(q));
  if (list.length === 0) return `<div class="empty">No bookmarks found.</div>`;
  return list.map(b => `<div class="item-row">
    <div class="item-meta" data-action="openUrl" data-url="${esc(b.url)}"><div class="item-title">${esc(b.title)}</div><div class="item-sub">${esc(b.folder?b.folder+' · ':'')}${esc(b.url)}</div></div>
    <div class="item-actions"><button class="btn btn-sm" data-action="openUrl" data-url="${esc(b.url)}" data-new-tab="1">New Tab</button><button class="btn btn-sm btn-danger" data-action="send" data-rpc="deleteBookmark" data-id="${esc(b.id)}">Delete</button></div>
  </div>`).join('');
}

function renderBookmarks() {
  return `<div class="page-title">Bookmarks</div><div class="page-sub">${STATE.bookmarks.length} saved bookmark(s). Press <span class="kbd">${keyLabel('Ctrl+Shift+B')}</span> on any page to save it.</div>
    <div class="list-toolbar">
      <input id="bmSearch" type="text" placeholder="Filter bookmarks…" value="${esc(STATE.query)}" data-input="searchList">
      <button class="btn" data-action="send" data-rpc="importBrowserBookmarks" data-browser="edge">Import Edge</button>
      <button class="btn" data-action="send" data-rpc="importBrowserBookmarks" data-browser="chrome">Import Chrome</button>
      <button class="btn" data-action="send" data-rpc="importBookmarksHtml">Import HTML</button>
      <button class="btn" data-action="send" data-rpc="exportBookmarksHtml">Export HTML</button>
    </div>
    <div class="card">
      <div class="grid-add" style="grid-template-columns:1fr 1.5fr auto">
        <input id="bmTitle" type="text" placeholder="Title">
        <input id="bmUrl" type="url" placeholder="https://example.com">
        <button class="btn btn-primary" data-action="addBookmark">Add</button>
      </div>
      <div id="bmList">${renderBookmarksListHtml()}</div>
    </div>`;
}

function renderHistoryListHtml() {
  const q = STATE.query.toLowerCase();
  const list = STATE.history.filter(h => !q || (h.title+' '+h.url).toLowerCase().includes(q));
  if (list.length === 0) return `<div class="empty">No history entries yet.</div>`;
  return list.map(h => `<div class="item-row">
    <div class="item-meta" data-action="openUrl" data-url="${esc(h.url)}"><div class="item-title">${esc(h.title||h.url)}</div><div class="item-sub">${esc(h.url)}</div></div>
    <div class="item-actions"><span class="badge">${esc(h.count)}×</span><button class="btn btn-sm btn-danger" data-action="send" data-rpc="deleteHistory" data-url="${esc(h.url)}">Remove</button></div>
  </div>`).join('');
}

function renderHistory() {
  return `<div class="page-title">History</div><div class="page-sub">Private tabs are never stored here.</div>
    <div class="list-toolbar">
      <input id="histSearch" type="text" placeholder="Search history…" value="${esc(STATE.query)}" data-input="searchList">
      <button class="btn btn-danger" data-action="confirmClearHistory">${STATE.confirmKey==='clearHist'?'Confirm Clear All':'Clear All'}</button>
    </div>
    <div class="card"><div id="histList">${renderHistoryListHtml()}</div></div>`;
}

function renderDownloads() {
  const dls = STATE.downloads || [];
  const active = dls.filter(d => d.state === 'downloading' || d.state === 'probing' || d.state === 'queued' || d.state === 'merging');
  const totalSpeed = active.reduce((s, d) => s + Number(d.speedBps || 0), 0);
  return `<div class="page-title">Downloads</div><div class="page-sub">${active.length ? `${active.length} active · ${fmtBytes(totalSpeed)}/s` : 'Files downloaded with parallel WinHTTP engine or WebView2 fallback.'}</div>
    <div class="list-toolbar">
      <button class="btn" data-action="send" data-rpc="openDownloadsFolder">Open Folder</button>
      <button class="btn" data-action="send" data-rpc="clearCompletedDownloads">Clear Completed</button>
    </div>
    <div class="card">${dls.length===0?`<div class="empty">No downloads yet.</div>`:dls.map(d=>{
      const st = String(d.state || '').toLowerCase();
      const total = Number(d.total || d.totalBytes || 0);
      const recv = Number(d.received || d.receivedBytes || 0);
      const pct = total > 0 ? Math.min(100, Math.round(recv * 100 / total)) : 0;
      const spd = Number(d.speedBps || 0);
      const eta = fmtEta(d.etaSeconds);
      const conns = Number(d.activeConnections || d.connections || 0);
      const idAttr = `data-id="${esc(d.id ?? '')}" data-path="${esc(d.path || d.fullPath || '')}"`;
      const isAct = st === 'downloading' || st === 'probing' || st === 'queued';
      const isPaused = st === 'paused';
      const isDone = st === 'completed';
      const isFail = st === 'failed' || st === 'cancelled' || st === 'interrupted';
      const badgeCls = isDone ? 'ok' : (isFail ? 'err' : (isAct ? 'warn' : ''));
      return `<div class="item-row" style="align-items:flex-start">
        <div class="item-meta" data-action="openDownload" ${idAttr}>
          <div class="item-title">${esc(d.fileName)}</div>
          <div class="item-sub">${total>0?`${fmtBytes(recv)} / ${fmtBytes(total)} (${pct}%)`:fmtBytes(recv)}${isAct&&spd>0?` · ${fmtBytes(spd)}/s`:''}${isAct&&eta?` · ${eta} left`:''}${conns>0?` · ${conns} conn`:''}</div>
          ${(isAct || isPaused) && total>0 ? `<div class="prog"><div class="prog-fill" style="width:${pct}%"></div></div>` : ''}
        </div>
        <div class="item-actions">
          <span class="badge ${badgeCls}">${esc(d.state)}</span>
          ${isAct?`<button class="btn btn-sm" data-action="send" data-rpc="pauseDownload" ${idAttr}>Pause</button><button class="btn btn-sm btn-danger" data-action="send" data-rpc="cancelDownload" ${idAttr}>Cancel</button>`:''}
          ${isPaused?`<button class="btn btn-sm" data-action="send" data-rpc="resumeDownload" ${idAttr}>Resume</button><button class="btn btn-sm btn-danger" data-action="send" data-rpc="cancelDownload" ${idAttr}>Cancel</button>`:''}
          ${isFail?`<button class="btn btn-sm" data-action="send" data-rpc="retryDownload" ${idAttr}>Retry</button>`:''}
          ${isDone?`<button class="btn btn-sm" data-action="openDownload" ${idAttr}>Open</button><button class="btn btn-sm" data-action="showDownload" ${idAttr}>Show</button>`:''}
          <button class="btn btn-sm btn-danger" data-action="send" data-rpc="removeDownload" ${idAttr}>Remove</button>
        </div>
      </div>`;
    }).join('')}</div>`;
}

function renderArchive() {
  return `<div class="page-title">Archived Tabs</div><div class="page-sub">Recently closed tabs. Press <span class="kbd">${keyLabel('Ctrl+Shift+T')}</span> anytime to reopen the last one.</div>
    <div class="list-toolbar"><button class="btn" data-action="send" data-rpc="clearArchive">Clear Archive</button></div>
    <div class="card">${STATE.archive.length===0?`<div class="empty">No archived tabs yet.</div>`:STATE.archive.map(a=>`<div class="item-row">
      <div class="item-meta" data-action="openUrl" data-url="${esc(a.url)}" data-new-tab="1"><div class="item-title">${esc(a.title||a.url)}</div><div class="item-sub">${esc(a.url)}</div></div>
)SHTML")
    + std::string(R"SHTML(      <button class="btn btn-sm" data-action="openUrl" data-url="${esc(a.url)}" data-new-tab="1">Restore</button>
    </div>`).join('')}</div>`;
}

function renderImport() {
  return `<div class="page-title">Bring Things Over</div><div class="page-sub">Import bookmarks from a local file or browser.</div>
    <div class="card">
      ${actionRow('Microsoft Edge', 'Imports bookmarks from your default Edge profile.', 'Import Bookmarks', 'send', 'data-rpc="importBrowserBookmarks" data-browser="edge"', 'btn-primary')}
      ${actionRow('Google Chrome', 'Imports bookmarks from your default Chrome profile.', 'Import Bookmarks', 'send', 'data-rpc="importBrowserBookmarks" data-browser="chrome"')}
      ${actionRow('Brave', 'Imports bookmarks from your default Brave profile.', 'Import Bookmarks', 'send', 'data-rpc="importBrowserBookmarks" data-browser="brave"')}
      ${actionRow('Bookmarks HTML', 'Import a Netscape bookmarks.html file from any browser.', 'Choose HTML…', 'send', 'data-rpc="importBookmarksHtml"')}
    </div>`;
}
function captureFocus() {
  const el = document.activeElement;
  if (!el || !el.id) return null;
  if (el.tagName !== 'INPUT' && el.tagName !== 'TEXTAREA') return null;
  return {id:el.id, start:el.selectionStart, end:el.selectionEnd};
}
function restoreFocus(info) {
  if (!info) return;
  const el = document.getElementById(info.id);
  if (!el) return;
  el.focus({preventScroll:true});
  try {
    if (typeof info.start === 'number' && typeof info.end === 'number')
      el.setSelectionRange(info.start, info.end);
  } catch (_) {}
}

function renderView() {
  const el = document.getElementById('view');
  const main = document.getElementById('mainScroll');
  const scrollTop = main ? main.scrollTop : 0;
  const foc = captureFocus();

  if (STATE.route === 'settings') {
    if (STATE.query.trim()) {
      const q = STATE.query.trim().toLowerCase();
      const matches = [];
      for (const grp of SETTINGS_PAGES) {
        for (const p of grp) {
          if ((p.title+' '+(p.id==='themes'?'background color site shortcuts':p.id==='keyboard'?'shortcuts key bindings':'')).toLowerCase().includes(q))
            matches.push(actionRow(p.title,'','Open','go',`data-route="settings" data-page="${p.id}"`));
          const tmp = document.createElement('div');
          tmp.innerHTML = renderSettingsPage(p.id);
          tmp.querySelectorAll('.row[data-search]').forEach(r => {
            if (!r.getAttribute('data-search').toLowerCase().includes(q)) return;
            if (r.querySelector('[data-rpc]')) matches.push(actionRow(r.querySelector('.row-title').textContent,p.title,'Open','go',`data-route="settings" data-page="${p.id}"`));
            else matches.push(r.outerHTML);
          });
        }
      }
      el.innerHTML = `<div class="page-title">Search: "${esc(STATE.query)}"</div><div class="page-sub">${matches.length} matching setting(s)</div><div class="card">${matches.length?matches.join(''):'<div class="empty">No settings match.</div>'}</div>`;
      restoreFocus(foc);
      return;
    }
    el.innerHTML = renderSettingsPage(STATE.page);
  } else if (STATE.route === 'bookmarks') el.innerHTML = renderBookmarks();
  else if (STATE.route === 'history') el.innerHTML = renderHistory();
  else if (STATE.route === 'downloads') el.innerHTML = renderDownloads();
  else if (STATE.route === 'archive') el.innerHTML = renderArchive();
  else if (STATE.route === 'import') el.innerHTML = renderImport();
  else el.innerHTML = renderSettingsPage('general');

  if (main) main.scrollTop = scrollTop;
  restoreFocus(foc);
}

function render() {
  applyTheme();
  ensureRail();
  renderView();
}

// Single delegated click listener (P0 BUG-01: eliminates ALL inline JS string interpolation!)
document.addEventListener('click', ev => {
  const target = ev.target.closest('[data-action]');
  if (!target) return;
  const act = target.dataset.action;
  if (act === 'unlink') {
    setPref('home.links',STATE.prefs['home.links'].filter((l,i)=>i!==Number(target.dataset.index)));
  } else if (act === 'restoreKey') {
    const original=target.dataset.original;
    send('bindShortcut',{original,key:original});
  } else if (act === 'go') {
    go(target.dataset.route || 'settings', target.dataset.page);
  } else if (act === 'removeExtension') {
    const id = target.dataset.id;
    if (STATE.confirmKey === 'ext:' + id) {
      STATE.confirmKey = '';
      send('removeExtension', {id});
    } else { STATE.confirmKey = 'ext:' + id; renderView(); }
  } else if (act === 'togglePref') {
    const k = target.dataset.key;
    const def = target.dataset.def === '1';
    setPref(k, !(STATE.prefs[k] ?? def));
  } else if (act === 'setPref') {
    const k = target.dataset.key;
    const v = target.dataset.bool === '1' ? (target.dataset.val === 'true') : target.dataset.val;
    setPref(k, v);
  } else if (act === 'send') {
    const rpc = target.dataset.rpc;
    const payload = {};
    if (target.dataset.id) payload.id = isFinite(Number(target.dataset.id)) && /^\d+$/.test(target.dataset.id) ? Number(target.dataset.id) : target.dataset.id;
    if (target.dataset.path) payload.path = target.dataset.path;
    if (target.dataset.url) payload.url = target.dataset.url;
    if (target.dataset.host) payload.host = target.dataset.host;
    if (target.dataset.browser) payload.browser = target.dataset.browser;
    if (target.dataset.kind) payload.kind = target.dataset.kind;
    if (target.dataset.copy === '1') payload.copy = true;
    send(rpc, payload);
  } else if (act === 'openUrl') {
    const url = safeUrl(target.dataset.url);
    if (url) send('openUrl', {url, newTab: target.dataset.newTab === '1'});
  } else if (act === 'openDownload') {
    send('openDownloadFile', {id: target.dataset.id ? Number(target.dataset.id) || target.dataset.id : '', path: target.dataset.path || ''});
  } else if (act === 'showDownload') {
    send('showDownloadInFolder', {id: target.dataset.id ? Number(target.dataset.id) || target.dataset.id : '', path: target.dataset.path || ''});
  } else if (act === 'addBookmark') {
    const t = (document.getElementById('bmTitle')?.value || '').trim();
    const u = (document.getElementById('bmUrl')?.value || '').trim();
    if (u) {
      send('addBookmark', {title:t, url:u});
      document.getElementById('bmTitle').value = '';
      document.getElementById('bmUrl').value = '';
    }
  } else if (act === 'addSpace') {
    const n = (document.getElementById('newSpaceName')?.value || '').trim();
    const c = Number(document.getElementById('newSpaceColor')?.value || 0);
    if (n) { send('addSpace', {name:n, colour:c}); document.getElementById('newSpaceName').value = ''; }
  } else if (act === 'createProfile') {
    const n = (document.getElementById('newProfName')?.value || '').trim();
    const c = Number(document.getElementById('newProfColor')?.value || 0);
    if (n) { send('createProfile', {name:n, colour:c}); document.getElementById('newProfName').value = ''; }
  } else if (act === 'confirmDeleteProfile') {
    const id = target.dataset.id;
    if (STATE.confirmKey === 'prof:' + id) { STATE.confirmKey = ''; send('deleteProfile', {id}); }
    else { STATE.confirmKey = 'prof:' + id; renderView(); }
  } else if (act === 'addPermission') {
    const host = (document.getElementById('permHost')?.value || '').trim();
    const kind = document.getElementById('permKind')?.value || 'camera';
    const decision = document.getElementById('permDecision')?.value || 'ask';
    if (host) send('setSitePermission', {host, kind, decision});
  } else if (act === 'confirmClearPerms') {
    if (STATE.confirmKey === 'clearPerms') { STATE.confirmKey = ''; send('clearSitePermissions'); }
    else { STATE.confirmKey = 'clearPerms'; renderView(); }
  } else if (act === 'saveCustomFilters') {
    STATE.customFilters = document.getElementById('customFiltersBox')?.value || '';
    send('saveCustomFilters', {rules: STATE.customFilters});
  } else if (act === 'clearBrowsingData') {
    if (STATE.confirmKey === 'clearData') {
      STATE.confirmKey = '';
      send('clearBrowsingData', Object.assign({}, STATE.clearFlags));
    } else {
      STATE.confirmKey = 'clearData';
      renderView();
    }
  } else if (act === 'cancelConfirm') {
    STATE.confirmKey = '';
    renderView();
  } else if (act === 'confirmClearHistory') {
    if (STATE.confirmKey === 'clearHist') { STATE.confirmKey = ''; send('clearHistory'); }
    else { STATE.confirmKey = 'clearHist'; renderView(); }

  }
});

document.addEventListener('submit', ev=>{
  if (!ev.target.matches('form.links')) return;
  ev.preventDefault();
  const [label,field]=ev.target.querySelectorAll('input'), name=label.value.trim();
  if (!name) {label.focus();return;}
  let url;
  try {
    url=new URL(field.value);
    if(url.protocol!=='https:' || url.username || url.password || /[@\\]/.test(url.href) || url.href.length>2048) throw Error();
  } catch {
    field.setCustomValidity('Enter an HTTPS address without account details.');
    field.reportValidity();
    field.setCustomValidity('');
    return;
  }
  const links=[...(STATE.prefs['home.links']||[])];
  links[Number(ev.target.dataset.index)]={name,url:url.href};
  setPref('home.links',links);
});

document.addEventListener('change', ev => {
  const el = ev.target;
  if (el.dataset.clearFlag) {
    STATE.clearFlags[el.dataset.clearFlag] = Boolean(el.checked);
    return;
  }
  if (el.dataset.change === 'color') {
    setPref(el.dataset.key,el.value);
    if (STATE.prefs['home.theme']!=='custom') setPref('home.theme','custom');
  } else if (el.dataset.change === 'shortcut') {
    send('bindShortcut',{original:el.dataset.original,key:el.value});
  } else if (el.dataset.action === 'setPrefSel') {
    const v = el.dataset.num === '1' ? Number(el.value) : el.value;
    setPref(el.dataset.key, v);
  } else if (el.dataset.change === 'setPref') {
    setPref(el.dataset.key, el.value);
  } else if (el.dataset.change === 'clearRange') {
    STATE.clearFlags.range = el.value;
  } else if (el.dataset.change === 'setPerm') {
    send('setSitePermission', {host:el.dataset.host, kind:el.dataset.kind, decision:el.value});
  }
});

// Focus-preserving live search (P1 BUG-28: NEVER rebuilds the focused <input>!)
document.addEventListener('input', ev => {
  const el = ev.target;
  if (el.dataset.input === 'search') {
    STATE.query = el.value;
    renderView();
  } else if (el.dataset.input === 'searchList') {
    STATE.query = el.value;
    if (STATE.route === 'bookmarks') {
      const box = document.getElementById('bmList');
      if (box) box.innerHTML = renderBookmarksListHtml();
    } else if (STATE.route === 'history') {
      const box = document.getElementById('histList');
      if (box) box.innerHTML = renderHistoryListHtml();
    }
  }
});

window.chrome?.webview?.addEventListener('message', event => {
  const data = event.data;
  if (!data || typeof data !== 'object') return;
  if (data.route && (data.route !== STATE.route || data.page !== STATE.page)) {
    STATE.profileName='';
    STATE.helloAvailable=false;
    for (const key of ['history','bookmarks','downloads','archive','profiles','spaces','permissions','httpExceptions'])
      STATE[key] = [];
    STATE.hidden = {};
    STATE.customFilters = '';
    STATE.extensions = null;
    STATE.query = '';
    STATE.confirmKey = '';
    STATE.memory = null;
    const input = document.getElementById('railSearch');
    if (input) input.value = '';
    const main = document.querySelector('.main');
    if (main) main.scrollTop = 0;
  }
  if (data.route) STATE.route = data.route;
  if (typeof data.page === 'string') STATE.page = data.page;
  if (typeof data.archiveCount === 'number') STATE.archiveCount = data.archiveCount;
  if (data.prefs) {
    STATE.prefs = data.prefs;
    if (STATE.prefs['ui.animations']===false) STATE.prefs['motion.reduce']=true;
  }
  if (data.bookmarks) STATE.bookmarks = data.bookmarks;
  if (data.history) STATE.history = data.history;
  if (data.downloads) STATE.downloads = data.downloads;
  if (data.spaces) STATE.spaces = data.spaces;
  if (data.profiles) STATE.profiles = data.profiles;
  if (data.activeProfileId) STATE.activeProfileId = data.activeProfileId;
  if (data.permissions) STATE.permissions = data.permissions;
  if (data.httpExceptions) STATE.httpExceptions = data.httpExceptions;
  if (typeof data.extensionActive === 'boolean') STATE.extensionActive = data.extensionActive;
)SHTML")
    + std::string(R"SHTML(  if (typeof data.extensionRequested === 'boolean') STATE.extensionRequested = data.extensionRequested;
  if (Array.isArray(data.extensions)) {
    STATE.extensions = data.extensions;
    STATE.extensionError = !!data.extensionError;
    STATE.confirmKey = '';
  }
  if (data.route === 'settings' && data.page === 'extensions' && data.extensionActive) send('listExtensions');
  if (data.archive) STATE.archive = data.archive;
  if (data.hidden) STATE.hidden = data.hidden;
  if (typeof data.customFilters === 'string') STATE.customFilters = data.customFilters;
  if (data.memory) STATE.memory = data.memory;
  if (typeof data.profileName === 'string') STATE.profileName=data.profileName;
  if (typeof data.helloAvailable === 'boolean') STATE.helloAvailable = data.helloAvailable;
  if (typeof data.shieldRules === 'number') STATE.shieldRules = data.shieldRules;
  if (data.version) STATE.version = data.version;
  if (data.toast) toast(data.toast);
  render();
});

const sp = new URLSearchParams(location.search);
if (sp.get('route')) STATE.route = sp.get('route');
if (sp.get('page')) STATE.page = sp.get('page');
render();
send('ready');
</script>
</body>
</html>)SHTML");
    return s;
}

} // namespace search_pages
