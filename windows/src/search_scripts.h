// Auto-extracted verbatim Tier-0 JS payloads from Sources/Search/Reader.swift & Curtain.swift.
// Re-run windows/tools/extract_scripts.py after syncing upstream Sources/.
// Security note (BUG-02): document.title='__SEARCH_HIDE__:' has been removed completely.
// Use kCurtainPicker + window.__searchPickerArm(nonce) / window.__searchPollHidden(nonce)
// (or search_js::makePickerStartScript / makePickerPollScript) instead.
#pragma once
#include <string>
#include <string_view>

namespace search_js {

inline const char* kReaderSheet = R"SRCSS(:root{color-scheme:light;--r-ground:#fff;--r-ink:#171717;--r-quiet:#a3a3a3;--r-aside:#555;--r-rule:#e8e8e8;--r-code:#f5f5f5;--r-picture:none}@media (prefers-color-scheme:dark){:root:not([data-office-look=light]){color-scheme:dark;--r-ground:#1c1c1c;--r-ink:#e0e0e0;--r-quiet:#8a8a8a;--r-aside:#a8a8a8;--r-rule:#333;--r-code:#2a2a2a;--r-picture:brightness(.92)}}:root[data-office-look=dark]{color-scheme:dark;--r-ground:#1c1c1c;--r-ink:#e0e0e0;--r-quiet:#8a8a8a;--r-aside:#a8a8a8;--r-rule:#333;--r-code:#2a2a2a;--r-picture:brightness(.92)}html,body{background:var(--r-ground) !important;margin:0 !important;padding:0 !important}#office-reader{max-width:38em;margin:0 auto;padding:72px 24px 160px;font:400 18px/1.72 ui-serif,Georgia,"Times New Roman",serif;color:var(--r-ink)}#office-reader h1{font:600 30px/1.24 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;margin:0 0 8px;letter-spacing:-0.01em}#office-reader .office-from{font:400 12px/1 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;color:var(--r-quiet);margin:0 0 40px;text-transform:uppercase;letter-spacing:.06em}#office-reader p{margin:0 0 1.35em}#office-reader img,#office-reader video,#office-reader iframe{max-width:100%;height:auto;border-radius:6px;margin:1.6em 0;display:block}#office-reader img{filter:var(--r-picture)}#office-reader iframe{width:100%;aspect-ratio:16/9;height:auto;border:0}#office-reader svg{max-width:100%}#office-reader iframe.office-chart{aspect-ratio:auto}#office-reader figure{margin:1.8em 0}#office-reader figcaption{font:400 13px/1.5 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;color:var(--r-quiet);margin-top:.6em}#office-reader figcaption > * + *{margin-left:.35em}#office-reader .office-above{font:400 14px/1.55 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;color:var(--r-aside);margin:0 0 1.6em}#office-reader .office-above ul{padding-left:1.2em}#office-reader .office-above h2{margin:.4em 0}#office-reader a{color:var(--r-ink);text-underline-offset:3px}#office-reader h2,#office-reader h3{font:600 20px/1.3 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;margin:2em 0 .6em}#office-reader h4,#office-reader h5,#office-reader h6{font:600 16px/1.4 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;margin:1.8em 0 .5em}#office-reader pre,#office-reader code,#office-reader kbd{font-family:ui-monospace,monospace;font-size:14px}#office-reader pre{background:var(--r-code);padding:14px;border-radius:8px;overflow:auto}#office-reader blockquote{margin:1.6em 0;padding-left:1.2em;border-left:2px solid var(--r-rule);color:var(--r-aside)}#office-reader ul,#office-reader ol{margin:0 0 1.35em;padding-left:1.4em}#office-reader ul{list-style:disc outside}#office-reader ol{list-style:decimal outside}#office-reader li>ul{list-style-type:circle}#office-reader :not(pre)>code{background:var(--r-code);padding:.1em .35em;border-radius:4px}#office-reader li{margin:.3em 0}#office-reader li>ul,#office-reader li>ol{margin-bottom:0}#office-reader hr{border:0;border-top:1px solid var(--r-rule);margin:2.4em 0}#office-reader .office-wide{overflow-x:auto;margin:1.6em 0}#office-reader table{border-collapse:collapse;font:400 15px/1.5 "Segoe UI Variable","Segoe UI",system-ui,sans-serif}#office-reader th,#office-reader td{border-bottom:1px solid var(--r-rule);padding:8px 12px 8px 0;text-align:left;vertical-align:top}#office-reader th{font-weight:600}#office-reader .office-part{font:600 16px/1.4 "Segoe UI Variable","Segoe UI",system-ui,sans-serif;margin:1.8em 0 .5em}#office-reader details{margin:0 0 1.35em}#office-reader summary{cursor:pointer})SRCSS";

inline const std::string& kReaderScriptStr() {
    static const std::string s = std::string(R"SRJS(    function present(wrap, title, from, sheet) {
      // Light unless reading mode follows the window (`readerLook`, when given).
      var chosen = typeof readerLook === 'string' ? readerLook : 'light';
      if (chosen === 'system') document.documentElement.removeAttribute('data-office-look');
      else document.documentElement.setAttribute('data-office-look', chosen);
      var theirs = document.querySelectorAll('style, link[rel~="stylesheet" i]');
      for (var i = 0; i < theirs.length; i++) {
        if ((theirs[i].id || '').indexOf('office-') !== 0) theirs[i].remove();
      }
      document.documentElement.removeAttribute('style');
      document.body.removeAttribute('style');
      var style = document.createElement('style');
      style.id = 'office-reader-sheet';
      style.textContent = sheet;
      var top = document.createElement('h1');
      top.textContent = title;
      var line = document.createElement('p');
      line.className = 'office-from';
      line.textContent = from;
      wrap.id = 'office-reader';
      document.body.innerHTML = '';
      (document.head || document.documentElement).appendChild(style);
      wrap.insertBefore(line, wrap.firstChild);
      wrap.insertBefore(top, wrap.firstChild);
      document.body.appendChild(wrap);
      window.scrollTo(0, 0);
    }

      function prose(el) {
        var paragraphs = el.querySelectorAll('p');
        if (paragraphs.length < 2) return 0;
        var letters = 0;
        for (var i = 0; i < paragraphs.length; i++) {
          letters += (paragraphs[i].innerText || '').length;
        }
        if (letters < 400) return 0;
        // A rail of related links has plenty of text and nothing to read.
        // What tells such a rail from an article is not how many links it
        // holds but how much of it they are: a rail is almost all link, an
        // article that cites its sources a tenth of itself at most. Counting
        // them punished every article with citations, by 14 apiece, until a
        // stray box of four link-free paragraphs outscored the article it sat
        // beside (#757). The ratio is taken from textContent, which asks for
        // no layout, and both halves of it are measured the same way.
        var whole = (el.textContent || '').length;
        if (!whole) return 0;
        var inside = 0, links = el.querySelectorAll('a');
        for (var j = 0; j < links.length; j++) {
          inside += (links[j].textContent || '').length;
        }
        return letters * (1 - Math.min(inside / whole, 1));
      }

      function best() {
        var candidates = document.querySelectorAll(
          'article, main, [role="main"], .post, .entry, .article, .content, #content, div, section'
        );
        var top = null, mark = 0;
        for (var i = 0; i < candidates.length; i++) {
          var el = candidates[i], score = prose(el);
          if (!score) continue;
          if (!top) { top = el; mark = score; continue; }
          // Between a box and one it holds, the smaller is taken unless the
          // larger is clearly better, not merely bigger. The box around an
          // article and its comments scores a little above the article, a
          // dozen short comments being text too, and reading mode would
          // bring the comments in. The two sit within a sixth of each other
          // there; a quarter is the margin, and any box further ahead than
          // that is a better one rather than a wider one.
          if (top.contains(el)) {
            if (score * 1.25 > mark) { top = el; mark = score; }
          } else if (el.contains(top)) {
            if (score > mark * 1.25) { top = el; mark = score; }
          } else if (score > mark) {
            top = el; mark = score;
          }
        }
        return top;
      }

      // Already an article: going back can bring one as it was left.
      if (document.getElementById('office-reader')) return 'read';

      var article = best();
      if (!article) return 'none';

      // The photo an article opens with isn't always in it: the FT keeps its
      // own in a topper beside the <article>. So the first large picture
      // before the text comes too, looked for no more than four boxes out,
      // and never in a menu, a rail or a footer.
      var lead = null;
      for (var up = article.parentElement, depth = 0;
           up && up !== document.body && depth < 4 && !lead;
           up = up.parentElement, depth++) {
        var shown = up.querySelectorAll('figure, picture');
        for (var l = 0; l < shown.length && !lead; l++) {
          var face = shown[l].querySelector('img');
          // Before the text, and not around it.
          if (face && article.compareDocumentPosition(shown[l]) === Node.DOCUMENT_POSITION_PRECEDING &&
              !shown[l].closest('nav, aside, footer, [role="banner"]') &&
              face.getBoundingClientRect().width >= 400) lead = shown[l];
        }
      }

      // A chart's frame is as tall as its own script made it, and that script
      // won't run in the reader: the height is read while the page shows it.
      var framed = article.querySelectorAll('iframe');
      for (var z = 0; z < framed.length; z++) {
        framed[z].setAttribute('data-office-height', Math.round(framed[z].getBoundingClientRect().height));
      }

      // Bloomberg keeps an article's byline, its takeaways and the video it
      // opens with between the headline and the text, outside the part with
      // the most prose. Such parts of its head come along, in the page's
      // order: those drawn on the page, and never one from a menu, a rail or
      // a footer. Class names are matched in part and whatever their case,
      // as sites build them (BasicByline_byline__VTyoS); a subheading is an
      // h2.
      // The size a drawing in the text is given, an icon as often as not,
      // goes with the page's styles: left to itself, an <svg> fills the
      // column. The size it is drawn at is written onto it.
      var drawings = article.querySelectorAll('svg');
      for (var dr = 0; dr < drawings.length; dr++) {
        if (drawings[dr].parentElement.closest('svg')) continue;
        var drawn = drawings[dr].getBoundingClientRect();
        drawings[dr].setAttribute('width', Math.round(drawn.width));
        drawings[dr].setAttribute('height', Math.round(drawn.height));
      }

      var heading = document.querySelector('h1');
      var above = [];
      if (heading) {
        var found = document.querySelectorAll(
          '[class*="byline" i],[class*="takeaways" i],[class*="lede" i],h2'
        );
        for (var a = 0; a < found.length; a++) {
          var part = found[a];
          if (part.contains(article) || article.contains(part) ||
              above.some(function (o) { return o.contains(part); })) continue;
          if (!(heading.compareDocumentPosition(part) & Node.DOCUMENT_POSITION_FOLLOWING)) continue;
          if (!(article.compareDocumentPosition(part) & Node.DOCUMENT_POSITION_PRECEDING)) continue;
          if (part.closest('nav, aside, footer, [role="banner"]') || !part.getClientRects().length) continue;
          above.push(part);
        }
      }

      // Every picture is resolved while the real page is still standing.
      //
      // currentSrc is what the browser actually chose and loaded, after srcset,
      // sizes and <picture> have had their say. Reading it here and writing it
      // back as a plain src is the only way to be sure the reader shows the
      // same image the page did — copying the markup alone gets you a lazy
      // placeholder, or nothing at all.
      var late = ['data-src', 'data-original', 'data-lazy-src', 'data-lazy',
                  'data-full-src', 'data-hi-res-src', 'data-image', 'data-echo'];
      var pictures = Array.prototype.slice.call(article.querySelectorAll('img'));
      if (lead) pictures = pictures.concat(Array.prototype.slice.call(lead.querySelectorAll('img')));
      above.forEach(function (o) {
        pictures = pictures.concat(Array.prototype.slice.call(o.querySelectorAll('img')));
      });
      for (var i = 0; i < pictures.length; i++) {
        var picture = pictures[i];
        picture.setAttribute('loading', 'eager');
        var real = picture.currentSrc || picture.getAttribute('src') || '';
        // A one-pixel placeholder counts as nothing.
        if (!real || real.indexOf('data:image') === 0 || picture.naturalWidth <= 2) {
          for (var k = 0; k < late.length; k++) {
            var kept = picture.getAttribute(late[k]);
            if (kept) { real = kept; break; }
          }
        }
        if (real) picture.setAttribute('src', real);
        var lateSet = picture.getAttribute('data-srcset');
        if (lateSet && !picture.getAttribute('srcset')) {
          picture.setAttribute('srcset', lateSet);
        }
      }

      // What the page's own styles hide, seen while they still apply: the
      // reading pag)SRJS")
    + std::string(R"SRJS(e goes without them (see present), and a label meant
      // only for screen readers, a menu folded shut or the mobile copy of a
      // table would all come into view. Pictures' sources and the like are
      // hidden by WebKit itself, which the reading page keeps.
      // Not a box that holds paragraphs, though: an article's folded-away
      // rest is still the article. The head's parts are looked at the same.
      var inherent = /^(SOURCE|TRACK|PARAM|AREA|TEMPLATE|BR|WBR|SCRIPT|STYLE|NOSCRIPT)$/;
      var all = [];
      [article].concat(above).forEach(function (root) {
        all = all.concat(Array.prototype.slice.call(root.querySelectorAll('*')));
      });
      for (var h = 0; h < all.length; h++) {
        var el = all[h];
        if (inherent.test(el.tagName) || el.closest('details:not([open])')) continue;
        var look = getComputedStyle(el);
        var gone = look.display === 'none' || look.visibility === 'hidden';
        if (!gone && (look.overflow === 'hidden' || look.clip !== 'auto')) {
          var box = el.getBoundingClientRect();
          // The usual way of hiding text from sight but not from a screen
          // reader: a box a pixel square, its overflow cut off.
          gone = box.width <= 1 && box.height <= 1;
        }
        if (gone && !(look.display === 'none' && el.querySelector('p'))) el.setAttribute('data-office-hidden', '');
      }

      var title = (heading && heading.innerText.trim()) || document.title;

      var wrap = document.createElement('div');
      wrap.innerHTML = article.innerHTML;
      for (var o = above.length - 1; o >= 0; o--) {
        var copy = above[o].cloneNode(true);
        copy.classList.add('office-above');
        wrap.insertBefore(copy, wrap.firstChild);
      }

      var hidden = wrap.querySelectorAll('[data-office-hidden]');
      for (var d = 0; d < hidden.length; d++) hidden[d].remove();
      // A style written on an element is the page's styling too: a fixed
      // width, a white font for a dark box that isn't there any more.
      var styled = wrap.querySelectorAll('[style]');
      for (var y = 0; y < styled.length; y++) styled[y].removeAttribute('style');
      // The photo comes without the topper's own classes and styles, which
      // the page's stylesheet would still lay out as a topper: off to one
      // side, cropped.
      if (lead) {
        var opening = lead.cloneNode(true);
        var parts = [opening].concat(Array.prototype.slice.call(opening.querySelectorAll('*')));
        for (var x = 0; x < parts.length; x++) {
          parts[x].removeAttribute('class');
          parts[x].removeAttribute('style');
        }
        var after = wrap.firstChild;
        while (after && after.classList && after.classList.contains('office-above')) after = after.nextSibling;
        wrap.insertBefore(opening, after);
      }

      // A picture in a button, a click to see it larger, is the picture:
      // Bloomberg puts every photo in one. The button goes and what it holds
      // stays.
      var pressed = wrap.querySelectorAll('button');
      for (var b = 0; b < pressed.length; b++) {
        if (!pressed[b].querySelector('img, picture, video')) continue;
        while (pressed[b].firstChild) pressed[b].parentNode.insertBefore(pressed[b].firstChild, pressed[b]);
        pressed[b].remove();
      }

      // What was arranged around the words rather than being part of them.
      // Not header: an article's opening image lives there as often as not.
      // A video.js player's controls, title bar and read-outs go too; the
      // video stays.
      var clutter = wrap.querySelectorAll(
        'script,style,noscript,form,nav,aside,footer,button,input,select,textarea,' +
        '[role="complementary"],[role="navigation"],[role="banner"],[aria-hidden="true"],' +
        '.video-js > [class*="vjs-"]:not(video)'
      );
      for (var c = 0; c < clutter.length; c++) clutter[c].remove();

      // So does a box inviting you to a newsletter, which Bloomberg sets in
      // the middle of the text. Only a short one: a newsletter's own page
      // may keep its whole text in a box named the same.
      var invites = wrap.querySelectorAll('[class*="newsletter" i]');
      for (var n = 0; n < invites.length; n++) {
        if (invites[n].querySelectorAll('p').length < 3) invites[n].remove();
      }

      // Embedded video is part of the article, and so is a chart or a map
      // from one of the chart makers a newsroom puts in it, at the height it
      // had. Any other frame is not: an advertisement, a widget.
      var players = /youtube|youtu\.be|vimeo|dailymotion|loom\.com|streamable|wistia|ted\.com/i;
      var charts = /flourish|flo\.uri\.sh|datawrapper|dwcdn\.net|infogram|tableau|ig\.ft\.com|google\.com\/maps/i;
      var frames = wrap.querySelectorAll('iframe');
      for (var f = 0; f < frames.length; f++) {
        var where = frames[f].getAttribute('src') || frames[f].getAttribute('data-src') || '';
        if (players.test(where)) {
          frames[f].setAttribute('src', where);
          frames[f].removeAttribute('height');
          frames[f].removeAttribute('width');
        } else if (where && charts.test(where)) {
          var tall = +frames[f].getAttribute('data-office-height');
          frames[f].setAttribute('src', where);
          frames[f].setAttribute('style', 'height:' + (tall > 60 ? tall : 420) + 'px');
          frames[f].className = 'office-chart';
        } else {
          frames[f].remove();
        }
      }

      // A video's poster, which its player also shows as a picture beside it:
      // once is enough.
      var videos = wrap.querySelectorAll('video'), posters = [];
      for (var v = 0; v < videos.length; v++) {
        if (videos[v].poster) posters.push(videos[v].poster);
      }
      var stills = wrap.querySelectorAll('img');
      for (var t = 0; t < stills.length; t++) {
        if (posters.indexOf(stills[t].src) >= 0 && !stills[t].closest('video')) stills[t].remove();
      }

      // A video its player fed from the page itself, through a blob: address,
      // has nothing to play once that player is gone. It plays from the plain
      // stream it names beside that, which WebKit plays on its own, with
      // controls and never by itself, and fetches nothing of until play is
      // pressed; with none, it is its poster; with no poster, it goes.
      for (var q = 0; q < videos.length; q++) {
        var video = videos[q], fed = /^blob:/.test(video.getAttribute('src') || ''), plain = '';
        var named = video.querySelectorAll('source');
        for (var m = 0; m < named.length; m++) {
          if (/^blob:/.test(named[m].getAttribute('src') || '')) fed = true;
          else if (!plain && /^https?:/.test(named[m].src)) plain = named[m].src;
        }
        if (!fed) continue;
        if (plain) {
          for (var r = 0; r < named.length; r++) named[r].remove();
          video.setAttribute('preload', 'metadata');
          video.setAttribute('src', plain);
          video.setAttribute('controls', '');
          video.setAttribute('playsinline', '');
          video.removeAttribute('autoplay');
          // Out of the player's box, which the page's stylesheet still sizes
          // for the player.
          var player = video.parentNode.closest('.video-js');
          if (player) player.parentNode.replaceChild(video, player);
        } else if (video.poster) {
          var still = document.createElement('img');
          still.setAttribute('src', video.poster);
          video.parentNode.replaceChild(still, video);
        } else {
          video.remove();
        }
      }

      // A picture with nothing behind it is a broken icon, which is worse than
      // no picture at all.
      var kept = wrap.querySelectorAll('img');
      for (var g = 0; g < kept.length; g++) {
        var src = kept[g].getAttribute('src') || '';
        if (!src || src.indexOf('data:image') === 0) kept[g].remove();
      }

      // A box whose content went (the figure a frame sat in, the one a
      // picture with nothing behind it left) goes too, rather than stay as
      // an empty band.
      var boxes = wrap.querySelectorAll('figure, picture, div, section, p');
      for (var e = boxes.length - 1; e >= 0; e--) {
        if (!boxes[e].textContent.trim() &&
            !boxes[e].querySelector('img, video, audio, iframe, svg, canvas, table')) boxes[e].remove();
      }

      // The article's own heading goes when it only says the title again,
      // which the reader puts on top.
      var own = wrap.querySelector('h1');
      if (own && own.textContent.replace(/\s+/g, ' ').trim().toLowerCase() ===
          title.replace(/\s+/g, ' ').toLowerCase()) own.remove();

      present(wrap, title, location.host.replace(/^www\./, ''), sheet);
      return 'read';)SRJS");
    return s;
}

inline const char* kCurtainSheets = R"SCJS(    if (!window.__officeSheet) window.__officeSheet = function (id, css) {
      var all = window.__officeSheets || (window.__officeSheets = {});
      try {
        var made = all[id] || (all[id] = new CSSStyleSheet());
        made.replaceSync(css);
        var adopted = document.adoptedStyleSheets;
        if (adopted.indexOf(made) < 0) document.adoptedStyleSheets = adopted.concat([made]);
        return;
      } catch (e) {}
      var s = document.getElementById(id);
      if (!s) {
        s = document.createElement('style');
        s.id = id;
        (document.head || document.documentElement).appendChild(s);
      }
      s.textContent = css;
    };)SCJS";

