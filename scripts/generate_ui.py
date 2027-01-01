# SPDX-License-Identifier: MIT
# Copyright (c) 2026 echoextension
"""
Generates external production ui/main.html and ui/flyout.html directly from
docs/prototype/turbox-ui-baseline.html so visual tokens, fonts, SVGs, skins, and
layouts remain 100% pixel-identical while driven exclusively by live C++ WebView2 telemetry.

MAINTENANCE NOTE (Single-Source Boundary):
  - Auto-synced from turbox-ui-baseline.html: <head> CSS, inline SVGs, <section class="window">
    / <aside class="tray-flyout"> HTML structure, and the I18N dictionary.
  - Maintained directly in this script: production WebView2 runtime JavaScript (`main_script` /
    `flyout_script`) for ui/main.html and ui/flyout.html.
  - Rule of thumb: pure visual/CSS/copy edits only need turbox-ui-baseline.html + re-running this
    script; any NEW click handler, DOM state sync, or interactive control must ALSO be mirrored in
    this file before regenerating ui/.
"""
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC  = ROOT / "docs" / "prototype" / "turbox-ui-baseline.html"
OUT_MAIN   = ROOT / "ui" / "main.html"
OUT_FLYOUT = ROOT / "ui" / "flyout.html"

html = SRC.read_text(encoding="utf-8")

m_head = re.search(r"<head>.*?</head>", html, re.S)
m_svgs = re.search(r"<body>\s*(<svg xmlns=.*?</svg>\s*<svg class=\"sr-only\".*?</svg>)", html, re.S)
m_win  = re.search(r"(<section class=\"window\" id=\"main-window\".*?</section>)\s*<!-- Windows 11 Taskbar -->", html, re.S)
m_fly  = re.search(r"(<aside class=\"tray-flyout\" id=\"tray-flyout\".*?</aside>)", html, re.S)
m_i18n = re.search(r"(  const I18N = \{.*?\n  \};)", html, re.S)

assert m_head and m_svgs and m_win and m_fly and m_i18n, "Failed to locate required blocks in turbox-ui-baseline.html"

head_html = m_head.group(0)
svgs_html = m_svgs.group(1)
win_html  = m_win.group(1)
fly_html  = m_fly.group(1)
i18n_js   = m_i18n.group(1)

win_html = win_html.replace('title="点击切换插电或电池供电"', 'aria-label="当前供电状态"')
fly_html = fly_html.replace('title="点击切换供电状态"', 'aria-label="当前供电状态"')

# ─────────────────────────── 1. ui/main.html ───────────────────────────
main_override_css = """
  /* Production Native Win32 Host Overrides */
  html, body {
    background: var(--win-mica);
    overflow: hidden;
  }
  .window {
    position: fixed !important;
    inset: 0 !important;
    left: 0 !important;
    top: 0 !important;
    transform: none !important;
    width: 100vw !important;
    height: 100vh !important;
    max-width: none !important;
    max-height: none !important;
    border-radius: 0 !important;
    border: 0 !important;
    box-shadow: none !important;
    transition: background-color 200ms ease !important;
  }
  .titlebar {
    cursor: default;
  }
  .nav-supply-btn {
    cursor: default !important;
    pointer-events: none !important;
  }
  .nav-supply-btn:hover {
    background: transparent !important;
  }
"""

main_head = head_html.replace("</style>", main_override_css + "\n</style>")

