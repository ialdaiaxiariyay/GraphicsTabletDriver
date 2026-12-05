/* GraphicsTabletDriver - web configuration UI */
'use strict';

const $ = (id) => document.getElementById(id);
const api = async (path, opts) => {
  const res = await fetch(path, Object.assign({ headers: { 'Content-Type': 'application/json' } }, opts || {}));
  const text = await res.text();
  let data = null;
  try { data = text ? JSON.parse(text) : null; } catch (e) { data = { raw: text }; }
  return { ok: res.ok, status: res.status, data };
};

let config = null;
let status = null;
let monitors = [];
let dirty = false;
let deviceListLoaded = 0;

/* ------------------------------------------------------------------ utils */
function toast(msg, kind) {
  const t = $('toast');
  t.textContent = msg;
  t.className = 'toast show ' + (kind || '');
  clearTimeout(t._timer);
  t._timer = setTimeout(() => { t.className = 'toast ' + (kind || ''); }, 2600);
}

function markDirty() {
  dirty = true;
  $('saveInfo').textContent = t('配置已修改，尚未保存');
  $('saveInfo').className = 'saveinfo dirty';
}

function markClean() {
  dirty = false;
  $('saveInfo').textContent = t('配置已同步');
  $('saveInfo').className = 'saveinfo';
}

const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
const num = (v, d) => (isFinite(parseFloat(v)) ? parseFloat(v) : d);

/* ------------------------------------------------------------------ tabs */
document.querySelectorAll('.tab').forEach((btn) => {
  btn.addEventListener('click', () => {
    document.querySelectorAll('.tab').forEach((b) => b.classList.remove('active'));
    document.querySelectorAll('.panel').forEach((p) => p.classList.remove('active'));
    btn.classList.add('active');
    $('tab-' + btn.dataset.tab).classList.add('active');
    if (btn.dataset.tab === 'mapping') { loadMonitors().then(drawMap); }
    if (btn.dataset.tab === 'debug') { loadDevices(); renderCaps(); loadInjected(); }
    if (btn.dataset.tab === 'pressure') { drawCurve(); }
  });
});

/* ------------------------------------------------------------------ load */
async function loadConfig() {
  const r = await api('/api/config');
  if (!r.ok) { toast(t('读取配置失败'), 'err'); return; }
  config = r.data;
  if (!config.buttons) config.buttons = [];
  syncForm();
  markClean();
}

async function loadMonitors() {
  const r = await api('/api/monitors');
  if (r.ok && r.data) {
    monitors = r.data.monitors || [];
    const sel = $('mapMonitor');
    const cur = config && config.mapping ? config.mapping.monitor : 'all';
    sel.innerHTML = '';
    const all = document.createElement('option');
    all.value = 'all';
    all.textContent = t('所有显示器 / 整个桌面');
    sel.appendChild(all);
    monitors.forEach((m) => {
      const o = document.createElement('option');
      o.value = String(m.index);
      o.textContent = tf('显示器 {0} · {1}×{2}{3}', m.index + 1, m.width, m.height, m.primary ? t('（主屏）') : '');
      sel.appendChild(o);
    });
    sel.value = cur;
    updateMonitorInfo();
  }
}

function updateMonitorInfo() {
  if (!config) return;
  const v = config.mapping.monitor;
  let info = '';
  if (v === 'all') {
    info = monitors.length ? tf('{0} 个显示器', monitors.length) : '';
  } else {
    const m = monitors[Number(v)];
    if (m) info = `${m.width}×${m.height} @ ${m.left},${m.top}`;
  }
  $('mapMonitorInfo').textContent = info;
}

/* ------------------------------------------------------------------ status */
async function pollStatus() {
  try {
    const r = await api('/api/status');
    if (!r.ok || !r.data) return;
    status = r.data;
    renderStatus();
  } catch (e) { /* server restarting */ }
}

