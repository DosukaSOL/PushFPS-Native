// SPDX-License-Identifier: GPL-3.0-or-later
// PushFPS Native's website: the frame generation illustration and the Native HDR curve. Nothing is
// loaded from anywhere else and nothing is stored.
(function () {
  "use strict";
  const reduce = window.matchMedia("(prefers-reduced-motion: reduce)").matches;

  // ---- Illustration: a game at 30 FPS, with 1 to 3 frames made between its frames ----
  const canvas = document.getElementById("scene");
  const ticks = document.getElementById("ticks");
  const rate = document.getElementById("rate");
  const buttons = document.querySelectorAll("#fg-seg button");
  let multiplier = 2;
  const GAME_FPS = 30;

  function scene(ctx, w, h, t) {
    // Sky and two layers of hills moving at different speeds, a road, and a bright car.
    const sky = ctx.createLinearGradient(0, 0, 0, h);
    sky.addColorStop(0, "#151a24");
    sky.addColorStop(1, "#0b0d11");
    ctx.fillStyle = sky;
    ctx.fillRect(0, 0, w, h);
    ctx.fillStyle = "#e9edf2";
    for (let i = 0; i < 26; i++) {
      const x = ((i * 97.3 - t * 8) % w + w) % w, y = (i * 53.1) % (h * 0.45);
      ctx.globalAlpha = 0.25 + (i % 5) * 0.12;
      ctx.fillRect(x, y, 2, 2);
    }
    ctx.globalAlpha = 1;
    const hills = (speed, base, amp, colour) => {
      ctx.fillStyle = colour;
      ctx.beginPath();
      ctx.moveTo(0, h);
      for (let x = 0; x <= w; x += 8) {
        const u = x + t * speed;
        ctx.lineTo(x, base - Math.sin(u * 0.012) * amp - Math.sin(u * 0.031 + 1.3) * amp * 0.45);
      }
      ctx.lineTo(w, h);
      ctx.fill();
    };
    hills(30, h * 0.62, 26, "#1b222c");
    hills(90, h * 0.74, 18, "#232b36");
    ctx.fillStyle = "#14171c";
    ctx.fillRect(0, h * 0.8, w, h * 0.2);
    ctx.fillStyle = "#8df237";
    for (let i = -1; i < 12; i++) {
      const x = ((i * 90 - t * 260) % 1080 + 1080) % 1080 - 90;
      ctx.fillRect(x, h * 0.885, 46, 5);
    }
    const cx = w * 0.5 + Math.sin(t * 1.7) * w * 0.32, cy = h * 0.8 - 18 + Math.abs(Math.sin(t * 5.1)) * -6;
    const glow = ctx.createRadialGradient(cx, cy, 2, cx, cy, 70);
    glow.addColorStop(0, "rgba(141,242,55,0.55)");
    glow.addColorStop(1, "rgba(141,242,55,0)");
    ctx.fillStyle = glow;
    ctx.fillRect(cx - 70, cy - 70, 140, 140);
    ctx.fillStyle = "#f2f4f7";
    ctx.beginPath();
    ctx.roundRect ? ctx.roundRect(cx - 34, cy - 14, 68, 24, 8) : ctx.rect(cx - 34, cy - 14, 68, 24);
    ctx.fill();
    ctx.fillStyle = "#8df237";
    ctx.fillRect(cx + 22, cy - 6, 10, 6);
    // A HUD that stands still: drawn the same in every frame.
    ctx.fillStyle = "rgba(242,244,247,0.9)";
    ctx.fillRect(w * 0.5 - 1, h * 0.12, 2, 14);
    ctx.fillRect(w * 0.5 - 7, h * 0.12 + 6, 14, 2);
    ctx.fillStyle = "rgba(242,244,247,0.18)";
    ctx.fillRect(24, h - 34, 160, 10);
    ctx.fillStyle = "#8df237";
    ctx.fillRect(24, h - 34, 118, 10);
  }

  function drawTicks(offset) {
    if (!ticks) return;
    const width = ticks.clientWidth || 600;
    const pxPerSecond = 300;
    const step = 1 / (GAME_FPS * multiplier);
    let html = "";
    const start = Math.floor(offset / step) * step;
    for (let s = start; (s - offset) * pxPerSecond < width + 10; s += step) {
      const k = Math.round(s / step);
      const real = k % multiplier === 0;
      const x = (s - offset) * pxPerSecond;
      html += '<i class="' + (real ? "r" : "m") + '" style="left:' + x.toFixed(1) + 'px"></i>';
    }
    ticks.innerHTML = html;
  }

  function setMultiplier(m) {
    multiplier = m;
    buttons.forEach((b) => b.setAttribute("aria-checked", String(Number(b.dataset.m) === m)));
    if (rate) rate.textContent = GAME_FPS * m + " frames a second shown";
    if (reduce) frame(0);
  }

  function frame(now) {
    if (!canvas) return;
    const ctx = canvas.getContext("2d");
    const t = now / 1000;
    // What is on screen at time t: the game's state at its last frame, or at the last frame made in between.
    const shown = Math.floor(t * GAME_FPS * multiplier) / (GAME_FPS * multiplier);
    scene(ctx, canvas.width, canvas.height, shown);
    drawTicks(t);
  }

  buttons.forEach((b) => b.addEventListener("click", () => setMultiplier(Number(b.dataset.m))));
  setMultiplier(2);
  if (canvas) {
    if (reduce) frame(1200);
    else {
      let visible = true;
      new IntersectionObserver((e) => { visible = e[0].isIntersecting; }).observe(canvas);
      const loop = (now) => { if (visible) frame(now); requestAnimationFrame(loop); };
      requestAnimationFrame(loop);
    }
  }

  // ---- Native HDR: the same curve as src/hdr/HdrReference.h ----
  const svg = document.getElementById("curve");
  const peak = document.getElementById("peak"), paper = document.getElementById("paper"), hl = document.getElementById("hl");
  const NS = "http://www.w3.org/2000/svg";

  function gain(y, s) {
    const ratio = Math.max(s.peak / s.paper, 1);
    const k = 1 - 0.5 * s.highlights - 0.05;
    let w = Math.min(Math.max((y - k) / (1 - k), 0), 1);
    w = w * w * (3 - 2 * w);
    return 1 + (ratio - 1) * w;
  }

  function el(name, attrs, text) {
    const e = document.createElementNS(NS, name);
    for (const k in attrs) e.setAttribute(k, attrs[k]);
    if (text) e.textContent = text;
    return e;
  }

  function drawCurve() {
    if (!svg) return;
    const s = { peak: Number(peak.value), paper: Number(paper.value), highlights: Number(hl.value) };
    document.getElementById("peakOut").textContent = s.peak + " nits";
    document.getElementById("paperOut").textContent = s.paper + " nits";
    document.getElementById("hlOut").textContent = s.highlights.toFixed(2);
    const L = 54, R = 466, T = 14, B = 286;
    const lo = Math.log10(0.5), hi = Math.log10(4000);
    const X = (v) => L + v * (R - L);
    const Y = (nits) => B - (Math.log10(Math.max(nits, 0.5)) - lo) / (hi - lo) * (B - T);
    svg.innerHTML = "";
    for (const n of [1, 10, 100, 1000]) {
      svg.appendChild(el("line", { x1: L, x2: R, y1: Y(n), y2: Y(n), class: "grid" }));
      svg.appendChild(el("text", { x: L - 8, y: Y(n) + 4, "text-anchor": "end", class: "label" }, String(n)));
    }
    svg.appendChild(el("line", { x1: L, x2: R, y1: B, y2: B, class: "axis" }));
    svg.appendChild(el("text", { x: L, y: B + 22, class: "label" }, "black"));
    svg.appendChild(el("text", { x: R, y: B + 22, "text-anchor": "end", class: "label" }, "the game's white"));
    let sdr = "", hdr = "";
    for (let i = 0; i <= 200; i++) {
      const v = i / 200, lin = Math.pow(v, 2.2);
      const nitsSdr = lin * s.paper, nitsHdr = lin * s.paper * gain(Math.min(lin, 1), s);
      sdr += (i ? "L" : "M") + X(v).toFixed(1) + " " + Y(nitsSdr).toFixed(1);
      hdr += (i ? "L" : "M") + X(v).toFixed(1) + " " + Y(Math.min(nitsHdr, s.peak)).toFixed(1);
    }
    svg.appendChild(el("path", { d: sdr, class: "sdr" }));
    svg.appendChild(el("path", { d: hdr, class: "hdrline" }));
    const kneeLin = 1 - 0.5 * s.highlights - 0.05, kneeV = Math.pow(kneeLin, 1 / 2.2);
    svg.appendChild(el("circle", { cx: X(kneeV), cy: Y(kneeLin * s.paper), r: 5, class: "knee" }));
    svg.appendChild(el("text", { x: X(kneeV) - 10, y: Y(kneeLin * s.paper) - 12, "text-anchor": "end", class: "label" }, "knee"));
  }
  [peak, paper, hl].forEach((i) => i && i.addEventListener("input", drawCurve));
  drawCurve();

  // ---- The menu pictures: one screenshot per tab ----
  const menuImg = document.getElementById("menu-img");
  const menuTabs = document.querySelectorAll("#menu-seg button");
  menuTabs.forEach((b) => {
    b.addEventListener("click", () => {
      menuTabs.forEach((o) => o.setAttribute("aria-checked", o === b ? "true" : "false"));
      menuImg.src = "assets/menu-" + b.dataset.shot + ".webp";
      menuImg.alt = b.dataset.alt;
    });
  });
})();