main_script = r"""<script>
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const root = document.documentElement;

  const post = (payload) => {
    try {
      if (window.chrome && window.chrome.webview) {
        window.chrome.webview.postMessage(payload);
      }
    } catch (_) {}
  };

  const TEMP_GRADIENT_PALETTE = {
    light: { eco: ['#0f7b55', '#34d399'], balance: ['#0067c0', '#38bdf8'], perf: ['#c4314b', '#fb7185'] },
    dark:  { eco: ['#3dd69c', '#10b981'], balance: ['#58c4ff', '#38bdf8'], perf: ['#fb7185', '#f43f5e'] }
  };

__I18N_DICT__

  const LANG_KEY = 'echoturbox.lang';
  let curLang = 'zh-CN';
  const t = (key, vars) => {
    const dict = I18N[curLang] || I18N['zh-CN'];
    let s = (dict[key] !== undefined) ? dict[key] : ((I18N['zh-CN'][key] !== undefined) ? I18N['zh-CN'][key] : key);
    if (vars) {
      for (const [k, v] of Object.entries(vars)) s = s.replace(`{${k}}`, String(v));
    }
    return s;
  };
  const modeLabel = (m) => t(`mode.${m || 'balance'}`);

  const MODE_ICONS = { eco: '#i-ft-eco', balance: '#i-ft-balance', perf: '#i-ft-perf', paused: '#i-ft-paused' };
  const VALID_SKINS = { winter: 1, sunrise: 1, olive: 1, danxia: 1 };

  const ui = {
    page: 'overview',
    metric: 'temp',
    lastData: null,
    draggingBright: false,
    draggingVol: false,
    draggingWarm: false,
    draggingTint: false,
    recordingHotkey: false,
    resetTimer: null,
    trendHoverState: null,
    f1BatMaskSeq: 0,
    badgeIdx: 0,
    badgeSwapTimer: null
  };

  function renderF1BatterySvg(pct, isAc, isFull, isLow, isProtected) {
    const safePct = Math.max(0, Math.min(100, Number.isFinite(pct) ? pct : 88));
    const fillColor  = isLow ? 'var(--f-bat-low)' : (isAc ? 'var(--f-bat-chg)' : (isFull ? 'var(--f-bat-full)' : 'var(--f-bat-dc)'));
    const frameColor = isLow ? 'var(--f-bat-low)' : 'var(--f-bat-frame)';
    const fillW = Math.max(2.4, Math.min(19.6, (safePct / 100) * 19.6)).toFixed(2);
    if (isAc && isProtected) {
      const mid = `f1bcut-${++ui.f1BatMaskSeq}`;
      const heartPath = 'M13.0 9.6 C13.0 9.6 8.3 6.6 8.3 3.6 C8.3 2.0 9.5 1.0 10.9 1.0 C11.9 1.0 12.6 1.6 13.0 2.7 C13.4 1.6 14.1 1.0 15.1 1.0 C16.5 1.0 17.7 2.0 17.7 3.6 C17.7 6.6 13.0 9.6 13.0 9.6 Z';
      return `<svg width="30" height="18" viewBox="0 0 30 18" fill="none" style="transform:translateY(-1.5px)" aria-hidden="true">
        <defs>
          <mask id="${mid}" maskUnits="userSpaceOnUse" x="0" y="0" width="30" height="18">
            <rect x="0" y="0" width="30" height="18" fill="#ffffff"/>
            <path d="${heartPath}" fill="#000000" stroke="#000000" stroke-width="2.1" stroke-linejoin="round"/>
          </mask>
        </defs>
        <g mask="url(#${mid})">
          <rect x="1.2" y="4.6" width="23.6" height="11.2" rx="2.7" stroke="${frameColor}" stroke-width="1.25"/>
          <rect x="3.2" y="6.5" width="${fillW}" height="7.4" rx="1.4" fill="${fillColor}"/>
        </g>
        <rect x="26.1" y="7.8" width="1.9" height="4.8" rx="0.95" fill="${frameColor}" opacity="0.82"/>
        <path d="${heartPath}" fill="var(--f-bat-bolt)"/>
      </svg>`;
    }
    if (isAc) {
      const mid = `f1bcut-${++ui.f1BatMaskSeq}`;
      const boltPath = 'M13.9 0.6 L9.9 6.8 H12.9 L12.0 11.8 L16.2 5.4 H13.2 Z';
      return `<svg width="30" height="18" viewBox="0 0 30 18" fill="none" style="transform:translateY(-1.5px)" aria-hidden="true">
        <defs>
          <mask id="${mid}" maskUnits="userSpaceOnUse" x="0" y="0" width="30" height="18">
            <rect x="0" y="0" width="30" height="18" fill="#ffffff"/>
            <path d="${boltPath}" fill="#000000" stroke="#000000" stroke-width="2.2" stroke-linejoin="round"/>
          </mask>
        </defs>
        <g mask="url(#${mid})">
          <rect x="1.2" y="4.6" width="23.6" height="11.2" rx="2.7" stroke="${frameColor}" stroke-width="1.25"/>
          <rect x="3.2" y="6.5" width="${fillW}" height="7.4" rx="1.4" fill="${fillColor}"/>
        </g>
        <rect x="26.1" y="7.8" width="1.9" height="4.8" rx="0.95" fill="${frameColor}" opacity="0.82"/>
        <path d="${boltPath}" fill="var(--f-bat-bolt)"/>
      </svg>`;
    }
    return `<svg width="30" height="18" viewBox="0 0 30 18" fill="none" style="transform:translateY(-1.5px)" aria-hidden="true">
      <rect x="1.2" y="4.6" width="23.6" height="11.2" rx="2.7" stroke="${frameColor}" stroke-width="1.25"/>
      <rect x="3.2" y="6.5" width="${fillW}" height="7.4" rx="1.4" fill="${fillColor}"/>
      <rect x="26.1" y="7.8" width="1.9" height="4.8" rx="0.95" fill="${frameColor}" opacity="0.82"/>
    </svg>`;
  }

  function buildCubicSpline(values, minVal, maxVal, w = 406, yTop = 20, yBottom = 118, closeY = 126) {
    const padR = 5;
    const plotW = Math.max(60, w - padR);
    if (!values || values.length < 2) {
      const y = (yTop + yBottom) * 0.5;
      const lineD = `M 0.00 ${y.toFixed(2)} C ${(plotW * 0.33).toFixed(2)} ${y.toFixed(2)}, ${(plotW * 0.66).toFixed(2)} ${y.toFixed(2)}, ${plotW.toFixed(2)} ${y.toFixed(2)}`;
      return { lineD, areaD: `${lineD} L ${plotW.toFixed(2)} ${closeY} L 0 ${closeY} Z`, endX: plotW, endY: y, pts: [], plotW };
    }
    const n = values.length;
    const usableH = yBottom - yTop;
    const span = Math.max(0.5, maxVal - minVal);
    const pts = values.map((v, idx) => {
      const x = (idx / (n - 1)) * plotW;
      const norm = Math.min(1, Math.max(0, (v - minVal) / span));
      return {
        x,
        y: yBottom - norm * usableH,
        v: Number(v),
        secAgo: Math.round(((n - 1 - idx) / (n - 1)) * 60)
      };
    });
    let lineD = `M ${pts[0].x.toFixed(2)} ${pts[0].y.toFixed(2)}`;
    for (let i = 0; i < n - 1; i++) {
      const p0 = pts[Math.max(0, i - 1)];
      const p1 = pts[i];
      const p2 = pts[i + 1];
      const p3 = pts[Math.min(n - 1, i + 2)];
      const cp1x = p1.x + (p2.x - p0.x) / 6;
      const cp2x = p2.x - (p3.x - p1.x) / 6;
      const segMinY = Math.min(p1.y, p2.y) - 2.2;
      const segMaxY = Math.max(p1.y, p2.y) + 2.2;
      const cp1y = Math.min(segMaxY, Math.max(segMinY, p1.y + (p2.y - p0.y) / 6));
      const cp2y = Math.min(segMaxY, Math.max(segMinY, p2.y - (p3.y - p1.y) / 6));
      lineD += ` C ${cp1x.toFixed(2)} ${cp1y.toFixed(2)}, ${cp2x.toFixed(2)} ${cp2y.toFixed(2)}, ${p2.x.toFixed(2)} ${p2.y.toFixed(2)}`;
    }
    const last = pts[n - 1];
    return { lineD, areaD: `${lineD} L ${last.x.toFixed(2)} ${closeY} L 0 ${closeY} Z`, endX: last.x, endY: last.y, pts, plotW };
  }

  function computeNiceAxis(rawMin, rawMax, metric) {
    const span = Math.max(0, rawMax - rawMin);
    if (metric === 'temp') {
      const pad = Math.min(2.5, Math.max(1.2, span * 0.06));
      let lo = Math.floor((rawMin - pad) / 5) * 5;
      let hi = Math.ceil((rawMax + pad) / 5) * 5;
      if (rawMin >= 30) lo = Math.max(30, lo);
      if (rawMax <= 100) hi = Math.min(100, hi);
      if (hi - lo < 10) {
        const mid5 = Math.round(((rawMin + rawMax) * 0.5) / 5) * 5;
        lo = Math.max(rawMin >= 30 ? 30 : lo - 5, mid5 - 5);
        hi = lo + 10;
      }
      if (((hi - lo) % 10) !== 0) {
        const roomTop = hi - rawMax;
        const roomBot = rawMin - lo;
        if (roomTop <= roomBot && (hi + 5 <= 100 || rawMax > 95)) hi += 5;
        else if (lo - 5 >= 30 || rawMin < 35) lo -= 5;
        else hi += 5;
      }
      return { min: lo, mid: (lo + hi) * 0.5, max: hi };
    }
    if (metric === 'fan') {
      if (rawMax <= 0) return { min: 0, mid: 1000, max: 2000 };
      const unit = 500;
      let lo = Math.max(0, Math.floor((rawMin - 200) / unit) * unit);
      let hi = Math.ceil((rawMax + 200) / unit) * unit;
      if (hi - lo < 1000) hi = lo + 1000;
      if (((hi - lo) % 1000) !== 0) {
        if (lo >= 500 && (rawMin - lo) < (hi - rawMax)) lo -= 500;
        else hi += 500;
      }
      return { min: lo, mid: (lo + hi) * 0.5, max: hi };
    }
    const pad = Math.min(2.0, Math.max(0.6, span * 0.08));
    const unit = (span <= 10) ? 2 : 5;
    let lo = Math.max(0, Math.floor((rawMin - pad) / unit) * unit);
    let hi = Math.ceil((rawMax + pad) / unit) * unit;
    if (hi - lo < unit * 2) hi = lo + unit * 2;
    if (((hi - lo) % (unit * 2)) !== 0) {
      const roomTop = hi - rawMax;
      const roomBot = rawMin - lo;
      if (roomBot < roomTop && lo - unit >= 0) lo -= unit;
      else hi += unit;
    }
    return { min: lo, mid: (lo + hi) * 0.5, max: hi };
  }

  function renderTrend(d) {
    if (!d) return;
    const theme = d.theme || 'light';
    const mode = d.activeMode || 'balance';
    const gradEl = $('grad-temp');
    const stops = document.querySelectorAll('#grad-temp stop');
    if (stops.length >= 4) {
      if (root.dataset.style === 'mica') {
        const probe = document.createElement('span');
        probe.style.color = 'var(--mode-dot)';
        probe.style.position = 'absolute';
        probe.style.visibility = 'hidden';
        document.body.appendChild(probe);
        const resolved = getComputedStyle(probe).color || '#3d5b7a';
        probe.remove();
        const ops = (theme === 'dark') ? ['0.24', '0.10', '0.025', '0'] : ['0.20', '0.08', '0.020', '0'];
        stops.forEach((st, idx) => {
          st.setAttribute('stop-color', resolved);
          if (ops[idx] !== undefined) st.setAttribute('stop-opacity', ops[idx]);
        });
      } else {
        const pair = (TEMP_GRADIENT_PALETTE[theme] || TEMP_GRADIENT_PALETTE.light)[mode] || TEMP_GRADIENT_PALETTE.light.balance;
        const ops = ['0.22', '0.08', '0.018', '0'];
        stops[0].setAttribute('stop-color', pair[0]);
        stops[1].setAttribute('stop-color', pair[1]);
        stops[2].setAttribute('stop-color', pair[1]);
        stops[3].setAttribute('stop-color', pair[1]);
        stops.forEach((st, idx) => st.setAttribute('stop-opacity', ops[idx]));
      }
    }

    const stageEl = $('trend-stage');
    const svgEl   = $('trend-svg');
    const xaxisEl = $('trend-xaxis');
    const measuredW = stageEl ? Math.round(stageEl.getBoundingClientRect().width) : 0;
    const svgW = (measuredW >= 180) ? measuredW : 406;
    const topY = 20, midY = 69, botY = 118, baseY = 126;

    if (svgEl) svgEl.setAttribute('viewBox', `0 0 ${svgW} 140`);
    const splineGrad = $('art14-spline-grad');
    if (splineGrad) splineGrad.setAttribute('x2', String(svgW));
    if (gradEl) {
      gradEl.setAttribute('y1', String(topY));
      gradEl.setAttribute('y2', String(baseY));
    }

    const fanTab = $('tab-metric-fan');
    if (fanTab) fanTab.hidden = !d.hwWmiAuthorized;
    if (!d.hwWmiAuthorized && ui.metric === 'fan') ui.metric = 'temp';

    const metric = ui.metric;
    const series = (metric === 'temp') ? (d.tempHistory || [])
                 : (metric === 'fan')  ? (d.fanHistory  || [])
                                       : (d.powerHistory || []);
    const plotW = Math.max(60, svgW - 5);
    const fracX = (f) => (f * plotW).toFixed(1);

    const hgrid = $('trend-hgrid');
    if (hgrid) {
      hgrid.innerHTML = [
        `<line x1="0" y1="${topY}" x2="${plotW.toFixed(1)}" y2="${topY}" stroke="var(--ref-dash)" stroke-width="1" stroke-dasharray="3 5"/>`,
        `<line x1="0" y1="${midY}" x2="${plotW.toFixed(1)}" y2="${midY}" stroke="var(--ref-dash)" stroke-width="1" stroke-dasharray="3 5" opacity="0.65"/>`,
        `<line x1="0" y1="${botY}" x2="${plotW.toFixed(1)}" y2="${botY}" stroke="var(--ref-dash)" stroke-width="1" stroke-dasharray="3 5"/>`
      ].join('');
    }
    const vgrid = $('trend-vgrid');
    if (vgrid) {
      vgrid.innerHTML = [0.25, 0.50, 0.75].map((f) =>
        `<line x1="${fracX(f)}" y1="${topY - 4}" x2="${fracX(f)}" y2="${baseY}" stroke="var(--chart-vgrid)" stroke-width="1" stroke-dasharray="2 4"/>`
      ).join('');
    }
    const baseG = $('trend-baseline');
    if (baseG) {
      const ticks = [0, 0.25, 0.50, 0.75, 1].map((f) =>
        `<line x1="${fracX(f)}" y1="${baseY}" x2="${fracX(f)}" y2="${baseY + 4.5}" stroke="var(--chart-tick)" stroke-width="1"/>`
      ).join('');
      baseG.innerHTML = `<line x1="0" y1="${baseY}" x2="${plotW.toFixed(1)}" y2="${baseY}" stroke="var(--chart-base)" stroke-width="1"/>${ticks}`;
    }
    if (xaxisEl) {
      xaxisEl.innerHTML = [
        `<span class="x-tick-lbl is-start">-60s</span>`,
        `<span class="x-tick-lbl" style="left:${(0.25 * plotW / svgW * 100).toFixed(2)}%">-45s</span>`,
        `<span class="x-tick-lbl" style="left:${(0.50 * plotW / svgW * 100).toFixed(2)}%">-30s</span>`,
        `<span class="x-tick-lbl" style="left:${(0.75 * plotW / svgW * 100).toFixed(2)}%">-15s</span>`,
        `<span class="x-tick-lbl is-end is-now">${t('ov.now')}</span>`
      ].join('');
    }

    if (series.length >= 2) {
      const rawMin = Math.min(...series);
      const rawMax = Math.max(...series);
      const axis = computeNiceAxis(rawMin, rawMax, metric);
      const sp = buildCubicSpline(series, axis.min, axis.max, svgW, topY, botY, baseY);
      const strokeVar = 'var(--mode-dot)';
      $('spline-line').setAttribute('d', sp.lineD);
      $('spline-line').setAttribute('stroke', 'url(#art14-spline-grad)');
      $('spline-area').setAttribute('d', sp.areaD);
      $('spline-area').setAttribute('fill', 'url(#grad-temp)');
      $('spline-halo').setAttribute('cx', sp.endX.toFixed(2));
      $('spline-halo').setAttribute('cy', sp.endY.toFixed(2));
      $('spline-halo').setAttribute('fill', strokeVar);
      const rOuter = $('art14-ring-outer');
      const rInner = $('art14-ring-inner');
      if (rOuter) { rOuter.setAttribute('cx', sp.endX.toFixed(2)); rOuter.setAttribute('cy', sp.endY.toFixed(2)); }
      if (rInner) { rInner.setAttribute('cx', sp.endX.toFixed(2)); rInner.setAttribute('cy', sp.endY.toFixed(2)); }
      $('spline-dot').setAttribute('cx', sp.endX.toFixed(2));
      $('spline-dot').setAttribute('cy', sp.endY.toFixed(2));
      $('spline-dot').setAttribute('fill', strokeVar);
      if (metric === 'temp') {
        $('axis-top').textContent = `${Math.round(axis.max)}°`;
        $('axis-mid').textContent = `${Math.round(axis.mid)}°`;
        $('axis-bottom').textContent = `${Math.round(axis.min)}°`;
      } else if (metric === 'fan') {
        const fmtFan = (v) => (v === 0) ? '0' : (v >= 1000 ? `${(v / 1000).toFixed(v % 1000 === 0 ? 0 : 1)}k` : String(Math.round(v)));
        $('axis-top').textContent = fmtFan(axis.max);
        $('axis-mid').textContent = fmtFan(axis.mid);
        $('axis-bottom').textContent = fmtFan(axis.min);
      } else {
        $('axis-top').textContent = `${Math.round(axis.max)}W`;
        $('axis-mid').textContent = `${Math.round(axis.mid)}W`;
        $('axis-bottom').textContent = `${Math.round(axis.min)}W`;
      }
      ui.trendHoverState = { sp, svgW, metric };
    } else {
      $('axis-top').textContent = '--';
      $('axis-mid').textContent = '--';
      $('axis-bottom').textContent = '--';
      ui.trendHoverState = null;
    }

    document.querySelectorAll('.subtle-tab[data-metric]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.metric === ui.metric));
    });
    document.querySelectorAll('.reading-block[data-reading-metric]').forEach((blk) => {
      blk.dataset.activeTrend = String(blk.dataset.readingMetric === ui.metric);
    });
  }

  /* Click-to-Cycle CPU Badge (original SVG fallback + optional local ui/badges/*.png via virtual host) */
  const plaqueChip  = $('hw-plaque-chip');
  const plaqueBadge = $('hw-plaque-badge');
  const plaqueWrap  = $('hw-plaque');
  const defaultEmblemSrc = plaqueBadge ? plaqueBadge.getAttribute('src') : '';
  const aboutBadgeImg = $('about-badge-img');
  if (aboutBadgeImg && defaultEmblemSrc) aboutBadgeImg.src = defaultEmblemSrc;
  const CPU_BADGES = [
    { key: 'snapdragon', name: 'EchoTurboX', tone: 'echo', src: defaultEmblemSrc, localSrc: 'badges/snapdragon.png', localName: 'Snapdragon X Elite', localTone: 'snapdragon', available: true },
    { key: 'ultra5',     name: 'Intel Core Ultra 5', tone: 'intel',      src: 'badges/core-ultra-5.png', available: false },
    { key: 'ultra7',     name: 'Intel Core Ultra 7', tone: 'intel',      src: 'badges/core-ultra-7.png', available: false }
  ];
  let desiredBadgeIdx = 0;

  function applyCpuBadge(idx, animate) {
    if (!plaqueChip || !plaqueBadge) return;
    desiredBadgeIdx = (idx >= 0 && idx < CPU_BADGES.length) ? idx : 0;
    const safeIdx = (CPU_BADGES[desiredBadgeIdx] && CPU_BADGES[desiredBadgeIdx].available) ? desiredBadgeIdx : 0;
    const b = CPU_BADGES[safeIdx];
    ui.badgeIdx = safeIdx;
    const commit = () => {
      plaqueBadge.src = b.src;
      plaqueBadge.alt = b.name;
      plaqueChip.dataset.badgeTone = b.tone;
      plaqueChip.title = t('badge.tip', { name: b.name });
      if (plaqueWrap) plaqueWrap.setAttribute('aria-label', `${b.name} · HONOR MagicBook Art 14`);
      plaqueChip.classList.remove('is-swapping');
    };
    if (animate) {
      plaqueChip.classList.add('is-swapping');
      clearTimeout(ui.badgeSwapTimer);
      ui.badgeSwapTimer = setTimeout(commit, 95);
    } else {
      commit();
    }
  }

  if (plaqueChip && plaqueBadge) {
    const probeLocalBadge = (slotIdx, isDefaultSlot) => {
      const entry = CPU_BADGES[slotIdx];
      const url = isDefaultSlot ? entry.localSrc : entry.src;
      if (!url) return;
      const img = new Image();
      img.onload = () => {
        if (img.naturalWidth > 0) {
          entry.src = url;
          if (entry.localName) entry.name = entry.localName;
          if (entry.localTone) entry.tone = entry.localTone;
          entry.available = true;
          if (desiredBadgeIdx === slotIdx) applyCpuBadge(slotIdx, false);
        }
      };
      img.onerror = () => {};
      img.src = url;
    };
    probeLocalBadge(0, true);
    probeLocalBadge(1, false);
    probeLocalBadge(2, false);

    plaqueBadge.addEventListener('error', () => {
      CPU_BADGES[0].src = defaultEmblemSrc;
      if (ui.badgeIdx !== 0) {
        applyCpuBadge(0, false);
        post({ cmd: 'setCpuBadge', value: 0 });
      } else {
        plaqueBadge.src = defaultEmblemSrc;
      }
    });
    const cycleBadge = () => {
      const avail = CPU_BADGES.map((b, i) => (b.available ? i : -1)).filter((i) => i >= 0);
      if (avail.length <= 1) return;
      const pos = avail.indexOf(ui.badgeIdx);
      const next = avail[(pos + 1) % avail.length];
      applyCpuBadge(next, true);
      post({ cmd: 'setCpuBadge', value: next });
    };
    plaqueChip.addEventListener('click', cycleBadge);
    plaqueChip.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        e.preventDefault();
        cycleBadge();
      }
    });
  }

  /* Titlebar Skin & Dual-Style Switcher Popover + Olive Smart-Dark Polarity */
  const OLIVE_PREV_THEME_KEY = 'echoturbox.olivePrevThemePref';
  const UI_STYLE_KEY = 'echoturbox.uiStyle';
  let olivePrevThemeMem = null;
  function getOlivePrevTheme() {
    try {
      const v = window.localStorage.getItem(OLIVE_PREV_THEME_KEY);
      if (v === 'system' || v === 'light') return v;
    } catch (_) {}
    return olivePrevThemeMem;
  }
  function setOlivePrevTheme(val) {
    olivePrevThemeMem = val || null;
    try {
      if (val) window.localStorage.setItem(OLIVE_PREV_THEME_KEY, val);
      else     window.localStorage.removeItem(OLIVE_PREV_THEME_KEY);
    } catch (_) {}
  }
  function loadUiStyle() {
    try {
      const v = window.localStorage.getItem(UI_STYLE_KEY);
      if (v === 'art14' || v === 'mica') return v;
    } catch (_) {}
    return 'mica';
  }
  function saveUiStyle(st) {
    try { window.localStorage.setItem(UI_STYLE_KEY, st); } catch (_) {}
  }
  function syncStyleUi(styleKey) {
    const st = (styleKey === 'art14') ? 'art14' : 'mica';
    root.dataset.style = st;
    document.querySelectorAll('[data-style-pref]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.stylePref === st));
    });
  }
  syncStyleUi(loadUiStyle());

  function applyLanguage(lang, rerender = true) {
    const next = (lang === 'en') ? 'en' : 'zh-CN';
    curLang = next;
    root.lang = next;
    try { window.localStorage.setItem(LANG_KEY, next); } catch (_) {}
    document.querySelectorAll('[data-i18n]').forEach((el) => {
      el.textContent = t(el.dataset.i18n);
    });
    document.querySelectorAll('[data-i18n-title]').forEach((el) => {
      el.title = t(el.dataset.i18nTitle);
    });
    document.querySelectorAll('[data-i18n-aria]').forEach((el) => {
      el.setAttribute('aria-label', t(el.dataset.i18nAria));
    });
    const langBtn = $('btn-lang-toggle');
    if (langBtn) {
      const tip = t('lang.toggleTitle');
      langBtn.title = tip;
      langBtn.setAttribute('aria-label', tip);
    }
    if (plaqueChip) {
      const b = CPU_BADGES[ui.badgeIdx] || CPU_BADGES[0];
      plaqueChip.title = t('badge.tip', { name: b.name });
    }
    if (rerender && ui.lastData) {
      applySnapshot(ui.lastData);
    } else {
      syncSkinUi(root.dataset.skin || 'winter');
    }
  }
  const langToggleBtn = $('btn-lang-toggle');
  if (langToggleBtn) {
    langToggleBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      const next = (curLang === 'zh-CN') ? 'en' : 'zh-CN';
      if (ui.lastData) ui.lastData.lang = next;
      applyLanguage(next, true);
      post({ cmd: 'setLanguage', value: next });
    });
  }

  const skinBtn    = $('btn-skin-picker');
  const skinPop    = $('skin-popover');
  const aboutBtn   = $('btn-about');
  const aboutModal = $('about-modal');
  const aboutClose = $('btn-about-close');

  function setAboutModalOpen(open) {
    if (!aboutModal || !aboutBtn) return;
    aboutModal.hidden = !open;
    aboutBtn.setAttribute('aria-expanded', String(!!open));
  }
  function setSkinPopoverOpen(open) {
    if (!skinPop || !skinBtn) return;
    if (open) setAboutModalOpen(false);
    skinPop.hidden = !open;
    skinBtn.setAttribute('aria-expanded', String(!!open));
  }
  function syncSkinUi(skinKey) {
    const sk = VALID_SKINS[skinKey] ? skinKey : 'winter';
    root.dataset.skin = sk;
    const lbl = $('skin-picker-label');
    if (lbl) lbl.textContent = t(`skin.${sk}`);
    document.querySelectorAll('.skin-opt[data-skin-pref]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.skinPref === sk));
    });
  }
  try {
    const savedLang = window.localStorage.getItem(LANG_KEY);
    if (savedLang === 'en' || savedLang === 'zh-CN') applyLanguage(savedLang, false);
  } catch (_) {}
  if (skinBtn && skinPop) {
    skinBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      setSkinPopoverOpen(skinPop.hidden);
    });
    document.querySelectorAll('[data-style-pref]').forEach((btn) => {
      btn.addEventListener('click', (e) => {
        e.stopPropagation();
        const st = (btn.dataset.stylePref === 'art14') ? 'art14' : 'mica';
        saveUiStyle(st);
        syncStyleUi(st);
        post({ cmd: 'setUiStyle', value: st });
        if (ui.lastData) renderTrend(ui.lastData);
      });
    });
    document.querySelectorAll('.skin-opt[data-skin-pref]').forEach((btn) => {
      btn.addEventListener('click', (e) => {
        e.stopPropagation();
        const prevSkin = (ui.lastData && ui.lastData.skin) || root.dataset.skin || 'winter';
        const sk = btn.dataset.skinPref;
        let nextThemePref = null;
        let nextOlivePrev = (ui.lastData && ui.lastData.olivePrevThemePref) || getOlivePrevTheme() || '';
        if (sk !== prevSkin) {
          const curResolvedTheme = (ui.lastData && ui.lastData.theme) || root.dataset.theme || 'light';
          const curThemePref = (ui.lastData && ui.lastData.themePref) || 'system';
          if (sk === 'olive') {
            if (curResolvedTheme !== 'dark') {
              nextOlivePrev = (curThemePref === 'light') ? 'light' : 'system';
              setOlivePrevTheme(nextOlivePrev);
              nextThemePref = 'dark';
            } else {
              nextOlivePrev = '';
              setOlivePrevTheme(null);
            }
          } else if (prevSkin === 'olive') {
            const saved = nextOlivePrev || getOlivePrevTheme();
            if (saved) {
              nextOlivePrev = '';
              setOlivePrevTheme(null);
              nextThemePref = saved;
            }
          }
        }
        syncSkinUi(sk);
        if (nextThemePref === 'dark') root.dataset.theme = 'dark';
        else if (nextThemePref === 'light') root.dataset.theme = 'light';
        setSkinPopoverOpen(false);
        const payload = { cmd: 'setAppearance', skin: sk, olivePrevThemePref: nextOlivePrev };
        if (nextThemePref) payload.themePref = nextThemePref;
        post(payload);
      });
    });
    const skinWrap = $('skin-picker-wrap');
    document.addEventListener('pointerdown', (e) => {
      if (!skinPop.hidden && skinWrap && !skinWrap.contains(e.target)) {
        setSkinPopoverOpen(false);
      }
      if (!e.target.closest('.bat-mode-picker')) {
        closeBatModeMenu();
      }
      if (!e.target.closest('.fnkey-picker')) {
        closeAllFnKeyMenus();
      }
    }, true);
    window.addEventListener('blur', () => {
      if (!skinPop.hidden) setSkinPopoverOpen(false);
      closeBatModeMenu();
      closeAllFnKeyMenus();
    });
    document.addEventListener('visibilitychange', () => {
      if (document.hidden) {
        if (!skinPop.hidden) setSkinPopoverOpen(false);
        setAboutModalOpen(false);
        closeBatModeMenu();
        closeAllFnKeyMenus();
      }
    });
    window.addEventListener('keydown', (e) => {
      if (e.key === 'Escape') {
        if (!skinPop.hidden) setSkinPopoverOpen(false);
        setAboutModalOpen(false);
        closeBatModeMenu();
        closeAllFnKeyMenus();
      }
    }, true);
  }
  if (aboutBtn && aboutModal) {
    aboutBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      const willOpen = aboutModal.hidden;
      if (willOpen) {
        setSkinPopoverOpen(false);
        closeBatModeMenu();
        closeAllFnKeyMenus();
      }
      setAboutModalOpen(willOpen);
    });
    if (aboutClose) {
      aboutClose.addEventListener('click', () => setAboutModalOpen(false));
    }
    aboutModal.addEventListener('pointerdown', (e) => {
      if (e.target === aboutModal) setAboutModalOpen(false);
    });
    aboutModal.querySelectorAll('[data-about-link]').forEach((btn) => {
      btn.addEventListener('click', () => {
        post({ cmd: 'openAboutLink', value: btn.dataset.aboutLink });
      });
    });
  }

  function closeBatModeMenu() {
    const m = $('menu-bat-mode');
    const b = $('btn-bat-mode');
    const r = $('row-battery-mode');
    if (m) m.hidden = true;
    if (b) b.setAttribute('aria-expanded', 'false');
    if (r) r.classList.remove('is-open');
  }

  function closeAllFnKeyMenus() {
    document.querySelectorAll('.fnkey-menu').forEach((m) => { m.hidden = true; });
    document.querySelectorAll('[data-fnkey-trigger]').forEach((b) => { b.setAttribute('aria-expanded', 'false'); });
    document.querySelectorAll('.fnkey-card').forEach((c) => { c.classList.remove('is-open'); });
  }

  function applySnapshot(d) {
    if (!d) return;
    ui.lastData = d;
    if ((d.lang === 'en' || d.lang === 'zh-CN') && d.lang !== curLang) {
      applyLanguage(d.lang, false);
    }
    if (d.appVersion) {
      const verEl = $('about-version');
      if (verEl) verEl.textContent = `v${d.appVersion}`;
    }
    const mode = d.activeMode || 'balance';
    const isAc = !d.onBattery;

    root.dataset.theme  = d.theme || 'light';
    root.dataset.supply = isAc ? 'ac' : 'dc';
    root.dataset.mode   = mode;
    syncSkinUi(d.skin || 'winter');
    if (d.uiStyle === 'art14' || d.uiStyle === 'mica') {
      saveUiStyle(d.uiStyle);
      syncStyleUi(d.uiStyle);
    }
    if (typeof d.olivePrevThemePref === 'string') {
      setOlivePrevTheme(d.olivePrevThemePref || null);
    }

    if (typeof d.cpuBadgeId === 'number' && d.cpuBadgeId !== ui.badgeIdx) {
      applyCpuBadge(d.cpuBadgeId, false);
    }

    /* F1 Unified Footer: Enlarged 30x18 Win11 top-straddling battery (bolt / 24H2 heart) + matched-stroke mode icon */
    const hasPct       = (d.batteryPct >= 0);
    const pctNum       = hasPct ? Math.round(d.batteryPct) : 88;
    const isFull       = isAc && hasPct && pctNum >= 100;
    const guardCap     = Number(d.batteryChargeEnd || 100);
    const guardEnabled = !!d.hwWmiAuthorized && guardCap > 0 && guardCap < 100 && !d.batteryChargeOnce;
    const isProtected  = isAc && guardEnabled && (!d.charging || pctNum >= guardCap - 1);
    const isLow        = !isAc && hasPct && pctNum <= 20;
    const supplyAria   = !isAc ? t('supply.battery', { pct: hasPct ? pctNum : '--' })
      : (isProtected ? t('supply.guarded', { pct: hasPct ? pctNum : '--', cap: guardCap })
      : (isFull ? t('supply.full', { pct: hasPct ? pctNum : '--' })
      : (d.charging ? t('supply.charging', { pct: hasPct ? pctNum : '--' }) : t('supply.ac', { pct: hasPct ? pctNum : '--' }))));
    const supplyBtn  = $('nav-supply-btn');
    if (supplyBtn) {
      supplyBtn.classList.toggle('is-charging', isAc);
      supplyBtn.setAttribute('aria-label', supplyAria);
    }
    const batSlot = $('nav-battery-slot');
    if (batSlot) batSlot.innerHTML = renderF1BatterySvg(pctNum, isAc, isFull, isLow, isProtected);
    const supplyTextEl = $('nav-supply-text');
    supplyTextEl.textContent = hasPct ? `${pctNum}%` : '--';
    supplyTextEl.classList.toggle('ft-low-text', isLow);

    const toneKey = d.schedulerEnabled ? mode : 'paused';
    const footerEl = $('nav-footer-f1');
    if (footerEl) {
      footerEl.classList.remove('ft-tone-eco', 'ft-tone-balance', 'ft-tone-perf', 'ft-tone-paused');
      footerEl.classList.add(`ft-tone-${toneKey}`);
    }
    const chipEl = $('brand-mode-chip');
    if (chipEl) chipEl.classList.toggle('is-paused', !d.schedulerEnabled);
    const modeIconUse = $('brand-mode-icon');
    if (modeIconUse) modeIconUse.setAttribute('href', MODE_ICONS[toneKey] || '#i-ft-balance');
    $('brand-mode-label').textContent = d.schedulerEnabled ? modeLabel(mode) : t('mode.paused');

    document.querySelectorAll('[data-mode-btn]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.modeBtn === mode));
    });

    /* Page 1: 3-Row Left Telemetry (Temp, Power, Dual Fans) */
    $('val-temp').textContent = d.pkgTempValid ? Number(d.pkgTemp).toFixed(1) : '--';
    if (d.pkgMinMaxValid) {
      $('meta-temp-high').textContent = `${t('ov.high')} ${Number(d.pkgTempHigh).toFixed(1)}°`;
      $('meta-temp-low').textContent  = `${t('ov.low')} ${Number(d.pkgTempLow).toFixed(1)}°`;
    } else {
      $('meta-temp-high').textContent = `${t('ov.high')} --`;
      $('meta-temp-low').textContent  = `${t('ov.low')} --`;
    }

    $('val-power').textContent = d.heroPowerValid ? Number(d.heroPowerW).toFixed(2) : '--';
    const cpuTxt = d.cpuPowerValid ? `${Number(d.cpuPowerW).toFixed(2)} W` : '--';
    const gpuTxt = d.gpuPowerValid ? `${Number(d.gpuPowerW).toFixed(2)} W` : '--';
    $('meta-power-cpu').textContent = `CPU ${cpuTxt}`;
    $('meta-power-gpu').textContent = `GPU ${gpuTxt}`;

    const wmiOk = !!d.hwWmiAuthorized;
    $('fan-dual-grid').hidden  = !wmiOk;
    $('fan-unit-label').classList.toggle('is-invisible', !wmiOk);
    $('fan-unlock-row').hidden = wmiOk;
    if (wmiOk) {
      const fl = d.fansValid ? Math.max(0, Math.round(Number(d.fan0Rpm || 0))) : -1;
      const fr = d.fansValid ? Math.max(0, Math.round(Number(d.fan1Rpm || 0))) : -1;
      const flEl = $('val-fan-l');
      const frEl = $('val-fan-r');
      flEl.textContent = (fl >= 0) ? String(fl) : '--';
      frEl.textContent = (fr >= 0) ? String(fr) : '--';
      flEl.classList.toggle('is-silent', fl === 0);
      frEl.classList.toggle('is-silent', fr === 0);
    }

    const clusters = d.clusters || [];
    for (let idx = 0; idx < 3; idx++) {
      const c = clusters[idx];
      const tEl = document.querySelector(`[data-c-temp="${idx}"]`);
      const fEl = document.querySelector(`[data-c-freq="${idx}"]`);
      const pEl = document.querySelector(`[data-c-pwr="${idx}"]`);
      const bars = document.querySelectorAll(`[data-c-cores="${idx}"] .core-slot > i`);
      if (!c) continue;
      if (tEl) tEl.textContent = c.tempValid ? Number(c.temp).toFixed(1) : '--';
      if (fEl) fEl.textContent = c.freqValid ? `${(Number(c.freqMhz) / 1000).toFixed(2)} GHz` : '-- GHz';
      if (pEl) pEl.textContent = c.powerValid ? `${Number(c.powerW).toFixed(2)} W` : '-- W';
      const loads = c.coreLoads || [];
      const valids = c.coreLoadsValid || [];
      bars.forEach((bar, k) => {
        const ok = !!valids[k];
        const pct = ok ? Math.min(100, Math.max(4, Number(loads[k] || 0))) : 4;
        bar.style.width = `${pct.toFixed(0)}%`;
        bar.style.opacity = ok ? '' : '0.25';
      });
    }
    $('clusters-summary').textContent = d.cpuLoadValid ? `${t('ov.totalLoad')} ${Math.round(d.cpuTotalLoadPct)}%` : `${t('ov.totalLoad')} --`;

    const gesturesOn = d.touchpadGesturesEnabled !== false;
    $('overview-toggle-gestures').setAttribute('aria-checked', String(gesturesOn));
    const hdrSup = !!d.hdrSupported;
    const hdrOn  = hdrSup && !!d.hdrEnabled;
    $('hdr-card').classList.toggle('is-disabled', !hdrSup);
    $('overview-toggle-hdr').setAttribute('aria-checked', String(hdrOn));
    $('overview-toggle-hdr').disabled = !hdrSup;

    const warmOn  = !!d.warmEnabled;
    const warmPct = Math.max(1, Math.min(100, Math.round(Number(d.warmStrength ?? 30))));
    const warmMired = (1000000 / 6500) + (warmPct / 100) * ((1000000 / 4000) - (1000000 / 6500));
    const warmKelvin = Math.round((1000000 / warmMired) / 10) * 10;
    const warmTip = warmOn ? t('fly.warmToOff', { pct: warmPct }) : t('fly.warmToOn');
    const ovTogWarm = $('overview-toggle-warm');
    if (ovTogWarm) {
      ovTogWarm.setAttribute('aria-checked', String(warmOn));
      ovTogWarm.title = warmTip;
    }
    const togWarm = $('toggle-warm-care');
    if (togWarm) togWarm.setAttribute('aria-checked', String(warmOn));
    const nlHint = $('hint-warm-nightlight');
    if (nlHint) nlHint.hidden = !(warmOn && !!d.winNightLightActive);
    const rowWarmStr = $('row-warm-strength');
    if (rowWarmStr) rowWarmStr.classList.toggle('is-disabled', !warmOn);
    const swWarmEl = $('slider-warm-strength');
    if (swWarmEl) swWarmEl.disabled = !warmOn;
    if (!ui.draggingWarm) {
      const svw = $('slider-warm-val');
      if (swWarmEl) {
        swWarmEl.value = String(warmPct);
        swWarmEl.style.setProperty('--pct', `${(((warmPct - 1) / 99) * 100).toFixed(1)}%`);
      }
      if (svw) svw.textContent = `${warmPct}% · ${warmKelvin}K`;
    }
    const warmTint = Math.max(-20, Math.min(20, Math.round(Number(d.warmTint ?? 0))));
    const formatTintLabel = (v) => (v === 0) ? t('warm.tintStd') : (v < 0 ? t('warm.tintRose', { n: Math.abs(v) }) : t('warm.tintGreen', { n: v }));
    const rowWarmTint = $('row-warm-tint');
    if (rowWarmTint) rowWarmTint.classList.toggle('is-disabled', !warmOn);
    const swTintEl = $('slider-warm-tint');
    const svTintEl = $('slider-warm-tint-val');
    if (swTintEl) swTintEl.disabled = !warmOn;
    if (svTintEl) svTintEl.disabled = !warmOn;
    if (!ui.draggingTint) {
      if (swTintEl) swTintEl.value = String(warmTint);
      if (svTintEl) svTintEl.textContent = formatTintLabel(warmTint);
    }

    const liveHz = Number(d.displayHz || 120);
    document.querySelectorAll('[data-refresh-btn]').forEach((btn) => {
      const val = Number(btn.dataset.refreshBtn);
      const active = (val <= 60) ? (liveHz <= 75) : (liveHz > 75);
      btn.setAttribute('aria-pressed', String(active));
      btn.disabled = !d.dualHz;
    });

    $('scheduler-btn-label').textContent = d.schedulerEnabled ? t('pwr.pause') : t('pwr.resume');
    $('scheduler-btn-icon').setAttribute('href', d.schedulerEnabled ? '#i-pause' : '#i-flash');
    $('btn-toggle-scheduler').classList.toggle('is-primary', !d.schedulerEnabled);
    $('tag-ac-active').hidden = !isAc;
    $('tag-dc-active').hidden = isAc;
    document.querySelectorAll('[data-ac-mode]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.acMode === d.acMode));
    });
    document.querySelectorAll('[data-dc-mode]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.dcMode === d.dcMode));
    });
    $('toggle-auto60').setAttribute('aria-checked', String(!!d.auto60OnBattery));

    /* Page 3: Battery & Storage (Symmetric 3-card + 1-row layout) */
    const sumKey = !isAc ? 'bat.sumDc'
      : (isProtected ? 'bat.sumAcGuarded'
      : (isFull ? 'bat.sumAcFull'
      : (d.charging ? 'bat.sumAcCharging' : 'bat.sumAc')));
    const batSumEl = $('battery-status-summary');
    if (batSumEl) batSumEl.textContent = t(sumKey, { pct: hasPct ? pctNum : '--' });

    $('val-bat-health').textContent = (d.batteryHealthPct > 0) ? Number(d.batteryHealthPct).toFixed(1) : '--';
    const hasCap = d.batteryFullWh > 0 && d.batteryDesignWh > 0;
    const hasCyc = d.batteryCycleCount >= 0;
    if (hasCap && hasCyc) {
      $('sub-bat-capacity').textContent = t('bat.capAndCycles', {
        full: Number(d.batteryFullWh).toFixed(1),
        design: Number(d.batteryDesignWh).toFixed(1),
        n: d.batteryCycleCount
      });
    } else if (hasCap) {
      $('sub-bat-capacity').textContent = `${Number(d.batteryFullWh).toFixed(1)} / ${Number(d.batteryDesignWh).toFixed(1)} Wh`;
    } else {
      $('sub-bat-capacity').textContent = '-- / -- Wh';
    }

    $('val-bat-temp').textContent = (d.batteryTempValid && d.batteryTempC > 0) ? Number(d.batteryTempC).toFixed(1) : '--';
    $('sub-bat-cell').textContent = d.batteryVendor
      ? t('bat.tempSub', { name: d.batteryVendor })
      : t('bat.tempSubNoVendor');

    const lblLive  = $('lbl-bat-live-kpi');
    const valLive  = $('val-bat-live');
    const unitLive = $('unit-bat-live');
    const subLive  = $('sub-bat-live');
    if (wmiOk && d.batteryVoltV > 0) {
      if (lblLive)  lblLive.textContent  = t('bat.kpiVoltage');
      if (valLive)  valLive.textContent  = Number(d.batteryVoltV).toFixed(2);
      if (unitLive) unitLive.textContent = 'V';
      if (subLive)  subLive.textContent  = (!isAc && d.adapterVoltV <= 0)
        ? t('bat.onBatterySub')
        : (d.adapterVoltV > 0 ? t('bat.adapterPd', { v: Number(d.adapterVoltV).toFixed(1) }) : t('bat.sumAc', { pct: hasPct ? pctNum : '--' }));
    } else {
      if (lblLive)  lblLive.textContent  = t('bat.kpiCharge');
      if (valLive)  valLive.textContent  = hasPct ? String(pctNum) : '--';
      if (unitLive) unitLive.textContent = '%';
      if (subLive)  subLive.textContent  = isAc ? t('bat.sumAc', { pct: hasPct ? pctNum : '--' }) : t('bat.onBatterySub');
    }

    const batMode = d.batteryGuardMode || 'off';
    const batRanges = { home: '40–70%', office: '70–90%', travel: '95–100%', off: '0–100%' };
    const canChargeOnce = wmiOk && (batMode === 'home' || batMode === 'office');
    $('row-battery-mode').classList.toggle('is-disabled', !wmiOk);
    $('btn-bat-mode').disabled = !wmiOk;
    if (!wmiOk) closeBatModeMenu();
    $('btn-authorize-battery').hidden = wmiOk;
    $('lbl-bat-mode').textContent = `${t(`bat.${batMode}Name`)} · ${batRanges[batMode] || '0–100%'}`;
    $('desc-bat-mode').textContent = t(`bat.${batMode}Desc`);
    const onceTag = $('tag-bat-charge-once');
    if (onceTag) onceTag.hidden = !(canChargeOnce && d.batteryChargeOnce);
    document.querySelectorAll('.bat-mode-opt[data-bat-mode]').forEach((opt) => {
      opt.setAttribute('aria-pressed', String(opt.dataset.batMode === batMode));
    });
    const onceBtn = $('btn-charge-once');
    if (onceBtn) {
      onceBtn.hidden = !canChargeOnce;
      onceBtn.classList.toggle('is-primary', !!d.batteryChargeOnce);
      const onceLbl = $('charge-once-label');
      if (onceLbl) onceLbl.textContent = d.batteryChargeOnce ? t('bat.chargeOnceActive') : t('bat.chargeOnce');
    }

    /* Page 3 (Lower Half): Native Zero-UAC UFS 4.0 Storage */
    const ufsSec = $('section-ufs-storage');
    if (ufsSec) ufsSec.hidden = !d.ufsPresent;
    if (d.ufsPresent) {
      const linkPart = (d.ufsLinkGear > 0 && d.ufsLinkLanes > 0)
        ? `${d.ufsSpecVer || 'UFS'} Gear ${d.ufsLinkGear}×${d.ufsLinkLanes}`
        : (d.ufsSpecVer || '');
      const idParts = [d.ufsModel, linkPart, d.ufsFirmware ? `FW ${d.ufsFirmware}` : '', d.ufsMfgDate].filter(Boolean);
      $('ufs-identity-sub').textContent = idParts.join(' · ');

      const eol = Number(d.ufsPreEol || 1);
      const healthEl = $('val-ufs-health');
      healthEl.textContent = (eol === 3) ? t('ufs.healthCrit') : ((eol === 2) ? t('ufs.healthWarn') : t('ufs.healthOk'));
      healthEl.classList.toggle('is-warn', eol === 2);
      healthEl.classList.toggle('is-crit', eol >= 3);
      $('sub-ufs-wear').textContent = t('ufs.wearSub', { wear: d.ufsWearText || '--', cap: d.ufsCapGb || '--' });

      const ufsTempEl = $('val-ufs-temp');
      ufsTempEl.textContent = (d.ufsRefTempValid && d.ufsRefTempC > 0) ? Number(d.ufsRefTempC).toFixed(1) : '--';
      ufsTempEl.parentElement.classList.toggle('is-warn', !!d.ufsThrottled);
      $('sub-ufs-thermal').textContent = t('ufs.tempSub');

      const wbEl = $('val-ufs-wb');
      const wbPct = (d.ufsWbAvailPct >= 0) ? Math.round(d.ufsWbAvailPct) : -1;
      wbEl.textContent = (wbPct >= 0) ? String(wbPct) : '--';
      wbEl.parentElement.classList.toggle('is-warn', wbPct >= 0 && wbPct <= 20);
      $('sub-ufs-wb').textContent = t('ufs.wbSub', { gb: d.ufsWbSizeGb || '--', wear: d.ufsWbWearText || '--' });

      const fmtMBs = (v) => { const n = Number(v || 0); return (n >= 100) ? String(Math.round(n)) : n.toFixed(1); };
      $('metric-ufs-read').textContent  = `${fmtMBs(d.ufsReadMBs)} MB/s`;
      $('metric-ufs-write').textContent = `${fmtMBs(d.ufsWriteMBs)} MB/s`;
      $('metric-ufs-lat').textContent   = `${Number(d.ufsLatencyMs || 0).toFixed(1)} ms`;
    }

    const bgEl  = $('status-bg-throttle');
    const bgTxt = $('status-bg-throttle-text');
    const clEl  = $('status-cluster-consolidate');
    const clTxt = $('status-cluster-consolidate-text');
    bgEl.classList.remove('is-released', 'is-paused');
    clEl.classList.remove('is-released', 'is-paused');

    if (!d.schedulerEnabled) {
      bgEl.classList.add('is-paused');
      clEl.classList.add('is-paused');
      bgTxt.textContent = (d.pendingRestoreCount > 0) ? t('pwr.pausedPending', { n: d.pendingRestoreCount }) : t('pwr.paused');
      clTxt.textContent = t('pwr.paused');
    } else if (mode === 'perf') {
      bgEl.classList.add('is-released');
      clEl.classList.add('is-released');
      bgTxt.textContent = t('pwr.bgOff');
      clTxt.textContent = t('pwr.clOff');
    } else {
      bgTxt.textContent = (isAc && mode === 'eco') ? t('pwr.bgEcoAc') : t('pwr.bgActive');
      clTxt.textContent = t('pwr.clActive');
    }

    $('metric-folded').textContent = String(d.throttledCount || 0);
    $('metric-audio').textContent  = String(d.audioExemptCount || 0);
    $('metric-timer').textContent  = d.timerValid ? `${Number(d.timerCurMs).toFixed(1)} ms` : '--';

    const col05Ok = !!d.col05Ready;
    $('row-press-sensitivity').classList.toggle('is-disabled', !col05Ok);
    $('row-haptic-strength').classList.toggle('is-disabled', !col05Ok);
    const curSens = Number(d.pressSensitivity ?? 0);
    document.querySelectorAll('[data-sens-btn]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(Number(btn.dataset.sensBtn) === curSens));
      btn.disabled = !col05Ok;
    });
    const curHap = Number(d.hapticLevel ?? 1);
    document.querySelectorAll('[data-haptic-btn]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(Number(btn.dataset.hapticBtn) === curHap));
      btn.disabled = !col05Ok;
    });

    $('gestures-btn-label').textContent = gesturesOn ? t('tp.disable') : t('tp.enable');
    $('gestures-btn-icon').setAttribute('href', gesturesOn ? '#i-stop' : '#i-play');
    $('btn-toggle-gestures').classList.toggle('is-primary', !gesturesOn);
    $('touchpad-gestures-list').classList.toggle('is-disabled', !gesturesOn);

    const edgeOn = !!d.edgeGesture;
    $('toggle-edge-gesture').setAttribute('aria-checked', String(edgeOn));
    $('row-slider-bright').classList.toggle('is-disabled', !edgeOn);
    $('row-slider-vol').classList.toggle('is-disabled', !edgeOn);
    $('slider-bright').disabled = !gesturesOn || !edgeOn;
    $('slider-vol').disabled    = !gesturesOn || !edgeOn;
    if (!ui.draggingBright && d.brightness >= 0) {
      $('slider-bright').value = String(d.brightness);
      $('slider-bright').style.setProperty('--pct', `${d.brightness}%`);
      $('slider-bright-val').textContent = `${d.brightness}%`;
    }
    if (!ui.draggingVol && d.volume >= 0) {
      $('slider-vol').value = String(d.volume);
      $('slider-vol').style.setProperty('--pct', `${d.volume}%`);
      $('slider-vol-val').textContent = `${d.volume}%`;
    }
    $('toggle-corner-left').setAttribute('aria-checked', String(!!d.cornerLeftMinimize));
    $('toggle-corner-right').setAttribute('aria-checked', String(!!d.cornerRightClose));

    const camOn = !!d.cameraHints;
    $('toggle-camera-hints').setAttribute('aria-checked', String(camOn));
    $('row-camera-preview').classList.toggle('is-disabled', !camOn);
    document.querySelectorAll('[data-cam-preview]').forEach((btn) => {
      btn.disabled = !camOn;
    });

    const hkBtn  = $('btn-hotkey-capture');
    const hkHint = $('hint-hotkey-status');
    if (hkBtn && !ui.recordingHotkey) {
      hkBtn.textContent = d.quickBlankHotkeyVk ? d.quickBlankHotkeyText : t('oled.notSet');
      hkBtn.classList.remove('is-recording');
    }
    if (hkHint && !ui.recordingHotkey) {
      if (d.quickBlankHotkeyConflict && d.quickBlankConflictText) {
        hkHint.textContent = t('oled.conflict', { k: d.quickBlankConflictText });
        hkHint.classList.add('is-error');
        hkHint.hidden = false;
      } else {
        hkHint.textContent = '';
        hkHint.classList.remove('is-error');
        hkHint.hidden = true;
      }
    }

    const fnOn = d.fnKeysEnabled !== false;
    $('fnkeys-btn-label').textContent = fnOn ? t('fn.disable') : t('fn.enable');
    $('fnkeys-btn-icon').setAttribute('href', fnOn ? '#i-stop' : '#i-play');
    $('btn-toggle-fnkeys').classList.toggle('is-primary', !fnOn);
    $('fnkey-grid').classList.toggle('is-disabled', !fnOn);
    const fnMap = { f10: d.fnF10Action || 'open_main', f11: d.fnF11Action || 'off', f12: d.fnF12Action || 'print_screen' };
    ['f10', 'f11', 'f12'].forEach((k) => {
      const val = fnMap[k];
      const lbl = $(`lbl-fnkey-${k}`);
      const btn = $(`btn-fnkey-${k}`);
      if (lbl) lbl.textContent = t(`fn.${val}`);
      if (btn) btn.classList.toggle('is-off', val === 'off');
      document.querySelectorAll(`.fnkey-opt[data-fnkey="${k}"]`).forEach((opt) => {
        opt.setAttribute('aria-pressed', String(opt.dataset.fnval === val));
      });
    });

    document.querySelectorAll('[data-theme-pref]').forEach((btn) => {
      btn.setAttribute('aria-pressed', String(btn.dataset.themePref === d.themePref));
    });
    const isAppIcon = (d.trayIconMode === 'icon');
    const modeIconBtn = $('tray-mode-icon');
    const modeTempBtn = $('tray-mode-temp');
    if (modeIconBtn) modeIconBtn.setAttribute('aria-pressed', String(isAppIcon));
    if (modeTempBtn) modeTempBtn.setAttribute('aria-pressed', String(!isAppIcon));
    const trayColorGroup = $('tray-color-group');
    if (trayColorGroup) trayColorGroup.classList.toggle('is-disabled', isAppIcon);
    $('tray-color-auto').disabled = isAppIcon;
    $('swatch-custom-wrap').disabled = isAppIcon;
    const rowColorByTemp = $('row-color-by-temp');
    if (rowColorByTemp) rowColorByTemp.classList.toggle('is-disabled', isAppIcon);
    $('toggle-color-by-temp').disabled = isAppIcon;

    $('tray-color-auto').setAttribute('aria-pressed', String(!!d.trayColorAuto));
    $('swatch-custom-wrap').setAttribute('aria-pressed', String(!d.trayColorAuto));
    const dotEl = $('custom-color-dot');
    if (dotEl && d.trayCustomColorHex) {
      dotEl.style.background = !d.trayColorAuto ? d.trayCustomColorHex : '';
    }
    $('toggle-color-by-temp').setAttribute('aria-checked', String(!!d.colorByTemp));
    const autoTag = $('tag-autostart-state');
    autoTag.textContent = d.autoStart ? t('sys.configured') : t('sys.notConfigured');
    autoTag.classList.toggle('settings-tag', !!d.autoStart);
    autoTag.classList.toggle('settings-hint', !d.autoStart);
    $('toggle-power-toast').setAttribute('aria-checked', String(!!d.powerToastEnabled));

    const authTag = $('tag-hw-auth-state');
    const authBtn = $('btn-toggle-hw-auth');
    if (authTag) {
      authTag.textContent = wmiOk ? t('hw.authorized') : t('hw.unauthorized');
      authTag.classList.toggle('settings-tag', wmiOk);
      authTag.classList.toggle('settings-hint', !wmiOk);
    }
    if (authBtn) {
      authBtn.textContent = wmiOk ? t('hw.revokeBtn') : t('hw.authEnableBtn');
    }

    renderTrend(d);
  }

  function stopHotkeyRecord(notifyHost) {
    if (!ui.recordingHotkey) return;
    ui.recordingHotkey = false;
    const hkBtn = $('btn-hotkey-capture');
    if (hkBtn) hkBtn.classList.remove('is-recording');
    if (notifyHost) post({ cmd: 'endHotkeyRecord' });
    if (ui.lastData) applySnapshot(ui.lastData);
  }

  function setPage(targetPage) {
    stopHotkeyRecord(true);
    closeBatModeMenu();
    closeAllFnKeyMenus();
    if (targetPage !== 'appearance') {
      post({ cmd: 'closeColorWheel' });
    }
    setSkinPopoverOpen(false);
    setAboutModalOpen(false);
    ui.page = targetPage;
    root.dataset.page = targetPage;
    document.querySelectorAll('.nav-item[data-nav]').forEach((btn) => {
      if (btn.dataset.nav === targetPage) btn.setAttribute('aria-current', 'page');
      else btn.removeAttribute('aria-current');
    });
    document.querySelectorAll('.page-pane[data-page]').forEach((pane) => {
      pane.classList.toggle('is-active', pane.dataset.page === targetPage);
    });
    $('overview-canvas').scrollTop = 0;
    if (targetPage === 'overview' && ui.lastData) {
      requestAnimationFrame(() => renderTrend(ui.lastData));
    }
  }

  $('titlebar').addEventListener('mousedown', (e) => {
    if (e.button !== 0 || e.target.closest('.win-btn, .skin-picker-wrap, .titlebar-lang-btn, .titlebar-about-btn')) return;
    post({ cmd: 'dragWindow' });
  });
  $('btn-min').addEventListener('click', () => post({ cmd: 'minimizeWindow' }));
  $('btn-close').addEventListener('click', () => post({ cmd: 'closeToTray' }));

  document.querySelectorAll('.nav-item[data-nav]').forEach((btn) => {
    btn.addEventListener('click', () => setPage(btn.dataset.nav));
  });

  document.querySelectorAll('[data-mode-btn]').forEach((btn) => {
    btn.addEventListener('click', () => post({ cmd: 'setMode', value: btn.dataset.modeBtn }));
  });
  document.querySelectorAll('.subtle-tab[data-metric]').forEach((btn) => {
    btn.addEventListener('click', () => { ui.metric = btn.dataset.metric; renderTrend(ui.lastData); });
  });
  document.querySelectorAll('.reading-block[data-reading-metric]').forEach((blk) => {
    blk.addEventListener('click', (e) => {
      if (e.target.closest('button')) return;
      const m = blk.dataset.readingMetric;
      const tab = document.querySelector(`.subtle-tab[data-metric="${m}"]`);
      if (tab && tab.hidden) return;
      ui.metric = m;
      renderTrend(ui.lastData);
    });
  });

  const trendStageEl = $('trend-stage');
  if (trendStageEl) {
    trendStageEl.addEventListener('mousemove', (e) => {
      if (!ui.trendHoverState || !ui.trendHoverState.sp.pts.length) return;
      const { sp, svgW, metric } = ui.trendHoverState;
      const rc = trendStageEl.getBoundingClientRect();
      if (rc.width <= 0) return;
      const relX = Math.max(0, Math.min(sp.plotW, ((e.clientX - rc.left) / rc.width) * svgW));
      const idx = Math.max(0, Math.min(sp.pts.length - 1, Math.round((relX / sp.plotW) * (sp.pts.length - 1))));
      const pt = sp.pts[idx];
      const hl = $('trend-hover-layer');
      if (hl) {
        hl.style.opacity = '1';
        $('trend-hover-guide').setAttribute('x1', pt.x.toFixed(2));
        $('trend-hover-guide').setAttribute('x2', pt.x.toFixed(2));
        $('trend-hover-halo').setAttribute('cx', pt.x.toFixed(2));
        $('trend-hover-halo').setAttribute('cy', pt.y.toFixed(2));
        $('trend-hover-dot').setAttribute('cx', pt.x.toFixed(2));
        $('trend-hover-dot').setAttribute('cy', pt.y.toFixed(2));
      }
      const tt = $('trend-tooltip');
      if (tt) {
        const secTxt = pt.secAgo === 0 ? t('ov.now') : `-${pt.secAgo}s`;
        const valTxt = (metric === 'temp') ? `${pt.v.toFixed(1)} °C`
                     : (metric === 'fan')  ? `${Math.round(pt.v)} RPM`
                                           : `${pt.v.toFixed(2)} W`;
        tt.innerHTML = `<span class="tt-sec">${secTxt}</span>${valTxt}`;
        const pct = Math.max(12, Math.min(88, (pt.x / svgW) * 100));
        tt.style.left = `${pct.toFixed(1)}%`;
        tt.hidden = false;
      }
    });
    trendStageEl.addEventListener('mouseleave', () => {
      const hl = $('trend-hover-layer');
      if (hl) hl.style.opacity = '0';
      const tt = $('trend-tooltip');
      if (tt) tt.hidden = true;
    });
  }
  window.addEventListener('resize', () => {
    if (ui.lastData && ui.page === 'overview') renderTrend(ui.lastData);
  });

  const toggleGesturesMaster = () => {
    const cur = ui.lastData ? (ui.lastData.touchpadGesturesEnabled !== false) : true;
    post({ cmd: 'setTouchpadGestures', value: !cur });
  };
  $('overview-toggle-gestures').addEventListener('click', toggleGesturesMaster);
  $('btn-toggle-gestures').addEventListener('click', toggleGesturesMaster);
  $('overview-toggle-hdr').addEventListener('click', () => {
    if (!ui.lastData || !ui.lastData.hdrSupported) return;
    post({ cmd: 'setHdrEnabled', value: !ui.lastData.hdrEnabled });
  });
  const toggleWarmCare = () => {
    const cur = !!(ui.lastData && ui.lastData.warmEnabled);
    post({ cmd: 'setWarmEnabled', value: !cur });
  };
  const ovTogWarmBtn = $('overview-toggle-warm');
  if (ovTogWarmBtn) ovTogWarmBtn.addEventListener('click', toggleWarmCare);
  const togWarmBtn = $('toggle-warm-care');
  if (togWarmBtn) togWarmBtn.addEventListener('click', toggleWarmCare);
  const swWarm = $('slider-warm-strength');
  if (swWarm) {
    swWarm.addEventListener('pointerdown',   () => { ui.draggingWarm = true; });
    swWarm.addEventListener('pointerup',     () => { ui.draggingWarm = false; });
    swWarm.addEventListener('pointercancel', () => { ui.draggingWarm = false; });
    swWarm.addEventListener('change',        () => { ui.draggingWarm = false; });
    swWarm.addEventListener('input', (e) => {
      const v = Math.max(1, Math.min(100, Math.round(Number(e.target.value))));
      const mired = (1000000 / 6500) + (v / 100) * ((1000000 / 4000) - (1000000 / 6500));
      const k = Math.round((1000000 / mired) / 10) * 10;
      swWarm.style.setProperty('--pct', `${(((v - 1) / 99) * 100).toFixed(1)}%`);
      const svw = $('slider-warm-val');
      if (svw) svw.textContent = `${v}% · ${k}K`;
      post({ cmd: 'setWarmStrength', value: v });
    });
  }
  const swTint = $('slider-warm-tint');
  const svTintVal = $('slider-warm-tint-val');
  const resetWarmTint = () => {
    if (!ui.lastData || !ui.lastData.warmEnabled) return;
    if (swTint) swTint.value = '0';
    if (svTintVal) svTintVal.textContent = t('warm.tintStd');
    post({ cmd: 'setWarmTint', value: 0 });
  };
  if (swTint) {
    swTint.addEventListener('pointerdown',   () => { ui.draggingTint = true; });
    swTint.addEventListener('pointerup',     () => { ui.draggingTint = false; });
    swTint.addEventListener('pointercancel', () => { ui.draggingTint = false; });
    swTint.addEventListener('change',        () => { ui.draggingTint = false; });
    swTint.addEventListener('input', (e) => {
      const v = Math.max(-20, Math.min(20, Math.round(Number(e.target.value))));
      if (svTintVal) {
        svTintVal.textContent = (v === 0) ? t('warm.tintStd') : (v < 0 ? t('warm.tintRose', { n: Math.abs(v) }) : t('warm.tintGreen', { n: v }));
      }
      post({ cmd: 'setWarmTint', value: v });
    });
    swTint.addEventListener('dblclick', resetWarmTint);
  }
  if (svTintVal) svTintVal.addEventListener('click', resetWarmTint);
  document.querySelectorAll('[data-refresh-btn]').forEach((btn) => {
    btn.addEventListener('click', () => {
      if (!btn.disabled) post({ cmd: 'setManualHz', value: Number(btn.dataset.refreshBtn) });
    });
  });
  const ovBlankBtn = $('overview-btn-blank');
  if (ovBlankBtn) {
    ovBlankBtn.addEventListener('click', () => post({ cmd: 'triggerQuickBlank' }));
  }

  $('btn-toggle-scheduler').addEventListener('click', () => post({ cmd: 'toggleScheduler' }));
  document.querySelectorAll('[data-ac-mode]').forEach((btn) => {
    btn.addEventListener('click', () => post({ cmd: 'setAcMode', value: btn.dataset.acMode }));
  });
  document.querySelectorAll('[data-dc-mode]').forEach((btn) => {
    btn.addEventListener('click', () => post({ cmd: 'setDcMode', value: btn.dataset.dcMode }));
  });
  $('toggle-auto60').addEventListener('click', () => {
    post({ cmd: 'setAuto60', value: !(ui.lastData && ui.lastData.auto60OnBattery) });
  });

  document.querySelectorAll('[data-sens-btn]').forEach((btn) => {
    btn.addEventListener('click', () => {
      if (!btn.disabled) post({ cmd: 'setPressSensitivity', value: Number(btn.dataset.sensBtn) });
    });
  });
  document.querySelectorAll('[data-haptic-btn]').forEach((btn) => {
    btn.addEventListener('click', () => {
      if (!btn.disabled) post({ cmd: 'setHapticLevel', value: Number(btn.dataset.hapticBtn) });
    });
  });

  $('toggle-edge-gesture').addEventListener('click', () => {
    post({ cmd: 'setEdgeGesture', value: !(ui.lastData && ui.lastData.edgeGesture) });
  });
  const sb = $('slider-bright');
  sb.addEventListener('pointerdown',   () => { ui.draggingBright = true; });
  sb.addEventListener('pointerup',     () => { ui.draggingBright = false; });
  sb.addEventListener('pointercancel', () => { ui.draggingBright = false; });
  sb.addEventListener('change',        () => { ui.draggingBright = false; });
  sb.addEventListener('input', (e) => {
    const v = Number(e.target.value);
    sb.style.setProperty('--pct', `${v}%`);
    $('slider-bright-val').textContent = `${v}%`;
    post({ cmd: 'setBrightness', value: v });
  });
  const sv = $('slider-vol');
  sv.addEventListener('pointerdown',   () => { ui.draggingVol = true; });
  sv.addEventListener('pointerup',     () => { ui.draggingVol = false; });
  sv.addEventListener('pointercancel', () => { ui.draggingVol = false; });
  sv.addEventListener('change',        () => { ui.draggingVol = false; });
  sv.addEventListener('input', (e) => {
    const v = Number(e.target.value);
    sv.style.setProperty('--pct', `${v}%`);
    $('slider-vol-val').textContent = `${v}%`;
    post({ cmd: 'setVolume', value: v });
  });

  function applyHwLive(kind, val) {
    const v = Math.max(0, Math.min(100, Math.round(Number(val))));
    if (kind === 'brightness' && !ui.draggingBright) {
      sb.value = String(v);
      sb.style.setProperty('--pct', `${v}%`);
      $('slider-bright-val').textContent = `${v}%`;
      if (ui.lastData) ui.lastData.brightness = v;
    } else if (kind === 'volume' && !ui.draggingVol) {
      sv.value = String(v);
      sv.style.setProperty('--pct', `${v}%`);
      $('slider-vol-val').textContent = `${v}%`;
      if (ui.lastData) ui.lastData.volume = v;
    }
  }

  $('toggle-corner-left').addEventListener('click', () => {
    post({ cmd: 'setCornerLeftMinimize', value: !(ui.lastData && ui.lastData.cornerLeftMinimize) });
  });
  $('toggle-corner-right').addEventListener('click', () => {
    post({ cmd: 'setCornerRightClose', value: !(ui.lastData && ui.lastData.cornerRightClose) });
  });

  $('toggle-camera-hints').addEventListener('click', () => {
    post({ cmd: 'setCameraHints', value: !(ui.lastData && ui.lastData.cameraHints) });
  });
  let camPreviewTimer = null;
  document.querySelectorAll('[data-cam-preview]').forEach((btn) => {
    btn.addEventListener('click', () => {
      document.querySelectorAll('[data-cam-preview]').forEach((b) => {
        b.setAttribute('aria-pressed', String(b === btn));
      });
      post({ cmd: 'previewCameraHint', value: btn.dataset.camPreview });
      clearTimeout(camPreviewTimer);
      camPreviewTimer = setTimeout(() => {
        document.querySelectorAll('[data-cam-preview]').forEach((b) => b.setAttribute('aria-pressed', 'false'));
      }, 3600);
    });
  });

  function mapCodeToWinVk(code) {
    if (/^Key([A-Z])$/.test(code)) return code.charCodeAt(3);
    if (/^Digit([0-9])$/.test(code)) return code.charCodeAt(5);
    const fm = /^F(\d{1,2})$/.exec(code);
    if (fm) { const n = Number(fm[1]); if (n >= 1 && n <= 24) return 0x6F + n; }
    const tbl = {
      Space: 0x20, Tab: 0x09, Enter: 0x0D, Backspace: 0x08, Delete: 0x2E, Insert: 0x2D,
      Home: 0x24, End: 0x23, PageUp: 0x21, PageDown: 0x22,
      ArrowUp: 0x26, ArrowDown: 0x28, ArrowLeft: 0x25, ArrowRight: 0x27, Pause: 0x13,
      Backquote: 0xC0, Minus: 0xBD, Equal: 0xBB, BracketLeft: 0xDB, BracketRight: 0xDD,
      Backslash: 0xDC, Semicolon: 0xBA, Quote: 0xDE, Comma: 0xBC, Period: 0xBE, Slash: 0xBF
    };
    return tbl[code] || 0;
  }

  $('btn-hotkey-capture').addEventListener('click', () => {
    if (ui.recordingHotkey) {
      stopHotkeyRecord(true);
      return;
    }
    ui.recordingHotkey = true;
    post({ cmd: 'beginHotkeyRecord' });
    const b = $('btn-hotkey-capture');
    const h = $('hint-hotkey-status');
    b.textContent = t('oled.pressKeys');
    b.classList.add('is-recording');
    if (h) {
      h.textContent = t('oled.escCancel');
      h.classList.remove('is-error');
      h.hidden = false;
    }
  });
  $('btn-hotkey-capture').addEventListener('blur', () => {
    if (ui.recordingHotkey) stopHotkeyRecord(true);
  });
  window.addEventListener('keydown', (e) => {
    if (!ui.recordingHotkey) return;
    e.preventDefault();
    e.stopPropagation();
    if (e.key === 'Escape' && !e.ctrlKey && !e.altKey && !e.shiftKey && !e.metaKey) {
      stopHotkeyRecord(true);
      return;
    }
    if (['Control', 'Alt', 'Shift', 'Meta'].includes(e.key)) return;
    const mods = (e.ctrlKey ? 2 : 0) | (e.altKey ? 1 : 0) | (e.shiftKey ? 4 : 0) | (e.metaKey ? 8 : 0);
    const vk = mapCodeToWinVk(e.code);
    if (!mods) {
      const h = $('hint-hotkey-status');
      if (h) {
        h.textContent = t('oled.needMod');
        h.classList.add('is-error');
        h.hidden = false;
      }
      return;
    }
    if (!vk) return;
    ui.recordingHotkey = false;
    $('btn-hotkey-capture').classList.remove('is-recording');
    post({ cmd: 'setQuickBlankHotkey', mods, vk });
  }, true);
  $('btn-hotkey-reset').addEventListener('click', () => {
    stopHotkeyRecord(false);
    post({ cmd: 'setQuickBlankHotkey', mods: 3, vk: 76 });
  });
  $('btn-hotkey-clear').addEventListener('click', () => {
    stopHotkeyRecord(false);
    post({ cmd: 'setQuickBlankHotkey', mods: 0, vk: 0 });
  });
  $('btn-trigger-blank').addEventListener('click', () => {
    stopHotkeyRecord(true);
    post({ cmd: 'triggerQuickBlank' });
  });

  $('btn-toggle-fnkeys').addEventListener('click', () => {
    closeAllFnKeyMenus();
    const cur = ui.lastData ? (ui.lastData.fnKeysEnabled !== false) : true;
    post({ cmd: 'setFnKeysEnabled', value: !cur });
  });
  document.querySelectorAll('[data-fnkey-trigger]').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      const k = btn.dataset.fnkeyTrigger;
      const menu = $(`menu-fnkey-${k}`);
      const card = btn.closest('.fnkey-card');
      const willOpen = menu && menu.hidden;
      closeAllFnKeyMenus();
      if (willOpen && menu) {
        menu.hidden = false;
        btn.setAttribute('aria-expanded', 'true');
        if (card) card.classList.add('is-open');
      }
    });
  });
  document.querySelectorAll('.fnkey-opt').forEach((opt) => {
    opt.addEventListener('click', (e) => {
      e.stopPropagation();
      closeAllFnKeyMenus();
      post({ cmd: 'setFnKeyAction', key: opt.dataset.fnkey, value: opt.dataset.fnval });
    });
  });

  document.querySelectorAll('[data-theme-pref]').forEach((btn) => {
    btn.addEventListener('click', () => {
      setOlivePrevTheme(null);
      post({ cmd: 'setThemePref', value: btn.dataset.themePref });
    });
  });
  const trayModeIconBtn = $('tray-mode-icon');
  const trayModeTempBtn = $('tray-mode-temp');
  if (trayModeIconBtn) trayModeIconBtn.addEventListener('click', () => post({ cmd: 'setTrayIconMode', value: 'icon' }));
  if (trayModeTempBtn) trayModeTempBtn.addEventListener('click', () => post({ cmd: 'setTrayIconMode', value: 'temp' }));
  $('tray-color-auto').addEventListener('click', () => {
    if (ui.lastData && ui.lastData.trayIconMode === 'icon') return;
    post({ cmd: 'setTrayColorAuto', value: true });
  });
  $('swatch-custom-wrap').addEventListener('click', () => {
    if (ui.lastData && ui.lastData.trayIconMode === 'icon') return;
    post({ cmd: 'openColorWheel' });
  });
  $('toggle-color-by-temp').addEventListener('click', () => {
    if (ui.lastData && ui.lastData.trayIconMode === 'icon') return;
    post({ cmd: 'setColorByTemp', value: !(ui.lastData && ui.lastData.colorByTemp) });
  });
  $('btn-open-startup').addEventListener('click', () => {
    post({ cmd: 'openStartupFolder' });
  });
  $('toggle-power-toast').addEventListener('click', () => {
    post({ cmd: 'setPowerToast', value: !(ui.lastData && ui.lastData.powerToastEnabled) });
  });
  $('btn-reset-minmax').addEventListener('click', () => {
    post({ cmd: 'resetMinMax' });
    const btn = $('btn-reset-minmax');
    btn.textContent = t('sys.resetDone');
    clearTimeout(ui.resetTimer);
    ui.resetTimer = setTimeout(() => { btn.textContent = t('sys.resetMinMax'); }, 1200);
  });

  /* HONOR WMI Hardware Authorization & EC Battery Guard Controls */
  const authFansBtn = $('btn-authorize-fans');
  if (authFansBtn) authFansBtn.addEventListener('click', () => post({ cmd: 'authorizeHardware' }));
  const authBatBtn = $('btn-authorize-battery');
  if (authBatBtn) authBatBtn.addEventListener('click', () => post({ cmd: 'authorizeHardware' }));
  const toggleHwAuthBtn = $('btn-toggle-hw-auth');
  if (toggleHwAuthBtn) {
    toggleHwAuthBtn.addEventListener('click', () => {
      const authed = !!(ui.lastData && ui.lastData.hwWmiAuthorized);
      post({ cmd: authed ? 'revokeHardware' : 'authorizeHardware' });
    });
  }
  const batModeTrigger = $('btn-bat-mode');
  if (batModeTrigger) {
    batModeTrigger.addEventListener('click', (e) => {
      e.stopPropagation();
      if (!ui.lastData || !ui.lastData.hwWmiAuthorized) return;
      const m = $('menu-bat-mode');
      const r = $('row-battery-mode');
      const willOpen = m && m.hidden;
      closeBatModeMenu();
      if (willOpen && m) {
        m.hidden = false;
        batModeTrigger.setAttribute('aria-expanded', 'true');
        if (r) r.classList.add('is-open');
      }
    });
  }
  document.querySelectorAll('.bat-mode-opt[data-bat-mode]').forEach((btn) => {
    btn.addEventListener('click', (e) => {
      e.stopPropagation();
      if (!ui.lastData || !ui.lastData.hwWmiAuthorized) return;
      closeBatModeMenu();
      post({ cmd: 'setBatteryGuardMode', value: btn.dataset.batMode });
    });
  });
  const chargeOnceBtn = $('btn-charge-once');
  if (chargeOnceBtn) {
    chargeOnceBtn.addEventListener('click', () => {
      if (!ui.lastData || !ui.lastData.hwWmiAuthorized) return;
      post({ cmd: 'setBatteryChargeOnce', value: !ui.lastData.batteryChargeOnce });
    });
  }

  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.addEventListener('message', (e) => {
      const msg = e.data;
      if (!msg) return;
      if (msg.type === 'hw') applyHwLive(msg.kind, msg.value);
      else if (msg.type === 'state') applySnapshot(msg);
      else if (msg.type === 'navigate' && msg.page) setPage(msg.page);
    });
  }

  post({ cmd: 'ready' });
})();
</script>"""

