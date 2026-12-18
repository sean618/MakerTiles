'use strict';
const $ = id => document.getElementById(id);
if (location.hash) {
  sessionStorage.token = location.hash.slice(1);
  history.replaceState(null, '', '/');
}

async function api(action, data = {}) {
  const response = await fetch('/' + action, {
    method: 'POST',
    headers: {Authorization: 'Bearer ' + sessionStorage.token, 'Content-Type': 'application/json'},
    body: JSON.stringify(data)
  });
  if (response.status === 403) throw Error('Open the private link printed by Studio.');
  const result = await response.json();
  if (!response.ok) throw Error(result);
  return result;
}

const narrow = matchMedia('(max-width: 550px)');
const editor = CodeMirror($('editor'), {
  lineWrapping: narrow.matches,
  mode: 'python', lineNumbers: true, indentUnit: 4, tabSize: 4,
  value: `import time

# Studio connects the boards and provides tiles.
sensor = getattr(tiles, "temperatureSensor", None)
if isinstance(sensor, list):
    sensor = next((s for s in sensor if s.online), None)
if not sensor or not sensor.online:
    raise SystemExit("Connect or wake a Temperature board.")

while True:
    temp = sensor.read_fresh("temperature")
    print(f"Temperature: {temp:.2f} °C")
    time.sleep(1)
`,
  extraKeys: {
    Tab: cm => cm.somethingSelected() ? cm.indentSelection('add') : cm.execCommand('insertSoftTab'),
    'Ctrl-Enter': () => $('run').click(), 'Cmd-Enter': () => $('run').click(),
    'Ctrl-S': () => $('save').click(), 'Cmd-S': () => $('save').click()
  }
});
narrow.addEventListener('change', () => editor.setOption('lineWrapping', narrow.matches));
editor.on('cursorActivity', () => {
  const {line, ch} = editor.getCursor();
  $('cursor').textContent = `Ln ${line + 1}, Col ${ch + 1}`;
});
editor.on('change', () => { $('dirty').hidden = editor.isClean(); });
window.onbeforeunload = event => {
  if (!editor.isClean()) event.preventDefault();
};

// Store independent sizes for the side-by-side and stacked board layouts.
// CSS clamps them to keep both neighbouring panes usable after a window resize.
const stacked = matchMedia('(max-width: 920px)');
function setupSplitter(handle, pane) {
  const boards = handle.id === 'boardsSplit';
  let horizontal, property, drag;
  const size = () => horizontal ? pane.offsetHeight : pane.offsetWidth;
  const coordinate = event => horizontal ? event.clientY : event.clientX;

  function configure() {
    horizontal = !boards || stacked.matches;
    property = boards ? (horizontal ? '--boards-height' : '--boards-width') : '--console-height';
    handle.setAttribute('aria-orientation', horizontal ? 'horizontal' : 'vertical');
    const saved = Number(localStorage.getItem(property));
    if (saved > 0) resize(saved);
  }
  function resize(pixels) {
    handle.parentElement.style.setProperty(property, Math.max(0, pixels) + 'px');
  }
  function save() {
    localStorage.setItem(property, size());
  }
  function reset() {
    handle.parentElement.style.removeProperty(property);
    localStorage.removeItem(property);
  }
  handle.onpointerdown = event => {
    if (event.button !== 0 || !event.isPrimary) return;
    handle.setPointerCapture(event.pointerId);
    drag = {id: event.pointerId, edge: size() + coordinate(event)};
  };
  handle.onpointermove = event => {
    if (drag?.id === event.pointerId) resize(drag.edge - coordinate(event));
  };
  handle.onlostpointercapture = () => {
    drag = null;
    save();
  };
  handle.ondblclick = reset;
  handle.onkeydown = event => {
    if (event.key === 'Enter') return reset();
    const keys = horizontal ? ['ArrowUp', 'ArrowDown'] : ['ArrowLeft', 'ArrowRight'];
    if (!keys.includes(event.key)) return;
    event.preventDefault();
    resize(size() + (event.key === keys[0] ? 20 : -20));
    save();
  };
  configure();
  if (boards) stacked.addEventListener('change', configure);
  new ResizeObserver(() => {
    const total = horizontal ? handle.parentElement.clientHeight : handle.parentElement.clientWidth;
    handle.setAttribute('aria-valuenow', Math.round(100 * size() / total));
    handle.setAttribute('aria-valuetext', size() + ' pixels');
  }).observe(pane);
}
setupSplitter($('consoleSplit'), $('output'));
setupSplitter($('boardsSplit'), $('inspector'));
new ResizeObserver(() => editor.refresh()).observe($('editor'));

const icons = {
  temperatureSensor: 'M9 14V5a3 3 0 0 1 6 0v9a5 5 0 1 1-6 0M12 10v8',
  wireless: 'M2 8Q12 -1 22 8M5 12Q12 5 19 12M8 16Q12 12 16 16M12 20h.01',
  battery: 'M2 6h17v12H2zM22 10v4M6 10v4M10 10v4M14 10v4',
  screen: 'M2 4h20v13H2zM12 17v3M7 20h10',
  board: 'M5 5h14v14H5zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3M19 9h3m-3 6h3'
};