function renderStatus() {
  if (!status) return;
  const d = status.driver || {};
  const st = d.state || {};
  const caps = d.caps || {};

  $('version').textContent = 'v' + (status.version || '');
  const box = $('connBox');
  box.classList.toggle('on', !!d.connected);
  $('connText').textContent = d.connected ? t('已连接') : t('未连接');
  $('connSub').textContent = d.connected
    ? (d.product || t('HID 数位板'))
    : (d.lastError || t('等待数位板…'));

  $('ovProduct').textContent = d.product || '—';
  $('ovVidPid').textContent = d.connected
    ? `VID ${hex4(d.vid)}  PID ${hex4(d.pid)}` : '—';
  $('ovRate').textContent = d.connected ? `${(d.rate || 0).toFixed(0)} Hz` : '—';
  $('ovPackets').textContent = d.packets != null ? d.packets : '—';
  $('ovBackend').textContent = d.backend === 'pen' ? t('合成画笔 (Windows Ink)') : t('鼠标事件');
  $('ovRange').textContent = caps.hasX ? `X ${caps.xMin}…${caps.xMax} · Y ${caps.yMin}…${caps.yMax}` : '—';
  $('ovPressureRange').textContent = caps.hasPressure ? `${caps.pressureMin}…${caps.pressureMax}` : t('不支持 / 未检测到');
  $('ovReport').textContent = d.lastReport || '—';

  const p = st.pressure || 0;
  const pmax = caps.pressureMax || 4095;
  $('pressureBar').style.width = clamp((p / pmax) * 100, 0, 100) + '%';
  $('pressureVal').textContent = p;
  $('coordVal').textContent = st.have ? `${st.x}, ${st.y}` : '—';

  const btnBox = $('buttonVal');
  const n = caps.buttonCount || 0;
  btnBox.innerHTML = '';
  for (let i = 1; i <= Math.max(n, 4); i++) {
    const c = document.createElement('span');
    c.className = 'chip' + ((st.buttons & (1 << (i - 1))) ? ' on' : '');
    c.textContent = i;
    btnBox.appendChild(c);
  }

  if (!live && st.have) drawPadLive(st, caps);
  $('rawReport').textContent = d.lastReport || '—';
}

function hex4(v) { return ('0000' + (v || 0).toString(16).toUpperCase()).slice(-4); }

/* ------------------------------------------------------------------ pad */
// Raw samples (0..xMax / 0..pressureMax) so a change of the device range does
// not distort the already captured stroke.
const padRaw = [];
const PAD_MAX_POINTS = 1500;

function padCaps() {
  const caps = (status && status.driver && status.driver.caps) || {};
  return {
    xMax: caps.xMax || 32767,
    yMax: caps.yMax || 32767,
    pMin: caps.pressureMin || 0,
    pMax: caps.pressureMax || 16383,
  };
}

function pushPadPoint(s) {
  const caps = padCaps();
  padRaw.push({
    x: clamp(s.x / caps.xMax, 0, 1),
    y: clamp(s.y / caps.yMax, 0, 1),
    p: clamp(s.pressure / caps.pMax, 0, 1),
  });
  if (padRaw.length > PAD_MAX_POINTS) padRaw.splice(0, padRaw.length - PAD_MAX_POINTS);
}

function drawPadLive(st, caps) {
  const cv = $('pad');
  const ctx = cv.getContext('2d');
  const w = cv.width, h = cv.height;
  const c = padCaps();

  ctx.clearRect(0, 0, w, h);
  ctx.lineWidth = 1;
  ctx.strokeStyle = 'rgba(70,90,115,.35)';
  for (let i = 1; i < 6; i++) {
    ctx.beginPath(); ctx.moveTo((w / 6) * i, 0); ctx.lineTo((w / 6) * i, h); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(0, (h / 6) * i); ctx.lineTo(w, (h / 6) * i); ctx.stroke();
  }

  ctx.lineCap = 'round';
  ctx.lineJoin = 'round';
  for (let i = 1; i < padRaw.length; i++) {
    const a = padRaw[i - 1], b = padRaw[i];
    ctx.beginPath();
    ctx.moveTo(a.x * w, a.y * h);
    ctx.lineTo(b.x * w, b.y * h);
    ctx.strokeStyle = 'rgba(56,189,248,' + (0.25 + 0.75 * b.p).toFixed(3) + ')';
    ctx.lineWidth = 0.6 + 5 * b.p;
    ctx.stroke();
  }

  if (st && st.inRange) {
    const pr = clamp(st.pressure / c.pMax, 0, 1);
    ctx.beginPath();
    ctx.arc(clamp(st.x / c.xMax, 0, 1) * w, clamp(st.y / c.yMax, 0, 1) * h, 3 + 8 * pr, 0, Math.PI * 2);
    ctx.fillStyle = st.tip ? 'rgba(56,189,248,.85)' : 'rgba(148,163,184,.5)';
    ctx.fill();
  }
}

