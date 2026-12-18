'use strict';

// Keep selection across rediscovery and node reassignment, keyed by hardware ID.
const expandedGraphs = new Map();
const graphTime = new Intl.DateTimeFormat(undefined, {hour12: false, hour: '2-digit',
  minute: '2-digit', second: '2-digit'});

function graphNumber(n) {
  return Number(n.toPrecision(6)).toString();
}

function drawSeries(canvas, points, cursor) {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (!w || !points.length) return;
  const scale = window.devicePixelRatio || 1;
  canvas.width = w * scale;
  canvas.height = h * scale;
  const ctx = canvas.getContext('2d');
  ctx.scale(scale, scale);
  ctx.font = '11px system-ui';
  ctx.fillStyle = '#586d7e';
  const valid = points.filter(p => p[1] !== null);
  if (!valid.length) {
    ctx.fillText('Waiting for readings…', 10, 40);
    return;
  }
  const values = valid.map(p => p[1]);
  const low = Math.min(...values), high = Math.max(...values);
  const left = Math.max(...[low, high].map(n => ctx.measureText(graphNumber(n)).width)) + 9;
  const right = w - 6, top = 12, bottom = h - 23;
  const first = points[0][0], last = points[points.length - 1][0];
  const x = t => left + (right - left) * (t - first) / Math.max(1, last - first);
  const y = v => high === low ? (top + bottom) / 2 :
    bottom - (bottom - top) * (v - low) / (high - low);

  for (const level of new Set([low, high])) {
    ctx.fillText(graphNumber(level), 1, y(level) + 4);
    ctx.fillStyle = '#d7e4e8';
    ctx.fillRect(left, y(level), right - left, 1);
    ctx.fillStyle = '#586d7e';
  }
  ctx.fillText(graphTime.format(first), left, h - 4);
  ctx.textAlign = 'right';
  if (last !== first) ctx.fillText(graphTime.format(last), right, h - 4);
  ctx.strokeStyle = ctx.fillStyle = '#00787c';
  ctx.lineWidth = 2;
  ctx.beginPath();
  let previous = null;
  for (const [t, v] of points) {
    if (v === null) { previous = null; continue; }
    if (previous === null || t - previous > 5000) {
      ctx.moveTo(x(t), y(v));
      ctx.fillRect(x(t) - 1.5, y(v) - 1.5, 3, 3);
    } else {
      ctx.lineTo(x(t), y(v));
    }
    previous = t;
  }
  ctx.stroke();
  const [t, v] = cursor == null ? valid[valid.length - 1] :
    valid.reduce((a, b) => Math.abs(x(a[0]) - cursor) <= Math.abs(x(b[0]) - cursor) ? a : b);
  ctx.beginPath();
  ctx.arc(x(t), y(v), 3.5, 0, Math.PI * 2);
  ctx.fill();
  return graphTime.format(t) + ' · ' + graphNumber(v);
}

function addGraph(row, board, field, units) {
  const key = JSON.stringify([board.key, field.name]);
  const toggle = document.createElement('button');
  toggle.className = 'graph-toggle';
  toggle.title = 'Reading history for ' + field.name;
  toggle.setAttribute('aria-label', toggle.title);
  toggle.innerHTML = '<svg viewBox="0 0 24 24"><path d="M3 3v18h18M6 15l5-6 4 4 6-8"/></svg>';
  const panel = document.createElement('div');
  panel.className = 'graph';
  row.append(toggle, panel);
  let points = [], cursor, revision;
  const sample = document.createElement('small');
  const canvas = document.createElement('canvas');
  const metric = field.metric || units || '';
  canvas.setAttribute('role', 'img');
  canvas.setAttribute('aria-label', field.name + ' over time');
  if (field.count > 1) {
    const select = document.createElement('select');
    select.setAttribute('aria-label', field.name + ' array index');
    for (let i = 0; i < field.count; ++i) select.add(new Option('[' + i + ']', i));
    select.value = expandedGraphs.get(key) || 0;
    select.onchange = () => {
      expandedGraphs.set(key, Number(select.value));
      panel.refresh(Date.now());
    };
    panel.append(select);
  }
  if (field.count === 0) panel.textContent = 'Write-only field. No readings are available.';
  else panel.append(sample, canvas);

  function paint() {
    const label = drawSeries(canvas, points, cursor);
    sample.textContent = label ? label + ' ' + metric : metric;
  }
  canvas.onpointermove = e => { cursor = e.offsetX; paint(); };
  canvas.onpointerleave = () => { cursor = null; paint(); };
  panel.refresh = async timestamp => {
    if (!field.count || !panel.offsetWidth || revision === timestamp) return;
    revision = timestamp;
    try {
      const data = await api('history', {board: board.key, field: field.name, index: expandedGraphs.get(key)});
      if (revision !== timestamp || !panel.isConnected) return;
      points = data;
      paint();
    } catch {
      sample.textContent = 'History unavailable';
      revision = undefined;
    }
  };
  function expand(open) {
    panel.hidden = !open;
    toggle.setAttribute('aria-expanded', open);
    if (open) panel.refresh(Date.now());
  }
  toggle.onclick = () => {
    if (panel.hidden) expandedGraphs.set(key, 0);
    else expandedGraphs.delete(key);
    expand(panel.hidden);
  };
  expand(expandedGraphs.has(key));
}