inline const char* kCurtainMarks = R"SCMK(    if (!window.__officePrint) (function () {
      // Its kind, the picture it carries, and what it says, from the
      // document rather than the screen, so a hidden thing reads the same.
      window.__officePrint = function (el) {
        var media = /^(IMG|VIDEO|IFRAME)$/.test(el.tagName) ? el : el.querySelector('img,video,iframe');
        var src = media ? (media.getAttribute('src') || '').split('?')[0].slice(0, 200) : '';
        var text = (el.textContent || '').replace(/\s+/g, ' ').trim().slice(0, 160);
        return el.tagName.toLowerCase() + '\n' + src + '\n' + text;
      };
      var parts = function (print) {
        var at = print.indexOf('\n'), next = print.indexOf('\n', at + 1);
        return { tag: print.slice(0, at), src: print.slice(at + 1, next), text: print.slice(next + 1) };
      };
      var words = function (text) {
        var set = {};
        text.toLowerCase().split(' ').forEach(function (w) { if (w) set[w] = true; });
        return Object.keys(set);
      };
      // The same thing at the same place: of the same kind, and three
      // quarters of its words in common (a price or a date may move), or,
      // with no words at all, the same picture.
      var alike = function (el, print) {
        var was = parts(print), now = parts(window.__officePrint(el));
        if (was.tag !== now.tag) return false;
        if (!was.text || !now.text) return !was.text && !now.text && was.src === now.src;
        var a = words(was.text), b = words(now.text), shared = 0;
        a.forEach(function (w) { if (b.indexOf(w) >= 0) shared++; });
        return shared / (a.length + b.length - shared) >= 0.75;
      };
      var guards = [], seen = null;
      var mark = function (el, key, on) {
        var list = (el.getAttribute('data-office-veiled') || '').split(' ').filter(function (k) { return k && k !== key; });
        if (on) list.push(key);
        if (list.length) el.setAttribute('data-office-veiled', list.join(' '));
        else el.removeAttribute('data-office-veiled');
      };
      var pass = function () {
        guards.forEach(function (g) {
          var found = [];
          try {
            found = Array.prototype.filter.call(document.querySelectorAll(g.s), function (el) { return alike(el, g.p); });
          } catch (e) {}
          // Not at its place: word for word, and the only one, among its kind.
          var said = parts(g.p).text;
          if (!found.length && g.f && said.length >= 4) {
            try {
              var kin = document.querySelectorAll(g.f);
              for (var i = 0; i < kin.length && i < 1000; i++) {
                if (window.__officePrint(kin[i]) === g.p) found.push(kin[i]);
              }
            } catch (e) {}
          }
          if (found.length !== 1) found = [];
          document.querySelectorAll('[data-office-veiled~="' + g.k + '"]').forEach(function (el) {
            if (found.indexOf(el) < 0) mark(el, g.k, false);
          });
          found.forEach(function (el) { mark(el, g.k, true); });
        });
      };
      // The things to check, read from the comments in the site's sheet.
      window.__officeGuard = function (css) {
        guards = [];
        var re = /\/\*office-guard (.*?)\*\//g, m;
        while ((m = re.exec(css))) {
          try { guards.push(JSON.parse(m[1])); } catch (e) {}
        }
        if (guards.length && !seen) {
          seen = new MutationObserver(function () { if (guards.length) pass(); });
          seen.observe(document, { childList: true, subtree: true, characterData: true,
                                   attributes: true, attributeFilter: ['src', 'class', 'id'] });
        }
        pass();
      };
    })();)SCMK";