/* ------------------------------------------------------- live event stream */
// The pen runs at 250-340 Hz; polling /api/status would add hundreds of ms of
// latency, so the server pushes every sample over SSE and the canvas is drawn
// on requestAnimationFrame.
let live = null;
let liveDrawnSeq = 0;

function updateMeters(s) {
  const caps = padCaps();
  const pct = clamp((s.pressure / caps.pMax) * 100, 0, 100);
  $('pressureBar').style.width = pct.toFixed(1) + '%';
  $('pressureVal').textContent = s.pressure;
  $('coordVal').textContent = `${s.x}, ${s.y}`;

  const box = $('buttonVal');
  if (box.childElementCount) {
    const bits = s.buttons | 0;
    for (let i = 0; i < box.childElementCount; i++) {
      box.children[i].classList.toggle('on', (bits & (1 << i)) !== 0);
    }
  }
}

function startLiveStream() {
  if (!window.EventSource) return;
  const es = new EventSource('/api/events');
  es.onopen = () => { const el = $('streamState'); if (el) el.textContent = t('实时流已连接'); };
  es.onerror = () => { const el = $('streamState'); if (el) el.textContent = t('实时流断开，正在重连'); };
  es.onmessage = (ev) => {
    let s;
    try { s = JSON.parse(ev.data); } catch (e) { return; }
    const advanced = s.seq !== liveDrawnSeq;
    live = {
      x: s.x, y: s.y, pressure: s.p,
      tip: !!s.tip, inRange: !!s.in,
      buttons: s.btn | 0, seq: s.seq,
    };
    if (advanced && live.tip && live.inRange) pushPadPoint(live);
    liveDrawnSeq = s.seq;
  };
}

function frame() {
  requestAnimationFrame(frame);
  if (!live) return;
  updateMeters(live);
  drawPadLive(live, padCaps());
}

/* ------------------------------------------------------------------ mapping */
const mapState = { drag: null };

function desktopRect() {
  if (!monitors.length) return { left: 0, top: 0, width: 1920, height: 1080 };
  let l = Infinity, t = Infinity, r = -Infinity, b = -Infinity;
  monitors.forEach((m) => {
    l = Math.min(l, m.left); t = Math.min(t, m.top);
    r = Math.max(r, m.left + m.width); b = Math.max(b, m.top + m.height);
  });
  return { left: l, top: t, width: r - l, height: b - t };
}

function targetRectPixels() {
  const m = config.mapping;
  const base = (m.monitor === 'all' || !monitors[Number(m.monitor)])
    ? desktopRect() : monitors[Number(m.monitor)];
  return {
    left: base.left + m.left * base.width,
    top: base.top + m.top * base.height,
    width: (m.right - m.left) * base.width,
    height: (m.bottom - m.top) * base.height,
    base,
  };
}

