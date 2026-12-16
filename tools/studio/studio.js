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
  battery: 'M2 6h17v12H2zM22 10v4M6 10v4M10 10v4M14 10v4',
  screen: 'M2 4h20v13H2zM12 17v3M7 20h10',
  board: 'M5 5h14v14H5zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3M19 9h3m-3 6h3'
};

let boards = [], signature;
function renderBoards() {
  const query = $('filter').value.toLowerCase().trim();
  const root = $('boards');
  const layout = JSON.stringify(boards.map(b => [b.key, b.node, b.online, b.fields.map(f => f.name)]));
  if (signature !== layout) {
    signature = layout;
    root.replaceChildren();
    for (const board of boards) {
      const details = document.createElement('details');
      details.open = true;
      const summary = document.createElement('summary');
      const path = Object.hasOwn(icons, board.name) ? icons[board.name] : icons.board;
      summary.innerHTML = `<svg viewBox="0 0 24 24"><path d="${path}"/></svg>`;
      const status = document.createElement('small');
      status.textContent = board.online ? 'Online' : 'Sleeping';
      status.classList.toggle('online', board.online);
      const node = document.createElement('span');
      node.textContent = '#' + board.node;
      const label = board.name.replaceAll('_', ' ').replace(/([a-z])([A-Z])/g, '$1 $2');
      summary.append(label.charAt(0).toUpperCase() + label.slice(1), node, status);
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
        details.append(button);
      }
      root.append(details);
    }
  }
  boards.forEach((board, i) => {
    const details = root.children[i];
    let visible = board.key.toLowerCase().includes(query);
    board.fields.forEach((field, j) => {
      const row = details.children[j + 1];
      const match = board.key.toLowerCase().includes(query) || field.name.toLowerCase().includes(query);
      row.hidden = !match;
      visible ||= match;
      const units = field.units === 'degC' ? '°C' : field.units;
      row.lastChild.textContent = field.value === null ? '—' : [field.value, units].join(' ').trim();
    });
    details.hidden = !visible;
  });
  $('count').textContent = boards.length;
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
    boards = state.boards || [];
    renderBoards();
    if (!boards.length) $('boards').textContent = state.message || 'No boards detected.';
  } catch (err) {
    $('mode').textContent = 'Disconnected';
    $('run').disabled = $('stop').disabled = true;
    $('count').textContent = '0';
    $('boards').textContent = err.message;
    signature = null;
    boards = [];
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