function refreshGraphs() {
  for (const panel of document.querySelectorAll('.graph:not([hidden])')) panel.refresh(timestamp);
}
new ResizeObserver(() => {
  for (const canvas of document.querySelectorAll('.graph:not([hidden]) canvas')) {
    canvas.onpointerleave();
  }
}).observe($('inspector'));

let settings = {};
function tileType(board) {
  const name = board.name.replaceAll('_', ' ').replace(/([a-z])([A-Z])/g, '$1 $2');
  return name.charAt(0).toUpperCase() + name.slice(1);
}

function tileTitle(key) {
  const board = boards.find(b => b.key === key);
  const label = settings[key]?.label;
  if (!board) return (label || key) + ' (absent)';
  return (label || tileType(board)) + ' #' + board.node;
}

function assignmentText(board) {
  const target = settings[board.key]?.wireless;
  if (target) return 'Assigned to ' + tileTitle(target);
  if (board.name !== 'wireless') return '';
  const members = boards.filter(b => settings[b.key]?.wireless === board.key);
  return members.length ? 'Assigned here · ' + members.map(b => tileTitle(b.key)).join(', ') : '';
}

function editTile(board) {
  const current = settings[board.key];
  $('tile').dataset.key = board.key;
  $('tileTitle').textContent = tileType(board) + ' #' + board.node;
  $('tileName').placeholder = tileType(board);
  $('tileName').value = current?.label || '';
  $('tileError').textContent = '';
  const radios = boards.filter(b => b.name === 'wireless' && !b.disconnected).map(b => b.key);
  if (current?.wireless && !radios.includes(current.wireless)) radios.push(current.wireless);
  $('assignment').hidden = ['wireless', 'usb'].includes(board.name);
  $('wireless').replaceChildren(new Option('Unassigned', ''),
    ...radios.map(key => new Option(tileTitle(key), key)));
  $('wireless').value = current?.wireless || '';
  $('tile').showModal();
  $('tileName').select();
}

$('cancelTile').onclick = () => $('tile').close();
$('tile').querySelector('form').onsubmit = async event => {
  event.preventDefault();
  $('saveTile').disabled = true;
  try {
    await api('tile', {board: $('tile').dataset.key, label: $('tileName').value.trim(),
                       wireless: $('wireless').value});
    $('tile').close();
  } catch (err) {
    $('tileError').textContent = err.message;
  } finally {
    $('saveTile').disabled = false;
  }
};

let boards = [], signature, timestamp;
function renderBoards() {
  const query = $('filter').value.toLowerCase().trim();
  const root = $('boards');
  const layout = JSON.stringify(boards.map(b => [b.key, b.node, b.fields.map(f => [f.name, f.count, f.units, f.metric])]));
  if (signature !== layout) {
    signature = layout;
    root.replaceChildren();
    for (const board of boards) {
      const details = document.createElement('details');
      details.open = true;
      details.ontoggle = refreshGraphs;
      const summary = document.createElement('summary');
      const path = Object.hasOwn(icons, board.name) ? icons[board.name] : icons.board;
      summary.innerHTML = `<svg viewBox="0 0 24 24"><path d="${path}"/></svg>`;
      const status = document.createElement('small');
      const info = document.createElement('span');
      info.className = 'tile-info';
      const edit = document.createElement('button');
      edit.className = 'edit-tile';
      edit.innerHTML = '<svg viewBox="0 0 24 24"><path d="M4 16 16 4l4 4L8 20l-5 1zM13 7l4 4"/></svg>';
      edit.onclick = event => {
        event.preventDefault();
        editTile(board);
      };
      summary.append(info, status, edit);
      details.dataset.type = board.name;
      summary.title = board.key;
      details.append(summary);
      const duplicate = boards.filter(b => b.name === board.name).length > 1;
      const key = duplicate ? board.key : board.name;
      for (const field of board.fields) {
        const button = document.createElement('button');
        button.className = 'field';
        const expression = 'tiles.' + key + '.' + field.name;
        button.title = expression + (field.writable ? ' (writable)' : '');
        button.append(field.name, document.createElement('span'));
        button.onclick = () => {
          editor.replaceSelection(expression);
          editor.focus();
        };
        const row = document.createElement('div');
        row.className = 'reading';
        row.append(button);
        details.append(row);
        addGraph(row, board, field, field.units === 'degC' ? '°C' : field.units);
      }
      root.append(details);
    }
  }
  boards.forEach((board, i) => {
    const details = root.children[i];
    details.classList.toggle('offline', !board.online);
    const status = details.querySelector('summary small');
    status.textContent = board.online ? 'Online' : board.disconnected ? 'Disconnected' : 'Sleeping';
    status.classList.toggle('online', board.online);
    details.querySelector('.edit-tile').disabled = !!board.disconnected;
    const label = settings[board.key]?.label;
    const assignment = assignmentText(board);
    const type = tileType(board);
    const info = details.querySelector('.tile-info');
    const title = tileTitle(board.key);
    const subtitle = [label && type, assignment].filter(Boolean).join('\n');
    if (info.dataset.title !== title || info.dataset.subtitle !== subtitle) {
      info.dataset.title = title;
      info.dataset.subtitle = subtitle;
      info.textContent = title;
      if (subtitle) {
        const line = document.createElement('span');
        line.textContent = subtitle;
        info.append(line);
      }
      const edit = details.querySelector('.edit-tile');
      edit.title = 'Edit ' + title;
      edit.setAttribute('aria-label', edit.title);
    }
    const boardMatches = [board.key, type, title, assignment].some(s => s.toLowerCase().includes(query));
    let visible = boardMatches;
    board.fields.forEach((field, j) => {
      const row = details.children[j + 1];
      const match = boardMatches || field.name.toLowerCase().includes(query);
      row.hidden = !match;
      visible ||= match;
      const units = field.units === 'degC' ? '°C' : field.units;
      const value = [field.value, units].join(' ').trim();
      const suffix = field.stale && board.online ? ' (last known)' : '';
      row.firstChild.lastChild.textContent = field.value === null ? '—' : value + suffix;
    });
    details.hidden = !visible;
  });
  $('count').textContent = boards.length;
  refreshGraphs();
}
$('filter').oninput = renderBoards;