function drawMap() {
  if (!config) return;
  const cv = $('mapCanvas');
  const ctx = cv.getContext('2d');
  const W = cv.width, H = cv.height;

  const d = desktopRect();
  const scale = Math.min((W - 40) / d.width, (H - 40) / d.height);
  const ox = 20 + (W - 40 - d.width * scale) / 2;
  const oy = 20 + (H - 40 - d.height * scale) / 2;
  const toC = (x, y) => ({ x: ox + (x - d.left) * scale, y: oy + (y - d.top) * scale });

  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = '#0b1017';
  ctx.fillRect(0, 0, W, H);

  monitors.forEach((m) => {
    const a = toC(m.left, m.top);
    const w = m.width * scale, h = m.height * scale;
    ctx.fillStyle = m.primary ? 'rgba(45,62,84,.55)' : 'rgba(34,47,63,.45)';
    ctx.fillRect(a.x, a.y, w, h);
    ctx.strokeStyle = 'rgba(100,130,165,.6)';
    ctx.lineWidth = 1;
    ctx.strokeRect(a.x + 0.5, a.y + 0.5, w - 1, h - 1);
    ctx.fillStyle = '#7f93aa';
    ctx.font = '12px "Segoe UI", sans-serif';
    ctx.fillText(tf('显示器 {0}', m.index + 1), a.x + 8, a.y + 18);
  });

  const t = targetRectPixels();
  const a = toC(t.left, t.top);
  const w = t.width * scale, h = t.height * scale;

  ctx.fillStyle = 'rgba(59,130,246,.18)';
  ctx.fillRect(a.x, a.y, w, h);
  ctx.strokeStyle = '#3b82f6';
  ctx.lineWidth = 2;
  ctx.strokeRect(a.x, a.y, w, h);

  ctx.fillStyle = '#bfdbfe';
  ctx.font = '12px "Segoe UI", sans-serif';
  ctx.fillText(`${(t.width | 0)} × ${(t.height | 0)}`, a.x + 8, a.y + h - 10);

  const hs = 6;
  ctx.fillStyle = '#3b82f6';
  [[a.x, a.y], [a.x + w, a.y], [a.x, a.y + h], [a.x + w, a.y + h]].forEach(([hx, hy]) => {
    ctx.fillRect(hx - hs / 2, hy - hs / 2, hs, hs);
  });
  mapState.transform = { scale, ox, oy, d };
}

function canvasToDesktop(cv, ev) {
  const rect = cv.getBoundingClientRect();
  const cx = (ev.clientX - rect.left) * (cv.width / rect.width);
  const cy = (ev.clientY - rect.top) * (cv.height / rect.height);
  const tf = mapState.transform;
  if (!tf) return null;
  return { x: (cx - tf.ox) / tf.scale + tf.d.left, y: (cy - tf.oy) / tf.scale + tf.d.top };
}

function setupMapDrag() {
  const cv = $('mapCanvas');

  cv.addEventListener('pointerdown', (ev) => {
    if (!config) return;
    const p = canvasToDesktop(cv, ev);
    if (!p) return;
    const t = targetRectPixels();
    const corners = {
      nw: [t.left, t.top], ne: [t.left + t.width, t.top],
      sw: [t.left, t.top + t.height], se: [t.left + t.width, t.top + t.height],
    };
    const threshold = 14 / (mapState.transform ? mapState.transform.scale : 1);
    let mode = null, corner = null;
    for (const [k, [cx, cy]] of Object.entries(corners)) {
      if (Math.abs(p.x - cx) < threshold && Math.abs(p.y - cy) < threshold) { mode = 'resize'; corner = k; break; }
    }
    if (!mode && p.x > t.left && p.x < t.left + t.width && p.y > t.top && p.y < t.top + t.height) {
      mode = 'move';
    }
    if (!mode) return;

    mapState.drag = { mode, corner, start: p, orig: { left: t.left, top: t.top, right: t.left + t.width, bottom: t.top + t.height }, base: t.base };
    cv.setPointerCapture(ev.pointerId);
  });

  cv.addEventListener('pointermove', (ev) => {
    const drag = mapState.drag;
    if (!drag || !config) return;
    const p = canvasToDesktop(cv, ev);
    if (!p) return;

    const base = drag.base;
    const nx = (v) => clamp((v - base.left) / base.width, 0, 1);
    const ny = (v) => clamp((v - base.top) / base.height, 0, 1);

    if (drag.mode === 'move') {
      const dx = p.x - drag.start.x, dy = p.y - drag.start.y;
      const w = drag.orig.right - drag.orig.left, h = drag.orig.bottom - drag.orig.top;
      let l = clamp(drag.orig.left + dx, base.left, base.left + base.width - w);
      let t = clamp(drag.orig.top + dy, base.top, base.top + base.height - h);
      config.mapping.left = nx(l);
      config.mapping.top = ny(t);
      config.mapping.right = nx(l + w);
      config.mapping.bottom = ny(t + h);
    } else {
      let { left, top, right, bottom } = drag.orig;
      if (drag.corner.includes('w')) left = Math.min(p.x, right - 20);
      if (drag.corner.includes('e')) right = Math.max(p.x, left + 20);
      if (drag.corner.includes('n')) top = Math.min(p.y, bottom - 20);
      if (drag.corner.includes('s')) bottom = Math.max(p.y, top + 20);
      config.mapping.left = nx(left);
      config.mapping.top = ny(top);
      config.mapping.right = nx(right);
      config.mapping.bottom = ny(bottom);
    }
    syncMappingInputs();
    markDirty();
    drawMap();
  });

  const end = (ev) => { mapState.drag = null; };
  cv.addEventListener('pointerup', end);
  cv.addEventListener('pointercancel', end);
}