main_script = main_script.replace("__I18N_DICT__", i18n_js)

GENERATED_NOTICE = """<!--
  SPDX-License-Identifier: MIT
  EchoTurboX Production UI (auto-generated from docs/prototype/turbox-ui-baseline.html)
  Copyright (c) 2026 echoextension
  Third-party embedded assets (see THIRD_PARTY_NOTICES.md for full licenses):
  - Fluent UI System Icons: Copyright (c) 2020 Microsoft Corporation (MIT)
  - Outfit Font Subsets: Copyright (c) 2021 The Outfit Project Authors (SIL OFL 1.1)
  - Lucide Icons (.nav-ico-mica): Copyright (c) Lucide Contributors (ISC)
-->"""

main_doc = f"""<!DOCTYPE html>
{GENERATED_NOTICE}
<html lang="zh-CN" data-theme="light" data-skin="winter" data-style="mica" data-page="overview" data-supply="ac" data-mode="balance">
{main_head}
<body>
{svgs_html}
{win_html}
{main_script}
</body>
</html>
"""
OUT_MAIN.write_text(main_doc, encoding="utf-8")

# ─────────────────────────── 2. ui/flyout.html ───────────────────────────
flyout_override_css = """
  /* Production Native Win32 Flyout Host Overrides */
  html, body {
    background: var(--flyout-bg);
    overflow: hidden;
  }
  .tray-flyout {
    position: fixed !important;
    inset: 0 !important;
    right: auto !important;
    bottom: auto !important;
    width: 100vw !important;
    height: 100vh !important;
    min-height: 100vh !important;
    max-width: none !important;
    max-height: none !important;
    border-radius: 0 !important;
    border: 0 !important;
    box-shadow: none !important;
    opacity: 1 !important;
    transform: none !important;
    pointer-events: auto !important;
    transition: none !important;
  }
  .flyout-power-btn {
    cursor: default !important;
    pointer-events: none !important;
  }
  .flyout-power-btn:hover {
    background: transparent !important;
  }
  .flyout-sliders-shell {
    transition: none !important;
  }
"""