inline const char* kCurtainPattern = R"SCPT(    function steady(c) {
      return /^[a-zA-Z][\w-]{2,29}$/.test(c) && !/\d{3,}/.test(c) &&
             !/^(css|sc|jsx|emotion|svelte|styles?)-/.test(c);
    }
    function pattern(el) {
      var classes = (typeof el.className === 'string' ? el.className.trim().split(/\s+/) : [])
        .filter(steady).slice(0, 6);
      return classes.length ? el.tagName.toLowerCase() + '.' + classes.map(CSS.escape).join('.') : '';
    })SCPT";

inline const char* kCurtainPicker = R"SCPK(
(function(){
  if (window.__searchPickerActive && window.__searchPickerStop) { window.__searchPickerStop(); return 'stopped'; }
  var pending = [];
  var armToken = null;
  var box = null, tip = null, cur = null;

  function ensureOverlay() {
    if (box) return;
    box = document.createElement('div');
    box.id = 'office-picker-box';
    box.style.cssText = 'position:fixed;z-index:2147483646;pointer-events:none;border:2px solid rgba(23,23,23,.9);background:rgba(23,23,23,.08);border-radius:4px;display:none;transition:all .06s ease-out;';
    tip = document.createElement('div');
    tip.style.cssText = 'position:absolute;top:-22px;left:0;font:500 11px "Segoe UI",system-ui,sans-serif;color:#fff;background:#171717;padding:2px 7px;border-radius:4px;white-space:nowrap;';
    box.appendChild(tip);
    (document.documentElement || document.body).appendChild(box);
  }
  function isSafeSelector(sel) {
    if (!sel || sel.length > 256) return false;
    var low = sel.toLowerCase();
    if (low === 'body' || low === 'html' || low === '*' || low === ':root') return false;
    if (/[{};<\\\x00-\x1f]/.test(sel)) return false;
    if (sel.indexOf('/*') >= 0 || sel.indexOf('*/') >= 0) return false;
    if (/@import|expression\(|url\(|javascript:/i.test(sel)) return false;
    return true;
  }
  function selectorOf(el) {
    if (!el || el === document.body || el === document.documentElement) return '';
    if (el.id && /^[a-zA-Z][\w-]{1,48}$/.test(el.id)) return '#' + CSS.escape(el.id);
    var parts = [], node = el;
    for (var d = 0; d < 5 && node && node !== document.body; d++, node = node.parentElement) {
      var seg = node.tagName.toLowerCase();
      var cls = (typeof node.className === 'string' ? node.className.trim().split(/\s+/) : [])
        .filter(function(c){ return /^[a-zA-Z][\w-]{2,29}$/.test(c) && !/\d{3,}/.test(c); }).slice(0,2);
      if (cls.length) seg += '.' + cls.map(CSS.escape).join('.');
      else if (node.parentElement) {
        var sibs = Array.prototype.filter.call(node.parentElement.children, function(s){ return s.tagName === node.tagName; });
        if (sibs.length > 1) seg += ':nth-of-type(' + (sibs.indexOf(node)+1) + ')';
      }
      parts.unshift(seg);
      try { if (document.querySelectorAll(parts.join(' > ')).length === 1) break; } catch(e){}
    }
    var res = parts.join(' > ');
    return isSafeSelector(res) ? res : '';
  }
  function onMove(e) {
    if (!window.__searchPickerActive) return;
    var el = document.elementFromPoint(e.clientX, e.clientY);
    if (!el || el === box || (box && box.contains(el)) || el === document.body || el === document.documentElement) {
      if (box) box.style.display = 'none';
      cur = null;
      return;
    }
    cur = el;
    ensureOverlay();
    var r = el.getBoundingClientRect();
    box.style.display = 'block';
    box.style.left = r.left + 'px'; box.style.top = r.top + 'px';
    box.style.width = r.width + 'px'; box.style.height = r.height + 'px';
    tip.textContent = selectorOf(el) + ' (click to hide, Esc to cancel)';
  }
  function cleanup(cancelled) {
    var wasActive = !!window.__searchPickerActive;
    window.__searchPickerActive = false;
    document.removeEventListener('mousemove', onMove, true);
    document.removeEventListener('click', onClick, true);
    document.removeEventListener('keydown', onKey, true);
    if (box && box.parentNode) box.parentNode.removeChild(box);
    box = null; tip = null; cur = null;
    if (wasActive && cancelled) pending.push({ cancelled: true });
  }
  function onClick(e) {
    if (!window.__searchPickerActive) return;
    e.preventDefault(); e.stopPropagation(); e.stopImmediatePropagation();
    if (cur) {
      var sel = selectorOf(cur);
      if (sel) {
        cur.style.setProperty('display', 'none', 'important');
        pending.push({
          selector: sel,
          label: (cur.getAttribute('aria-label') || cur.tagName.toLowerCase()),
          cancelled: false
        });
      }
    }
    cleanup(false);
  }
  function onKey(e) {
    if (window.__searchPickerActive && e.key === 'Escape') {
      e.preventDefault(); e.stopPropagation();
      cleanup(true);
    }
  }
  function start(token) {
    if (typeof token === 'string' && token.length > 0 && !armToken) armToken = token;
    pending.length = 0;
    window.__searchPickerActive = true;
    ensureOverlay();
    document.addEventListener('mousemove', onMove, true);
    document.addEventListener('click', onClick, true);
    document.addEventListener('keydown', onKey, true);
    return 'armed';
  }
  // Host-verified polling API (eliminates spoofable title side channel — BUG-02).
  window.__searchPickerArm = function(token) {
    if (typeof token !== 'string' || !token.length) return false;
    if (window.__searchPickerActive) cleanup(false);
    armToken = token;
    pending.length = 0;
    window.__searchPickerActive = true;
    ensureOverlay();
    document.addEventListener('mousemove', onMove, true);
    document.addEventListener('click', onClick, true);
    document.addEventListener('keydown', onKey, true);
    return true;
  };
  window.__searchPollHidden = function(token) {
    if (armToken && token !== armToken) return null;
    if (!pending.length) return { active: !!window.__searchPickerActive };
    var item = pending.shift();
    item.active = !!window.__searchPickerActive;
    return item;
  };
  window.__searchPickerStop = function() { cleanup(true); };
  return start(null);
})();
)SCPK";

inline const char* kPiPToggleScript = R"SPIP(
(async()=>{
  try {
    if (document.pictureInPictureElement) { await document.exitPictureInPicture(); return 'exit'; }
    var vids = Array.prototype.slice.call(document.querySelectorAll('video')).filter(function(v){ return v.readyState > 0 && v.getBoundingClientRect().width > 80; });
    vids.sort(function(a,b){ var ar=a.getBoundingClientRect(), br=b.getBoundingClientRect(); return br.width*br.height - ar.width*ar.height; });
    if (!vids.length) return 'none';
    if (!document.pictureInPictureEnabled) return 'unsupported';
    await vids[0].requestPictureInPicture();
    return 'entered';
  } catch(e) { return 'error:' + e.message; }
})()
)SPIP";