function syncMappingInputs() {
  const m = config.mapping;
  $('mapLeft').value = m.left.toFixed(3);
  $('mapTop').value = m.top.toFixed(3);
  $('mapRight').value = m.right.toFixed(3);
  $('mapBottom').value = m.bottom.toFixed(3);
}

/* ------------------------------------------------------------------ curve */
function drawCurve() {
  if (!config) return;
  const cv = $('curveCanvas');
  const ctx = cv.getContext('2d');
  const W = cv.width, H = cv.height;
  ctx.clearRect(0, 0, W, H);

  ctx.strokeStyle = 'rgba(70,90,115,.4)';
  ctx.lineWidth = 1;
  for (let i = 1; i < 4; i++) {
    ctx.beginPath(); ctx.moveTo((W / 4) * i, 0); ctx.lineTo((W / 4) * i, H); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(0, (H / 4) * i); ctx.lineTo(W, (H / 4) * i); ctx.stroke();
  }

  const c = config.pen;
  const lo = c.pressureMin, hi = c.pressureMax;
  ctx.beginPath();
  for (let i = 0; i <= 120; i++) {
    const raw = lo + (hi - lo) * (i / 120);
    let t = clamp((raw - lo) / ((hi - lo) || 1), 0, 1);
    t = Math.pow(t, c.curve);
    const x = (i / 120) * W;
    const y = H - t * H;
    i ? ctx.lineTo(x, y) : ctx.moveTo(x, y);
  }
  ctx.strokeStyle = '#22d3ee';
  ctx.lineWidth = 2.5;
  ctx.stroke();

  ctx.fillStyle = '#8b9bb0';
  ctx.font = '12px "Segoe UI", sans-serif';
  ctx.fillText(t('原始压力 →'), 10, H - 8);
}

/* ------------------------------------------------------------------ form */
function syncForm() {
  const c = config;
  $('mapMonitor').value = c.mapping.monitor;
  syncMappingInputs();
  $('mapFlipX').checked = !!c.mapping.flipX;
  $('mapFlipY').checked = !!c.mapping.flipY;
  $('mapLeftHand').checked = !!c.mapping.leftHanded;

  $('pMin').value = c.pen.pressureMin;
  $('pMax').value = c.pen.pressureMax;
  $('pCurve').value = c.pen.curve;
  $('pSmooth').value = c.pen.smooth;
  $('pMode').value = c.pen.mode;
  $('pInject').value = c.pen.inject;
  updatePressureLabels();

  $('wSource').value = c.wheel.source;
  $('wMode').value = c.wheel.mode;
  $('wStep').value = c.wheel.step;
  $('wInvert').checked = !!c.wheel.invert;
  $('wStepVal').textContent = c.wheel.step;

  $('webPort').value = c.web.port;
  $('webBind').value = c.web.bind;
  $('webEnabled').checked = !!c.web.enabled;

  renderBindings();
  drawCurve();
  drawMap();
}

function updatePressureLabels() {
  const c = config.pen;
  const caps = padCaps();
  $('pAuto').checked = !!c.pressureAuto;
  $('pMinVal').textContent = c.pressureAuto ? `${caps.pMin || 0}${t('（设备）')}` : c.pressureMin;
  $('pMaxVal').textContent = c.pressureAuto ? `${caps.pMax}${t('（设备）')}` : c.pressureMax;
  $('pMin').disabled = !!c.pressureAuto;
  $('pMax').disabled = !!c.pressureAuto;
  $('pCurveVal').textContent = Number(c.curve).toFixed(2);
  $('pSmoothVal').textContent = Number(c.smooth).toFixed(2);
}