flyout_head = head_html.replace("</style>", flyout_override_css + "\n</style>")
flyout_html_open = fly_html.replace('class="tray-flyout"', 'class="tray-flyout is-open"').replace('aria-hidden="true"', 'aria-hidden="false"')

flyout_script = r"""<script>
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const root = document.documentElement;
  let lastData = null;
  let draggingWarm = false;
  let draggingTint = false;

  const warmKelvin = (v) => {
    const clamped = Math.max(1, Math.min(100, Math.round(v)));
    const mired = (1000000 / 6500) + (clamped / 100) * ((1000000 / 4000) - (1000000 / 6500));
    return Math.round((1000000 / mired) / 10) * 10;
  };

__I18N_DICT__

  const UI_STYLE_KEY = 'echoturbox.uiStyle';
  const LANG_KEY     = 'echoturbox.lang';
  const MODE_ICONS   = { eco: '#i-ft-eco', balance: '#i-ft-balance', perf: '#i-ft-perf', paused: '#i-ft-paused' };
  let curLang = 'zh-CN';
  const t = (key, vars) => {
    const dict = I18N[curLang] || I18N['zh-CN'];
    let s = (dict[key] !== undefined) ? dict[key] : ((I18N['zh-CN'][key] !== undefined) ? I18N['zh-CN'][key] : key);
    if (vars) {
      for (const [k, v] of Object.entries(vars)) s = s.replace(`{${k}}`, String(v));
    }
    return s;
  };
  const modeLabel = (m) => t(`mode.${m || 'balance'}`);

  function closeFlyoutModeMenu() {
    const m = $('flyout-mode-menu');
    const b = $('flyout-mode-btn');
    if (m) m.hidden = true;
    if (b) b.setAttribute('aria-expanded', 'false');
  }

  function applyLanguage(lang) {
    const next = (lang === 'en') ? 'en' : 'zh-CN';
    curLang = next;
    root.lang = next;
    document.querySelectorAll('[data-i18n]').forEach((el) => {
      el.textContent = t(el.dataset.i18n);
    });
    document.querySelectorAll('[data-i18n-title]').forEach((el) => {
      el.title = t(el.dataset.i18nTitle);
    });
    document.querySelectorAll('[data-i18n-aria]').forEach((el) => {
      el.setAttribute('aria-label', t(el.dataset.i18nAria));
    });
    if (lastData) {
      applySnapshot(lastData);
    }
  }

  function syncUiStyle() {
    let st = 'mica';
    try {
      const v = window.localStorage.getItem(UI_STYLE_KEY);
      if (v === 'art14' || v === 'mica') st = v;
    } catch (_) {}
    root.dataset.style = st;
  }
  syncUiStyle();
  try {
    const savedLang = window.localStorage.getItem(LANG_KEY);
    if (savedLang === 'en' || savedLang === 'zh-CN') applyLanguage(savedLang);
  } catch (_) {}
  window.addEventListener('storage', (e) => {
    if (!e.key || e.key === UI_STYLE_KEY) syncUiStyle();
    if (!e.key || e.key === LANG_KEY) {
      try {
        const v = window.localStorage.getItem(LANG_KEY);
        if (v === 'en' || v === 'zh-CN') applyLanguage(v);
      } catch (_) {}
    }
  });

  const post = (payload) => {
    try {
      if (window.chrome && window.chrome.webview) {
        window.chrome.webview.postMessage(payload);
      }
    } catch (_) {}
  };

  function renderWarmSliderStrength(v, isWarm) {
    const clamped = Math.max(1, Math.min(100, Math.round(v)));
    const k = warmKelvin(clamped);
    const fillRatio = (clamped - 1) / 99;
    const capWarm = $('cap-warm-strength');
    if (capWarm) {
      capWarm.style.setProperty('--pos-ratio', fillRatio.toFixed(6));
      capWarm.setAttribute('aria-valuenow', String(clamped));
      capWarm.setAttribute('aria-valuetext', `${clamped}% · ${k}K`);
      capWarm.tabIndex = isWarm ? 0 : -1;
    }
    const valWarm = $('cap-warm-val');
    if (valWarm) valWarm.textContent = `${clamped}% · ${k}K`;
    if (isWarm) {
      const wlbl = $('flyout-warm-label');
      if (wlbl) wlbl.textContent = t('fly.warmActive', { pct: clamped });
    }
  }

  function renderWarmSliderTint(tv, isWarm) {
    const clamped = Math.max(-20, Math.min(20, Math.round(tv)));
    const tintRatio = (clamped + 20) / 40;
    const tintTxt = (clamped === 0) ? t('warm.tintStd') : (clamped < 0 ? t('warm.tintRose', { n: Math.abs(clamped) }) : t('warm.tintGreen', { n: clamped }));
    const capTint = $('cap-warm-tint');
    if (capTint) {
      capTint.style.setProperty('--pos-ratio', tintRatio.toFixed(6));
      capTint.setAttribute('aria-valuenow', String(clamped));
      capTint.setAttribute('aria-valuetext', tintTxt);
      capTint.title = t('fly.warmTintTip');
      capTint.tabIndex = isWarm ? 0 : -1;
    }
    const valTint = $('cap-tint-val');
    if (valTint) {
      valTint.textContent = tintTxt;
      valTint.classList.toggle('is-offset', clamped !== 0);
      valTint.disabled = !isWarm;
      valTint.title = t('warm.tintResetTitle');
    }
    const tintSeg = $('cap-tint-seg');
    if (tintSeg) {
      if (clamped < 0) {
        const delta = (0.5 - tintRatio).toFixed(6);
        tintSeg.className = 'cap-tint-seg is-rose';
        tintSeg.style.left = `calc(6px + (100% - 12px) * ${tintRatio.toFixed(6)})`;
        tintSeg.style.width = `calc((100% - 12px) * ${delta})`;
      } else if (clamped > 0) {
        const delta = (tintRatio - 0.5).toFixed(6);
        tintSeg.className = 'cap-tint-seg is-green';
        tintSeg.style.left = '50%';
        tintSeg.style.width = `calc((100% - 12px) * ${delta})`;
      } else {
        tintSeg.className = 'cap-tint-seg';
        tintSeg.style.left = '50%';
        tintSeg.style.width = '0%';
      }
    }
  }

  function applySnapshot(d) {
    if (!d) return;
    lastData = d;
    if ((d.lang === 'en' || d.lang === 'zh-CN') && d.lang !== curLang) {
      applyLanguage(d.lang);
      try { window.localStorage.setItem(LANG_KEY, d.lang); } catch (_) {}
    }
    if (d.uiStyle === 'art14' || d.uiStyle === 'mica') {
      root.dataset.style = d.uiStyle;
      try { window.localStorage.setItem(UI_STYLE_KEY, d.uiStyle); } catch (_) {}
    } else {
      syncUiStyle();
    }
    const mode = d.activeMode || 'balance';
    const isAc = !d.onBattery;
    const theme = d.theme || 'light';

    root.dataset.theme  = theme;
    root.dataset.skin   = d.skin || 'winter';
    root.dataset.supply = isAc ? 'ac' : 'dc';
    root.dataset.mode   = mode;

    $('flyout-temp').textContent  = d.pkgTempValid ? Number(d.pkgTemp).toFixed(1) : '--';
    $('flyout-power').textContent = d.heroPowerValid ? Number(d.heroPowerW).toFixed(2) : '--';

    const flyModeBtn = $('flyout-mode-btn');
    if (flyModeBtn) {
      flyModeBtn.dataset.mode = mode;
      const flyModeIco = $('flyout-mode-icon');
      if (flyModeIco) flyModeIco.setAttribute('href', MODE_ICONS[mode] || '#i-ft-balance');
      const flyModeLbl = $('flyout-mode-label');
      if (flyModeLbl) flyModeLbl.textContent = modeLabel(mode);
    }
    document.querySelectorAll('[data-flyout-mode]').forEach((opt) => {
      opt.setAttribute('aria-pressed', String(opt.dataset.flyoutMode === mode));
    });

    const flyHdr = $('flyout-hdr-btn');
    if (flyHdr) {
      const hdrSup = !!d.hdrSupported;
      const hdrOn  = hdrSup && !!d.hdrEnabled;
      flyHdr.hidden = !hdrSup;
      flyHdr.setAttribute('aria-pressed', String(hdrOn));
      const tip = hdrOn ? t('fly.hdrToOff') : t('fly.hdrToOn');
      flyHdr.title = tip;
      flyHdr.setAttribute('aria-label', tip);
      const lbl = $('flyout-hdr-label');
      if (lbl) lbl.textContent = 'HDR';
    }

    const warmOn   = !!d.warmEnabled;
    const warmPct  = Math.max(1, Math.min(100, Math.round(Number(d.warmStrength ?? 30))));
    const warmTint = Math.max(-20, Math.min(20, Math.round(Number(d.warmTint ?? 0))));
    const flyWarm  = $('flyout-warm-btn');
    if (flyWarm) {
      flyWarm.setAttribute('aria-pressed', String(warmOn));
      const wtip = warmOn ? t('fly.warmToOff', { pct: warmPct }) : t('fly.warmToOn');
      flyWarm.title = wtip;
      flyWarm.setAttribute('aria-label', wtip);
      const wlbl = $('flyout-warm-label');
      if (wlbl && !draggingWarm) wlbl.textContent = warmOn ? t('fly.warmActive', { pct: warmPct }) : t('fly.warm');
    }
    const shell = $('flyout-sliders-shell');
    if (shell) {
      shell.classList.toggle('is-expanded', warmOn);
      shell.setAttribute('aria-hidden', String(!warmOn));
    }
    if (!draggingWarm) renderWarmSliderStrength(warmPct, warmOn);
    if (!draggingTint) renderWarmSliderTint(warmTint, warmOn);

    const clusters = d.clusters || [];
    for (let idx = 0; idx < 3; idx++) {
      const c = clusters[idx];
      if (!c) continue;
      const pct = c.loadValid ? Math.round(Number(c.loadPct || 0)) : 0;
      $(`flyout-c${idx}`).textContent = c.loadValid ? `${pct}%` : '--';
      $(`flyout-b${idx}`).style.width = `${Math.min(100, Math.max(4, pct))}%`;
    }
  }

  const flyModeBtnEl = $('flyout-mode-btn');
  if (flyModeBtnEl) {
    flyModeBtnEl.addEventListener('click', (e) => {
      e.stopPropagation();
      const menu = $('flyout-mode-menu');
      const willOpen = menu && menu.hidden;
      closeFlyoutModeMenu();
      if (willOpen && menu) {
        menu.hidden = false;
        flyModeBtnEl.setAttribute('aria-expanded', 'true');
      }
    });
  }
  document.querySelectorAll('[data-flyout-mode]').forEach((opt) => {
    opt.addEventListener('click', (e) => {
      e.stopPropagation();
      closeFlyoutModeMenu();
      post({ cmd: 'setMode', value: opt.dataset.flyoutMode });
    });
  });
  document.addEventListener('pointerdown', (e) => {
    if (!e.target.closest('.flyout-mode-picker')) closeFlyoutModeMenu();
  }, true);
  window.addEventListener('blur', closeFlyoutModeMenu);
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) closeFlyoutModeMenu();
  });

  $('flyout-open-btn').addEventListener('click', () => {
    closeFlyoutModeMenu();
    post({ cmd: 'openMainWindow' });
  });
  $('flyout-blank-btn').addEventListener('click', () => {
    closeFlyoutModeMenu();
    post({ cmd: 'triggerQuickBlank' });
  });
  $('flyout-hdr-btn').addEventListener('click', () => {
    if (!lastData || !lastData.hdrSupported) return;
    post({ cmd: 'setHdrEnabled', value: !lastData.hdrEnabled });
  });
  const flyWarmBtnEl = $('flyout-warm-btn');
  if (flyWarmBtnEl) {
    flyWarmBtnEl.addEventListener('click', () => {
      post({ cmd: 'setWarmEnabled', value: !(lastData && lastData.warmEnabled) });
    });
  }

  function bindFlyoutCapsuleSlider(el, min, max, setDragging, onChange) {
    if (!el) return;
    let dragging = false;
    const isWarmReady = () => !!(lastData && lastData.warmEnabled);
    const updateFromX = (clientX) => {
      if (!isWarmReady()) return;
      const rc = el.getBoundingClientRect();
      const usable = rc.width - 12;
      if (usable <= 0) return;
      const ratio = Math.max(0, Math.min(1, (clientX - (rc.left + 6)) / usable));
      onChange(Math.round(min + ratio * (max - min)));
    };
    el.addEventListener('pointerdown', (e) => {
      if (!isWarmReady() || e.button !== 0) return;
      if (e.target && e.target.closest && e.target.closest('.cap-reset-btn')) return;
      dragging = true;
      setDragging(true);
      el.classList.add('is-dragging');
      try { el.setPointerCapture(e.pointerId); } catch (_) {}
      updateFromX(e.clientX);
    });
    el.addEventListener('pointermove', (e) => {
      if (!dragging) return;
      updateFromX(e.clientX);
    });
    const endDrag = (e) => {
      if (!dragging) return;
      dragging = false;
      setDragging(false);
      el.classList.remove('is-dragging');
      try {
        if (el.hasPointerCapture && el.hasPointerCapture(e.pointerId)) {
          el.releasePointerCapture(e.pointerId);
        }
      } catch (_) {}
    };
    el.addEventListener('pointerup', endDrag);
    el.addEventListener('pointercancel', endDrag);
    el.addEventListener('keydown', (e) => {
      if (!isWarmReady()) return;
      const step = e.shiftKey ? 5 : 1;
      const cur = Number(el.getAttribute('aria-valuenow')) || 0;
      if (e.key === 'ArrowRight' || e.key === 'ArrowUp') { e.preventDefault(); onChange(Math.min(max, cur + step)); }
      else if (e.key === 'ArrowLeft' || e.key === 'ArrowDown') { e.preventDefault(); onChange(Math.max(min, cur - step)); }
      else if (e.key === 'Home') { e.preventDefault(); onChange(min); }
      else if (e.key === 'End') { e.preventDefault(); onChange(max); }
    });
  }

  bindFlyoutCapsuleSlider(
    $('cap-warm-strength'), 1, 100,
    (flag) => { draggingWarm = flag; },
    (v) => {
      if (lastData) lastData.warmStrength = v;
      renderWarmSliderStrength(v, true);
      post({ cmd: 'setWarmStrength', value: v });
    }
  );
  bindFlyoutCapsuleSlider(
    $('cap-warm-tint'), -20, 20,
    (flag) => { draggingTint = flag; },
    (v) => {
      if (lastData) lastData.warmTint = v;
      renderWarmSliderTint(v, true);
      post({ cmd: 'setWarmTint', value: v });
    }
  );

  const resetFlyoutTint = () => {
    if (!(lastData && lastData.warmEnabled)) return;
    lastData.warmTint = 0;
    renderWarmSliderTint(0, true);
    post({ cmd: 'setWarmTint', value: 0 });
  };
  const capTintEl = $('cap-warm-tint');
  if (capTintEl) capTintEl.addEventListener('dblclick', resetFlyoutTint);
  const capTintValBtn = $('cap-tint-val');
  if (capTintValBtn) {
    capTintValBtn.addEventListener('pointerdown', (e) => e.stopPropagation());
    capTintValBtn.addEventListener('click', (e) => {
      e.stopPropagation();
      resetFlyoutTint();
    });
  }
  window.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      const m = $('flyout-mode-menu');
      if (m && !m.hidden) closeFlyoutModeMenu();
      else post({ cmd: 'hideFlyout' });
    }
  });

  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.addEventListener('message', (e) => {
      if (e.data && e.data.type === 'state') applySnapshot(e.data);
    });
  }

  post({ cmd: 'ready' });
})();
</script>"""
flyout_script = flyout_script.replace("__I18N_DICT__", i18n_js)

flyout_doc = f"""<!DOCTYPE html>
{GENERATED_NOTICE}
<html lang="zh-CN" data-theme="light" data-skin="winter" data-style="mica" data-supply="ac" data-mode="balance">
{flyout_head}
<body>
{svgs_html}
{flyout_html_open}
{flyout_script}
</body>
</html>
"""
OUT_FLYOUT.write_text(flyout_doc, encoding="utf-8")
print(f"Generated ui/main.html ({len(main_doc)} chars) & ui/flyout.html ({len(flyout_doc)} chars) OK")