inline const char* kDuskStyleScript = R"SDUSK(
(function(on){
  var id = 'office-dusk';
  var el = document.getElementById(id);
  if (!on) { if (el) el.remove(); return; }
  if (!el) {
    el = document.createElement('style'); el.id = id;
    el.textContent = 'html{filter:invert(0.92) hue-rotate(180deg) !important;background:#1c1c1c !important;}img,video,picture,canvas,iframe,[style*="background-image"]{filter:invert(1) hue-rotate(180deg) !important;}';
    (document.head || document.documentElement).appendChild(el);
  }
})
)SDUSK";

// Helper builders for nonce-armed element picker (eliminates BUG-02 document.title spoofing).
// Caller supplies a per-session random nonce and only accepts results while tab->pickerActive is true.
inline std::string makePickerStartScript(std::string_view escapedJsonToken) {
    std::string js = "if (window.__searchPickerActive && window.__searchPickerStop) { window.__searchPickerStop(); 'stopped'; } else {\n";
    js += kCurtainPicker;
    js += "\nwindow.__searchPickerArm && window.__searchPickerArm(";
    js.append(escapedJsonToken);
    js += "); 'armed';\n}";
    return js;
}

inline std::string makePickerPollScript(std::string_view escapedJsonToken) {
    std::string js = "window.__searchPollHidden ? window.__searchPollHidden(";
    js.append(escapedJsonToken);
    js += ") : null;";
    return js;
}

} // namespace search_js