/* ------------------------------------------------------------------ bindings */
function renderBindings() {
  const box = $('buttonList');
  box.innerHTML = '';
  if (!config.buttons.length) {
    const p = document.createElement('p');
    p.className = 'hint';
    p.textContent = t('尚未配置按键。点击“添加按键”开始映射快捷键。');
    box.appendChild(p);
    return;
  }
  config.buttons.sort((a, b) => a.index - b.index);
  config.buttons.forEach((b, i) => {
    const row = document.createElement('div');
    row.className = 'bindrow';

    const idx = document.createElement('input');
    idx.type = 'number';
    idx.min = 1; idx.max = 32; idx.value = b.index;
    idx.title = t('HID 按键编号');
    idx.addEventListener('change', () => { b.index = clamp(parseInt(idx.value, 10) || 1, 1, 32); markDirty(); });

    const label = document.createElement('span');
    label.className = 'idx';
    label.textContent = tf('按键 {0}', b.index);

    const act = document.createElement('input');
    act.type = 'text';
    act.className = 'act';
    act.value = b.action;
    act.setAttribute('list', 'actionPresets');
    act.addEventListener('input', () => { b.action = act.value.trim() || 'none'; markDirty(); });

    const del = document.createElement('button');
    del.className = 'btn ghost danger';
    del.textContent = '×';
    del.title = t('删除');
    del.addEventListener('click', () => { config.buttons.splice(i, 1); markDirty(); renderBindings(); });

    row.appendChild(idx);
    row.appendChild(act);
    row.appendChild(label);
    row.appendChild(del);
    box.appendChild(row);
  });
}

function ensureDatalist() {
  if ($('actionPresets')) return;
  const dl = document.createElement('datalist');
  dl.id = 'actionPresets';
  ['none', 'mouse:left', 'mouse:right', 'mouse:middle',
   'key:ctrl+z', 'key:ctrl+shift+z', 'key:ctrl+s', 'key:space', 'key:f5',
   'wheel:up', 'wheel:down', 'volume:up', 'volume:down'].forEach((v) => {
    const o = document.createElement('option');
    o.value = v;
    dl.appendChild(o);
  });
  document.body.appendChild(dl);
}

/* ------------------------------------------------------------------ caps/device */
async function loadInjected() {
  const r = await api('/api/debug/injected');
  if (!r.ok) return;
  const evs = (r.data && r.data.events) || [];
  let html = '<table><thead><tr><th>t(ms)</th><th>' + t('事件') + '</th><th>' + t('标志') + '</th><th>' + t('坐标') +
    '</th><th>' + t('压力') + '</th><th>' + t('笔尖') + '</th><th>' + t('橡皮') + '</th><th>' + t('侧键') + '</th></tr></thead><tbody>';
  evs.slice(-64).reverse().forEach((e) => {
    const flag = (e.barrel ? ' <b style="color:#ef4444">barrel</b>' : '') + (e.eraser ? ' <b style="color:#f59e0b">eraser</b>' : '');
    html += `<tr><td>${e.t}</td><td>${e.kind}</td><td>0x${(e.flags >>> 0).toString(16)}${flag}</td>` +
            `<td>${e.x}, ${e.y}</td><td>${e.p}</td><td>${e.tip ? t('是') : ''}</td><td>${e.eraser ? t('是') : ''}</td><td>${e.barrel ? t('是') : ''}</td></tr>`;
  });
  html += '</tbody></table>';
  $('injectedTable').innerHTML = evs.length ? html : '<p class="hint">' + t('暂无注入事件') + '</p>';
}