async function refresh() {
  try {
    const state = await api('state');
    $('mode').textContent = state.preview ? 'Preview · Simulated' : 'USB · Hardware';
    $('status').textContent = state.status;
    $('status').classList.toggle('online', state.status === 'Running');
    $('run').disabled = ['Running', 'Stopping'].includes(state.status);
    $('stop').disabled = state.status !== 'Running';
    const log = $('output');
    if (log.textContent !== state.output) {
      const follow = log.scrollHeight - log.clientHeight - log.scrollTop < 25;
      log.textContent = state.output;
      if (follow) log.scrollTop = log.scrollHeight;
    }
    timestamp = state.timestamp;
    settings = state.settings || {};
    boards = state.boards || [];
    renderBoards();
    if (!boards.length) $('boards').textContent = state.message || 'No boards detected.';
  } catch (err) {
    $('mode').textContent = 'Disconnected';
    $('run').disabled = $('stop').disabled = true;
    boards = boards.map(board => ({...board, online: false, disconnected: true}));
    renderBoards();
    if (!boards.length) $('boards').textContent = err.message;
  }
  setTimeout(refresh, 500);
}
refresh();

for (const action of ['run', 'stop', 'clear']) {
  $(action).onclick = async () => {
    $(action).disabled = true;
    try {
      await api(action, action === 'run' ? {code: editor.getValue(), name: $('filename').textContent} : {});
    } catch (err) { alert(err.message); }
    finally { if (action === 'clear') $('clear').disabled = false; }
  };
}

const dialog = $('files');
$('cancel').onclick = () => dialog.close();
$('save').onclick = () => {
  $('title').textContent = 'Save script';
  $('confirm').textContent = 'Save';
  $('name').disabled = $('name').hidden = false;
  $('scripts').hidden = true;
  $('name').value = $('filename').textContent;
  $('hint').textContent = 'Saved on the computer running Studio.';
  dialog.showModal();
  $('name').select();
};
$('load').onclick = async () => {
  try {
    const files = await api('list');
    $('title').textContent = 'Load script';
    $('confirm').textContent = 'Load';
    $('name').disabled = $('name').hidden = true;
    $('scripts').hidden = false;
    $('scripts').replaceChildren(...files.map(name => new Option(name, name)));
    $('scripts').selectedIndex = 0;
    $('hint').textContent = files.length ? '' : 'No saved scripts yet.';
    dialog.showModal();
  } catch (err) { alert(err.message); }
};
dialog.querySelector('form').onsubmit = async event => {
  event.preventDefault();
  const saving = $('scripts').hidden;
  let name = saving ? $('name').value.trim() : $('scripts').value;
  if (!name) return;
  try {
    if (saving) {
      if (!name.endsWith('.py')) name += '.py';
      const request = {name, code: editor.getValue()};
      if ((await api('save', request)).exists) {
        if (!confirm('Replace ' + name + '?')) return;
        await api('save', {...request, overwrite: true});
      }
    } else {
      if (!editor.isClean() && !confirm('Discard unsaved changes?')) return;
      editor.setValue(await api('load', {name}));
      editor.clearHistory();
    }
    $('filename').textContent = name;
    editor.markClean();
    $('dirty').hidden = true;
    dialog.close();
    editor.focus();
  } catch (err) { $('hint').textContent = err.message; }
};