function renderCaps() {
  if (!status) return;
  const caps = status.driver ? status.driver.caps : null;
  const box = $('capsTable');
  if (!caps) { box.textContent = '—'; return; }

  const rows = [
    ['X', caps.hasX ? `${caps.xMin} … ${caps.xMax}` : t('不支持')],
    ['Y', caps.hasY ? `${caps.yMin} … ${caps.yMax}` : t('不支持')],
    [t('压力'), caps.hasPressure ? `${caps.pressureMin} … ${caps.pressureMax}` : t('不支持')],
    ['TipSwitch', caps.hasTipSwitch ? t('有') : t('无')],
    ['InRange', caps.hasInRange ? t('有') : t('无')],
    ['Eraser', caps.hasEraser ? t('有') : t('无')],
    [t('按键数量'), caps.buttonCount],
    ['Report ID', caps.usesReportIds ? t('使用') : t('不使用')],
  ];

  let html = '<table><tbody>';
  rows.forEach(([k, v]) => { html += `<tr><th>${k}</th><td>${v}</td></tr>`; });
  html += '</tbody></table>';
  html += '<table><thead><tr><th>Page</th><th>Usage</th><th>' + t('合集') + '</th><th>' + t('最小') +
    '</th><th>' + t('最大') + '</th><th>' + t('位宽') + '</th></tr></thead><tbody>';
  (caps.values || []).forEach((v) => {
    html += `<tr><td>0x${v.page.toString(16)}</td><td>0x${v.usage.toString(16)}</td>` +
            `<td>${v.link}</td><td>${v.min}</td><td>${v.max}</td><td>${v.bits}</td></tr>`;
  });
  html += '</tbody></table>';
  box.innerHTML = html;
}

async function loadDevices() {
  const r = await api('/api/devices');
  if (!r.ok) return;
  const list = (r.data && r.data.devices) || [];
  let html = '<table><thead><tr><th>' + t('设备') + '</th><th>VID:PID</th><th>Usage</th><th>' + t('类型') + '</th></tr></thead><tbody>';
  list.forEach((d) => {
    const kind = d.pen ? t('画笔') : (d.digitizer ? t('数字化仪') : t('其它'));
    html += `<tr title="${d.path}"><td>${d.product || t('(未命名)')}</td>` +
            `<td>${hex4(d.vid)}:${hex4(d.pid)}</td>` +
            `<td>0x${(d.usagePage || 0).toString(16)}:0x${(d.usage || 0).toString(16)}</td>` +
            `<td>${kind}</td></tr>`;
  });
  html += '</tbody></table>';
  $('deviceList').innerHTML = list.length ? html : '<p class="hint">' + t('未发现 HID 设备') + '</p>';
}

/* ------------------------------------------------------------------ save */
async function save() {
  if (!config) return;
  const oldPort = Number($('webPort').dataset.oldPort || 0);

  config.web.port = clamp(parseInt($('webPort').value, 10) || 10240, 1, 65535);
  config.web.bind = $('webBind').value.trim() || '127.0.0.1';
  config.web.enabled = $('webEnabled').checked;

  const r = await api('/api/config', { method: 'PUT', body: JSON.stringify(config) });
  if (!r.ok) {
    toast((r.data && r.data.error) || t('保存失败'), 'err');
    return;
  }

  config = r.data.config;
  markClean();
  toast(t('配置已保存'), 'ok');

  if (r.data.rebind) {
    const port = config.web.port;
    toast(tf('服务正在切换到端口 {0}…', port), 'ok');
    setTimeout(() => { window.location.href = `${location.protocol}//${location.hostname}:${port}/`; }, 900);
  }
}

async function resetConfig() {
  if (!confirm(t('确定恢复默认配置吗？当前设置会丢失。'))) return;
  const r = await api('/api/config/reset', { method: 'POST' });
  if (!r.ok) { toast(t('恢复失败'), 'err'); return; }
  config = r.data;
  syncForm();
  markClean();
  toast(t('已恢复默认配置'), 'ok');
  setTimeout(() => location.reload(), 700);
}

/* ------------------------------------------------------------------ wiring */
function wire() {
  // mapping
  $('mapMonitor').addEventListener('change', () => {
    config.mapping.monitor = $('mapMonitor').value;
    updateMonitorInfo(); markDirty(); drawMap();
  });
  ['mapLeft', 'mapTop', 'mapRight', 'mapBottom'].forEach((id) => {
    $(id).addEventListener('input', () => {
      const key = id.replace('map', '').toLowerCase();
      config.mapping[key] = clamp(num($(id).value, 0), 0, 1);
      markDirty(); drawMap();
    });
  });
  $('mapFlipX').addEventListener('change', () => { config.mapping.flipX = $('mapFlipX').checked; markDirty(); });
  $('mapFlipY').addEventListener('change', () => { config.mapping.flipY = $('mapFlipY').checked; markDirty(); });
  $('mapLeftHand').addEventListener('change', () => { config.mapping.leftHanded = $('mapLeftHand').checked; markDirty(); });

  // pressure
  $('pMin').addEventListener('input', () => { config.pen.pressureMin = parseInt($('pMin').value, 10); updatePressureLabels(); markDirty(); drawCurve(); });
  $('pMax').addEventListener('input', () => { config.pen.pressureMax = parseInt($('pMax').value, 10); updatePressureLabels(); markDirty(); drawCurve(); });
  $('pCurve').addEventListener('input', () => { config.pen.curve = num($('pCurve').value, 1); updatePressureLabels(); markDirty(); drawCurve(); });
  $('pSmooth').addEventListener('input', () => { config.pen.smooth = num($('pSmooth').value, 0); updatePressureLabels(); markDirty(); });
  $('pMode').addEventListener('change', () => { config.pen.mode = $('pMode').value; markDirty(); });
  $('pInject').addEventListener('change', () => { config.pen.inject = $('pInject').value; markDirty(); });

  // wheel
  $('wSource').addEventListener('change', () => { config.wheel.source = $('wSource').value; markDirty(); });
  $('wMode').addEventListener('change', () => { config.wheel.mode = $('wMode').value; markDirty(); });
  $('wStep').addEventListener('input', () => { config.wheel.step = parseInt($('wStep').value, 10); $('wStepVal').textContent = config.wheel.step; markDirty(); });
  $('wInvert').addEventListener('change', () => { config.wheel.invert = $('wInvert').checked; markDirty(); });

  // web
  $('webPort').addEventListener('input', markDirty);
  $('webBind').addEventListener('input', markDirty);
  $('webEnabled').addEventListener('change', markDirty);
  $('btnOpenNew').addEventListener('click', () => window.open(location.origin, '_blank'));

  // buttons
  $('btnAddButton').addEventListener('click', () => {
    const used = new Set(config.buttons.map((b) => b.index));
    let idx = 1;
    while (used.has(idx)) idx++;
    config.buttons.push({ index: idx, action: 'key:ctrl+z' });
    markDirty(); renderBindings();
  });

  // save bar
  $('btnSave').addEventListener('click', save);
  $('btnReset').addEventListener('click', resetConfig);

  // overview actions
  $('btnTestPen').addEventListener('click', async () => {
    const r = await api('/api/test/pen', { method: 'POST', body: '{}' });
    toast(r.ok ? t('已注入一次测试笔画') : t('注入失败（后端不可用）'), r.ok ? 'ok' : 'err');
  });
  $('btnReconnect').addEventListener('click', async () => {
    const r = await api('/api/reconnect', { method: 'POST', body: '{}' });
    toast(r.ok ? t('正在重新枚举设备…') : t('操作失败'), r.ok ? 'ok' : 'err');
  });
  $('btnRefreshCaps').addEventListener('click', () => { loadDevices(); renderCaps(); });
  $('btnClearPad').addEventListener('click', () => { padRaw.length = 0; drawPadLive(live, padCaps()); });
  $('btnClearInjected').addEventListener('click', async () => {
    await api('/api/debug/injected/clear', { method: 'POST', body: '{}' });
    loadInjected();
  });

  // pressure range tweak
  $('pAuto').addEventListener('change', () => {
    config.pen.pressureAuto = $('pAuto').checked;
    updatePressureLabels();
    markDirty();
  });

  window.addEventListener('beforeunload', (e) => {
    if (dirty) { e.preventDefault(); e.returnValue = ''; }
  });
}


// re-render generated content when the UI language changes
window.onLangChange = () => {
  renderBindings();
  loadMonitors().then(() => { drawMap(); });
  drawCurve();
  pollStatus();
};

/* ------------------------------------------------------------------ boot */
(async function boot() {
  ensureDatalist();
  wire();
  setupMapDrag();
  $('webPort').dataset.oldPort = '0';
  await loadConfig();
  $('webPort').dataset.oldPort = String(config.web.port);
  await loadMonitors();
  drawMap();
  await pollStatus();
  setInterval(pollStatus, 800);   // device panels; the pen itself uses SSE
  setInterval(() => {
    const tab = document.querySelector('.tab.active');
    if (tab && tab.dataset.tab === 'debug') loadInjected();
  }, 1500);
  startLiveStream();
  requestAnimationFrame(frame);
})();
