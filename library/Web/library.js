'use strict';
const $ = (id) => document.getElementById(id);
const api = (operation, args = {}) =>
  window.webkit.messageHandlers.library.postMessage({ version: 1, operation, arguments: args });
const bytes = (n) => {
  let u = ['B', 'KiB', 'MiB', 'GiB', 'TiB'], i = 0;
  while (n >= 1024 && i < 4) { n /= 1024; i++; }
  return `${n.toFixed(i ? 1 : 0)} ${u[i]}`;
};
const duration = (n) => `${Math.floor(n / 60)}:${String(Math.floor(n % 60)).padStart(2, '0')}`;
const isUuid = (s) => /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(String(s || ''));
function humanTitle(item, kind) {
  if (kind === 'image') {
    const name = item.title || item.originalFilename || '';
    if (name && !isUuid(name) && !isUuid(name.replace(/\.[^.]+$/, ''))) return name;
    const date = item.createdUTC ? new Date(item.createdUTC) : new Date();
    return `Image · ${date.toLocaleDateString(undefined, { month: 'short', day: 'numeric' })}`;
  }
  const title = item.title || item.track || '';
  if (title && !isUuid(title)) return title;
  return 'Untitled recording';
}
function associationLabel(link) {
  if (!link) return '';
  const name = link.label || link.type || 'item';
  if (link.tapeFrame != null && link.sampleRate) return `Attached to ${name} at ${duration(link.tapeFrame / link.sampleRate)}`;
  if (link.tapeFrame != null) return `Attached to ${name}`;
  if (link.type === 'library') return 'In Recent';
  if (link.type === 'project') return `In ${name}`;
  return `Attached to ${name}`;
}
function notice(text, error = false) {
  const el = $('notice');
  if (!el) return;
  if (!text) {
    el.hidden = true;
    el.textContent = '';
    return;
  }
  if (!error) {
    el.hidden = true;
    toast(text);
    return;
  }
  el.hidden = false;
  el.textContent = text;
  el.classList.add('error');
}
function toast(text, undo) {
  const el = $('toast');
  el.hidden = false;
  el.replaceChildren();
  el.append(document.createTextNode(text + ' '));
  if (undo) {
    const b = document.createElement('button');
    b.type = 'button';
    b.textContent = 'Undo';
    b.onclick = () => { el.hidden = true; undo(); };
    el.append(b);
  }
  clearTimeout(el.timer);
  el.timer = setTimeout(() => { el.hidden = true; }, 6000);
}
function run(fn) {
  return async () => {
    try { await fn(); }
    catch (e) { notice(String(e), true); }
  };
}
function button(text, action) {
  const b = document.createElement('button');
  b.type = 'button';
  b.textContent = text;
  b.onclick = run(action);
  return b;
}
async function dialog(title, fields) {
  $('dialogTitle').textContent = title;
  $('dialogFields').replaceChildren();
  const inputs = {};
  for (const [key, label, value, options] of fields) {
    const l = document.createElement('label');
    l.textContent = label;
    const input = document.createElement(options ? 'select' : 'input');
    if (options) for (const [v, t] of options) {
      const o = document.createElement('option');
      o.value = v; o.textContent = t; input.append(o);
    }
    input.value = value ?? '';
    l.append(input);
    inputs[key] = input;
    $('dialogFields').append(l);
  }
  const d = $('editDialog');
  d.showModal();
  return new Promise((resolve) => {
    d.onclose = () => resolve(d.returnValue === 'ok'
      ? Object.fromEntries(Object.entries(inputs).map(([k, i]) => [k, i.value]))
      : null);
  });
}

let context = {};
let rows = [];
let imageRows = [];
let projects = [];
let collections = [];
let collectionRevision = 0;
let collection = null;
let projectId = '';
let favorites = false;
let recentMode = false;
let typeFilter = 'all';
let viewMode = 'grid';
let offset = 0;
let selected = new Set();
let focusIndex = 0;
let listGeneration = 0;
let playingId = '';
let libraryScroll = 0;
let savedSelection = [];
let searchQuery = '';
let currentPage = 'library';
let dirty = false;
let saveTimer;
let saveChain = Promise.resolve();
let previewPlayer = null;
let previewId = '';
let explorerQuery = '';
let explorerSort = 'date';
let idMiss = false;
let editingProject = null;

async function registries() {
  projects = (await api('listProjects')).projects;
  const c = await api('listCollections');
  collections = c.collections;
  collectionRevision = c.revision;
  $('projects').replaceChildren(...projects.map((p) => {
    const row = document.createElement('div');
    row.className = 'project-row';
    const open = button(p.name || 'Untitled Project', async () => {
      await flush();
      projectId = p.id; collection = null; favorites = false; recentMode = false; offset = 0;
      showPage('library');
      await list();
    });
    open.className = 'side-btn';
    const edit = document.createElement('button');
    edit.type = 'button';
    edit.textContent = 'Edit';
    edit.setAttribute('aria-label', `Edit project ${p.name || 'Untitled Project'}`);
    edit.onclick = () => openProjectEditor(p);
    row.append(open, edit);
    return row;
  }));
  $('collections').replaceChildren(...collections.map((c) => button(c.title, async () => {
    await flush();
    collection = c; projectId = ''; favorites = false; recentMode = false; offset = 0;
    await list();
  })));
  const projectSelect = $('searchProject');
  if (projectSelect) {
    const current = projectSelect.value;
    projectSelect.replaceChildren();
    const all = document.createElement('option');
    all.value = ''; all.textContent = 'All projects';
    projectSelect.append(all);
    for (const p of projects) {
      const o = document.createElement('option');
      o.value = p.id; o.textContent = p.name || 'Untitled Project';
      projectSelect.append(o);
    }
    projectSelect.value = current;
  }
}

function setTypeFilter(next) {
  typeFilter = next;
  for (const [id, value] of [['filterAll', 'all'], ['filterRecordings', 'recordings'], ['filterImages', 'images']]) {
    const el = $(id);
    if (!el) continue;
    const on = value === next;
    el.classList.toggle('active', on);
    el.setAttribute('aria-pressed', on ? 'true' : 'false');
  }
}

function updateScope() {
  if (collection) $('scope').textContent = collection.title;
  else if (favorites) $('scope').textContent = 'Favorites';
  else if (recentMode) $('scope').textContent = 'Recent';
  else if (projectId) $('scope').textContent = projects.find((p) => p.id === projectId)?.name || 'Project';
  else if (typeFilter === 'images') $('scope').textContent = 'Images';
  else if (typeFilter === 'recordings') $('scope').textContent = 'Recordings';
  else $('scope').textContent = 'All';
}

function itemKey(item) {
  return `${item.kind}:${item.id}`;
}

function renderCard(item) {
  const card = document.createElement('article');
  card.className = 'library-card';
  card.role = 'option';
  card.tabIndex = -1;
  card.dataset.key = itemKey(item);
  card.setAttribute('aria-selected', selected.has(itemKey(item)) ? 'true' : 'false');
  if (selected.has(itemKey(item))) card.classList.add('selected');
  const thumb = document.createElement('div');
  thumb.className = 'thumb';
  if (item.kind === 'image') {
    const img = document.createElement('img');
    img.alt = humanTitle(item, 'image');
    img.loading = 'lazy';
    if (!item.missing) img.src = `sketch-image://image/${encodeURIComponent(item.id)}/thumbnail?revision=${item.revision || 1}`;
    thumb.append(img);
  } else {
    const canvas = document.createElement('canvas');
    canvas.width = 160; canvas.height = 48;
    canvas.setAttribute('aria-hidden', 'true');
    thumb.append(canvas);
    if (item._peaks) paintMiniWave(canvas, item._peaks);
    else loadMiniWave(item.id, canvas);
  }
  card.append(thumb);
  const title = document.createElement('strong');
  title.textContent = humanTitle(item, item.kind === 'image' ? 'image' : 'recording');
  card.append(title);
  const secondary = document.createElement('small');
  if (item.kind === 'image') {
    const link = (item.links || [])[0];
    secondary.textContent = associationLabel(link) || (item.createdUTC ? new Date(item.createdUTC).toLocaleString() : '');
  } else {
    secondary.textContent = item.missing ? 'Unavailable' : `${duration(item.duration || 0)} · ${item.createdUTC ? new Date(item.createdUTC).toLocaleDateString() : ''}`;
  }
  card.append(secondary);
  card.onclick = (event) => {
    if (event.metaKey || event.ctrlKey) toggleSelect(item);
    else selectOnly(item);
  };
  card.ondblclick = () => openItem(item);
  return card;
}

function paintMiniWave(canvas, peaks) {
  const ctx = canvas.getContext('2d');
  ctx.clearRect(0, 0, canvas.width, canvas.height);
  ctx.strokeStyle = '#98dbc4';
  ctx.beginPath();
  const step = Math.max(1, Math.floor((peaks.length || 1) / canvas.width));
  for (let x = 0; x < canvas.width; x++) {
    const [low, high] = peaks[Math.min(peaks.length - 1, x * step)] || [0, 0];
    ctx.moveTo(x, 24 - Math.min(1, high) * 20);
    ctx.lineTo(x, 24 - Math.max(-1, low) * 20);
  }
  ctx.stroke();
}

async function loadMiniWave(id, canvas) {
  try {
    const waveform = await api('getWaveform', { id });
    paintMiniWave(canvas, waveform.peaks || []);
  } catch (_) {}
}

function visibleItems() {
  const items = [];
  if (typeFilter !== 'images') {
    for (const r of rows) items.push({ ...r, kind: 'recording' });
  }
  if (typeFilter !== 'recordings') {
    for (const img of imageRows) items.push({ ...img, kind: 'image' });
  }
  return items;
}

function renderGrid() {
  const grid = $('libraryGrid');
  const items = visibleItems();
  grid.classList.toggle('list', viewMode === 'list');
  grid.replaceChildren(...items.map(renderCard));
  $('page').textContent = `${items.length} items${collection ? '' : ` · Page ${1 + offset / 200}`}`;
  $('previous').disabled = offset === 0 || !!collection;
  $('next').disabled = (rows.length < 200 && imageRows.length < 200) || !!collection;
  updateBulk();
  if (items[focusIndex]) {
    const card = grid.querySelector(`[data-key="${itemKey(items[focusIndex])}"]`);
    card?.focus();
  }
}

function updateBulk() {
  const count = selected.size;
  $('bulkToolbar').hidden = count < 2;
  $('bulkCount').textContent = `${count} selected`;
}

function recordingItems() {
  return rows.map((row) => ({ ...row, kind: 'recording' }));
}

function renderRecordings() {
  const body = document.querySelector('#recordingList tbody');
  if (!body) return;
  const titles = new Map();
  for (const row of rows) {
    const title = humanTitle(row, 'recording');
    titles.set(title, (titles.get(title) || 0) + 1);
  }
  body.replaceChildren(...rows.map((row, index) => {
    const tr = document.createElement('tr');
    tr.tabIndex = 0;
    tr.dataset.id = row.id;
    tr.dataset.index = String(index);
    const selectedRow = row.id === previewId;
    tr.setAttribute('aria-selected', selectedRow ? 'true' : 'false');
    if (selected.has(`recording:${row.id}`)) tr.classList.add('bulk');
    const title = humanTitle(row, 'recording');
    const name = document.createElement('td');
    const strong = document.createElement('strong');
    strong.textContent = title;
    name.append(strong);
    if ((titles.get(title) || 0) > 1 && row.createdUTC) {
      const when = document.createElement('span');
      when.className = 'subdued';
      when.textContent = new Date(row.createdUTC).toLocaleString();
      name.append(when);
    }
    const project = document.createElement('td');
    project.textContent = row.projectName || '—';
    const length = document.createElement('td');
    length.textContent = row.missing ? 'Unavailable' : (row.duration > 0 ? duration(row.duration) : '—');
    const recorded = document.createElement('td');
    recorded.textContent = row.createdUTC ? new Date(row.createdUTC).toLocaleString() : '—';
    tr.append(name, project, length, recorded);
    return tr;
  }));
  const pager = $('recordingPager');
  if (pager) pager.hidden = offset === 0 && rows.length < 200;
  if ($('page')) $('page').textContent = `Page ${1 + offset / 200}`;
  if ($('previous')) $('previous').disabled = offset === 0;
  if ($('next')) $('next').disabled = rows.length < 200;
  if ($('recordingEmpty')) $('recordingEmpty').hidden = rows.length > 0 || idMiss;
  if ($('recordingMiss')) $('recordingMiss').hidden = !idMiss;
  updateBulk();
}

function selectRecording(item) {
  if (!item?.id) return;
  previewId = item.id;
  selected.clear();
  focusIndex = Math.max(0, rows.findIndex((row) => row.id === item.id));
  savedSelection = [`recording:${item.id}`];
  renderRecordings();
  const neighbors = [rows[focusIndex - 1]?.id, rows[focusIndex + 1]?.id].filter(Boolean);
  const player = window.sketchPlayer;
  if (!player) return;
  player.useLibraryAdapter?.();
  player.load(item.id, neighbors).catch((error) => player.showError?.(String(error)));
}

function selectOnly(item) {
  if (item?.kind === 'recording' || (item && !item.kind && item.duration != null)) {
    selectRecording(item);
    return;
  }
  selected.clear();
  selected.add(itemKey(item));
  const items = visibleItems();
  focusIndex = Math.max(0, items.findIndex((i) => itemKey(i) === itemKey(item)));
  renderGrid();
}

function toggleSelect(item) {
  const key = itemKey(item);
  if (selected.has(key)) selected.delete(key);
  else selected.add(key);
  if (currentPage === 'images') renderGrid();
  else renderRecordings();
}

async function openItem(item) {
  libraryScroll = $('libraryBrowser').scrollTop;
  savedSelection = [...selected];
  if (item.kind === 'image') {
    const recordingId = item.links?.find((l) => l.recordingId)?.recordingId || item.links?.[0]?.recordingId || '';
    if (window.openImageEditor) await window.openImageEditor(item.id, recordingId);
    else if (window.openSharedEditor && recordingId)
      await window.openSharedEditor(recordingId, item.id);
  } else if (window.openSharedEditor) {
    await window.openSharedEditor(item.id, '');
  }
}

function previewItem(item) {
  if (!item || item.kind === 'image') return;
  selectRecording(item);
  window.sketchPlayer?.toggle();
}

async function list() {
  const gen = ++listGeneration;
  updateScope();
  let recordings = [];
  const query = explorerQuery;
  if (currentPage !== 'images' && typeFilter !== 'images') {
    const result = await api('listRecordings', {
      query,
      projectId: window.recordingIdFromQuery?.(query) ? '' : projectId,
      favorites: window.recordingIdFromQuery?.(query) ? false : favorites,
      sort: $('sort')?.value || explorerSort,
      limit: 200,
      offset,
    });
    if (gen !== listGeneration) return;
    recordings = result.recordings || [];
    if (collection) {
      recordings = await Promise.all(collection.items.map(async (id) => {
        try { return (await api('getRecording', { id })).recording; }
        catch { return { id, title: 'Missing recording', missing: true, duration: 0, bytes: 0 }; }
      }));
      if (gen !== listGeneration) return;
      if (query) {
        const id = window.recordingIdFromQuery?.(query) || '';
        const text = query.toLowerCase();
        recordings = recordings.filter((row) => id
          ? String(row.id || '').toLowerCase() === id
          : `${humanTitle(row, 'recording')} ${row.projectName || ''} ${(row.tags || []).join(' ')}`.toLowerCase().includes(text));
      }
    }
  }
  rows = recordings;
  idMiss = !!(window.recordingIdFromQuery?.(query) && !rows.length && !collection);
  window.__libraryTags = [...new Set(rows.flatMap((row) => row.tags || []))];
  let images = [];
  if (currentPage === 'images' || typeFilter === 'images') {
    const args = { query: '', offset: typeFilter === 'images' ? offset : 0 };
    if (recentMode) args.target = { type: 'library', id: 'recent', recordingId: '' };
    else if (projectId) args.target = { type: 'project', id: projectId, recordingId: '' };
    const result = await api('listImages', args);
    if (gen !== listGeneration) return;
    images = result.images || [];
    if (favorites) images = images.filter((img) => (img.tags || []).map((t) => t.toLowerCase()).includes('favorite'));
  }
  imageRows = images;
  if ($('collectionDetails')) $('collectionDetails').hidden = !collection;
  if (collection) renderMembers();
  if (currentPage === 'images') renderGrid();
  else renderRecordings();
  const current = rows.find((row) => row.id === previewId);
  if (current && window.sketchPlayer) window.sketchPlayer.applyRecording?.(current);
}

function renderMembers() {
  $('members').replaceChildren(...collection.items.map((id, i) => {
    const li = document.createElement('li');
    li.textContent = rows.find((r) => r.id === id)?.title || id;
    li.append(
      button('↑', async () => {
        if (i > 0) {
          const items = [...collection.items];
          [items[i - 1], items[i]] = [items[i], items[i - 1]];
          await saveCollection({ ...collection, items });
        }
      }),
      button('↓', async () => {
        if (i < collection.items.length - 1) {
          const items = [...collection.items];
          [items[i + 1], items[i]] = [items[i], items[i + 1]];
          await saveCollection({ ...collection, items });
        }
      }),
      button('Remove', () => saveCollection({ ...collection, items: collection.items.filter((v) => v !== id) })),
    );
    return li;
  }));
}

async function saveCollection(c) {
  const out = await api('saveCollection', { ...c, revision: collectionRevision });
  collectionRevision = out.revision;
  collection = out.collections.find((x) => x.id === c.id) || out.collections.at(-1);
  await registries();
  await list();
}

async function flush() {
  clearTimeout(saveTimer);
  if (window.__imageFlush) await window.__imageFlush();
  return saveChain;
}

function showPage(name) {
  if (currentPage === 'library' && name !== 'library') {
    libraryScroll = $('recordingScroll')?.scrollTop || 0;
    explorerQuery = $('librarySearch')?.value || explorerQuery;
    explorerSort = $('sort')?.value || explorerSort;
  }
  currentPage = name;
  $('libraryPage').hidden = name !== 'library';
  if ($('imagesPage')) $('imagesPage').hidden = name !== 'images';
  if ($('projectPage')) $('projectPage').hidden = name !== 'project';
  $('settingsPage').hidden = name !== 'settings';
  for (const [id, page] of [['navLibrary', 'library'], ['navImages', 'images'], ['navSettings', 'settings']]) {
    const el = $(id);
    if (!el) continue;
    const on = page === name;
    el.classList.toggle('active', on);
    if (on) el.setAttribute('aria-current', 'page');
    else el.removeAttribute('aria-current');
  }
  if (name === 'library') {
    if ($('librarySearch')) $('librarySearch').value = explorerQuery;
    if ($('sort')) $('sort').value = explorerSort;
  }
  if (name === 'settings') refreshSettings();
}

function applyTextSize(percent) {
  const value = Math.min(200, Math.max(75, Number(percent) || 100));
  document.documentElement.style.setProperty('--text-scale', String(value / 100));
  const label = $('textSizeLabel');
  if (label) label.textContent = `${value}%`;
  const slider = $('textSize');
  if (slider && Number(slider.value) !== value) slider.value = String(value);
  try { localStorage.setItem('sketchtape.textSize', String(value)); } catch (_) {}
}

async function refreshSettings() {
  try {
    const stats = await api('getStorageStatistics', { projectId: '' });
    $('storage').textContent = `${stats.recordings} recordings · ${bytes(stats.bytes)} indexed · ${bytes(stats.availableBytes)} free on volume`;
    const images = await api('imageStorageStatistics');
    $('imageStorage').textContent = `${images.count} images · originals ${bytes(images.originalBytes)} · previews ${bytes(images.cacheBytes)} · ${images.missing} missing`;
    $('root').textContent = context.root || '';
    try {
      const seq = await api('currentSequence');
      $('agentStatus').textContent = `Change sequence: ${seq.sequence ?? 0} (shared catalog live updates)`;
    } catch (_) {
      $('agentStatus').textContent = 'Library agent sequence unavailable; local catalog still works.';
    }
    try {
      const sources = await api('listLibrarySources');
      const host = $('librarySources');
      host.replaceChildren();
      for (const s of sources.sources || []) {
        const row = document.createElement('div');
        row.className = 'source-row';
        row.innerHTML = `<strong>${s.displayName || s.id}</strong><div class="muted">${s.rootPath || ''} · ${s.scanStatus || 'idle'}${s.available === false ? ' · offline' : ''}</div>`;
        host.appendChild(row);
      }
      if (!(sources.sources || []).length) {
        host.textContent = 'No external sources yet.';
      }
    } catch (_) {
      $('librarySources').textContent = 'Sources API not available in this build path.';
    }
    await jobs();
  } catch (e) {
    notice(String(e), true);
  }
}

let changeSequence = 0;
async function pollLibraryChanges() {
  try {
    const result = await api('changesSince', { after: changeSequence, limit: 200 });
    if (typeof result.sequence === 'number') changeSequence = result.sequence;
    if ((result.events || []).length && currentPage !== 'project') {
      await list();
    }
  } catch (_) {
    /* agent optional */
  }
}

async function runSearch() {
  searchQuery = $('search').value.trim();
  const type = $('searchType').value;
  const project = $('searchProject').value;
  const fav = $('searchFavorites').checked;
  if (!searchQuery) {
    $('searchHits').replaceChildren();
    return;
  }
  const result = await api('searchLibrary', {
    query: searchQuery,
    projectId: project,
    favorites: fav,
    limit: 50,
    offset: 0,
  });
  let hits = result.hits || [];
  if (type) hits = hits.filter((h) => h.kind === type);
  $('searchHits').replaceChildren(...hits.map((hit) => {
    const row = document.createElement('button');
    row.type = 'button';
    row.className = 'search-hit';
    row.setAttribute('role', 'listitem');
    if (hit.kind === 'visual') {
      const img = document.createElement('img');
      img.alt = '';
      img.src = `sketch-image://image/${encodeURIComponent(hit.visualId)}/small`;
      row.append(img);
    } else {
      const wave = document.createElement('div');
      wave.className = 'wave';
      row.append(wave);
    }
    const body = document.createElement('div');
    const title = document.createElement('strong');
    title.textContent = hit.kind === 'visual'
      ? humanTitle({ title: hit.visualLabel || hit.title, id: hit.visualId }, 'image')
      : humanTitle({ title: hit.title, id: hit.recordingId }, 'recording');
    body.append(title);
    if (hit.excerpt) {
      const ex = document.createElement('small');
      ex.textContent = hit.excerpt;
      body.append(ex);
    }
    row.append(body);
    row.onclick = run(async () => {
      if (hit.kind === 'visual' && window.openImageEditor) await window.openImageEditor(hit.visualId, hit.recordingId);
      else if (window.openSharedEditor) await window.openSharedEditor(hit.recordingId, hit.visualId || '');
    });
    return row;
  }));
  if (!hits.length) $('searchHits').textContent = 'No matches';
}

async function jobs() {
  const result = await api('getJobs');
  $('jobs').replaceChildren(...(result.jobs || []).slice().reverse().map((j) => {
    const p = document.createElement('p');
    p.textContent = `${j.operation || 'Job'} · ${j.status} · ${Math.round((j.progress || 0) * 100)}%${j.error ? ' · ' + j.error : ''}`;
    if (['queued', 'running'].includes(j.status)) p.append(button('Cancel', () => api('cancelJob', { id: j.id })));
    return p;
  }));
}

window.restoreLibraryView = async () => {
  $('editorPage').hidden = true;
  $('workspaceShell').hidden = false;
  mountLibraryPlayer();
  showPage('library');
  if (savedSelection.length) {
    const key = savedSelection[0];
    if (key.startsWith('recording:')) previewId = key.slice(10);
  }
  await list();
  if ($('recordingScroll')) $('recordingScroll').scrollTop = libraryScroll;
};

window.reloadContext = async () => {
  try {
    await flush();
    context = await api('context');
    if (window.resetImageLibrary) window.resetImageLibrary(context.root);
    projectId = context.projectId || '';
    collection = null;
    offset = 0;
    $('root').textContent = context.root;
    notice('Updating library…');
    const r = await api('refresh');
    await registries();
    await list();
    if (context.route === 'editor' && context.recordingId && window.openSharedEditor)
      await window.openSharedEditor(context.recordingId, context.visualId || '');
    else if (window.applyImageLaunchContext) await window.applyImageLaunchContext(context);
    notice(r.errors?.length ? r.errors.map((e) => `${e.folder}: ${e.error}`).join('\n') : 'Library ready', !!r.errors?.length);
  } catch (e) {
    notice(String(e), true);
  }
};

window.flushAnnotations = flush;
window.__shellFlush = flush;
window.libraryHumanTitle = humanTitle;
window.libraryAssociationLabel = associationLabel;
window.libraryToast = toast;
window.libraryApi = api;
window.libraryDuration = duration;
window.libraryNotice = notice;
window.libraryDialog = dialog;
window.libraryRun = run;
window.libraryBytes = bytes;
window.getLibraryImportTarget = () => {
  if (projectId) return { type: 'project', id: projectId, recordingId: '' };
  return { type: 'library', id: 'recent', recordingId: '' };
};
window.refreshLibraryGrid = list;

function mountLibraryPlayer() {
  const host = $('libraryPlayerHost');
  if (!host || !window.sketchPlayer) return;
  window.sketchPlayer.useLibraryAdapter();
  window.sketchPlayer.attach(host, {
    compact: true,
    showIdentity: true,
    onEdit(recording) {
      if (recording?.id) openItem({ ...recording, kind: 'recording' });
    },
  });
}

async function openProjectEditor(project) {
  editingProject = project;
  $('projectHeading').textContent = project.name || 'Project';
  $('projectName').value = project.name || '';
  $('projectNotes').value = project.description || '';
  $('projectSaveState').textContent = 'Saved';
  showPage('project');
  const result = await api('listImages', { target: { type: 'project', id: project.id, recordingId: '' } });
  const host = $('projectImages');
  host.replaceChildren(...(result.images || []).map((image) => {
    const card = document.createElement('button');
    card.type = 'button';
    card.className = 'library-card';
    card.textContent = humanTitle(image, 'image');
    card.onclick = () => window.openImageEditor?.(image.id, '');
    return card;
  }));
  if (!host.childElementCount) host.textContent = 'No images for this project.';
}

$('navLibrary').onclick = () => { showPage('library'); list().catch(() => {}); };
$('navImages').onclick = () => { recentMode = false; setTypeFilter('images'); showPage('images'); list().catch(() => {}); };
$('navSettings').onclick = () => showPage('settings');
try {
  applyTextSize(localStorage.getItem('sketchtape.textSize') || 100);
} catch (_) {
  applyTextSize(100);
}
$('textSize')?.addEventListener('input', (e) => applyTextSize(e.target.value));
$('addLibrarySource')?.addEventListener('click', run(async () => {
  await api('addLibrarySource');
  await refreshSettings();
  toast('Library source registered');
}));
$('importAudio')?.addEventListener('click', run(async () => {
  const result = await api('importAudio');
  await list();
  toast(result?.count ? `Imported ${result.count} file(s)` : 'Import finished');
}));
setInterval(pollLibraryChanges, 750);
$('sidebarToggle').onclick = () => {
  const page = $('libraryPage');
  const collapsed = page.classList.toggle('sidebar-collapsed');
  $('sidebarToggle').setAttribute('aria-expanded', collapsed ? 'false' : 'true');
};
$('filterRecent').onclick = run(async () => {
  recentMode = false; favorites = false; projectId = ''; collection = null; offset = 0;
  if ($('sort')) $('sort').value = 'date';
  explorerSort = 'date';
  showPage('library');
  await list();
});
$('filterFavorites').onclick = run(async () => {
  favorites = true; recentMode = false; projectId = ''; collection = null; offset = 0;
  showPage('library');
  await list();
});
$('sort').onchange = run(async () => { explorerSort = $('sort').value; offset = 0; await list(); });
$('previous').onclick = run(async () => { offset = Math.max(0, offset - 200); await list(); });
$('next').onclick = run(async () => { offset += 200; await list(); });
$('clearSelection').onclick = () => { selected.clear(); renderRecordings(); };
$('choose').onclick = run(async () => {
  await flush();
  await api('chooseLibrary');
  projectId = ''; collection = null; selected.clear();
  await reloadContext();
});
$('refresh').onclick = run(async () => {
  await flush();
  notice('Indexing recordings…');
  const r = await api('refresh');
  await registries(); await list(); await refreshSettings();
  notice(`Indexed ${r.count} recordings.${r.errors?.length ? ' ' + r.errors.map((e) => `${e.folder}: ${e.error}`).join('\n') : ''}`, !!r.errors?.length);
});
$('rebuild').onclick = run(async () => {
  await flush();
  notice('Rebuilding catalog…');
  const result = await api('rebuild');
  await registries(); await list(); await refreshSettings();
  notice(`Rebuilt ${result.count} recordings. ${(result.errors || []).map((e) => e.error).join('; ')}`, !!result.errors?.length);
});
$('newProject').onclick = run(async () => {
  const value = await dialog('New logical project', [['name', 'Project name', '']]);
  if (value) { await api('saveProject', value); await registries(); }
});
$('newCollection').onclick = run(async () => {
  const value = await dialog('New collection', [['title', 'Title', ''], ['artist', 'Artist', ''], ['description', 'Description', '']]);
  if (value) await saveCollection({ ...value, items: [...selected].filter((k) => k.startsWith('recording:')).map((k) => k.slice(10)) });
});
$('renameCollection').onclick = run(async () => {
  const value = await dialog('Edit collection', [['title', 'Title', collection.title], ['artist', 'Artist', collection.artist], ['description', 'Description', collection.description]]);
  if (value) await saveCollection({ ...collection, ...value });
});
$('deleteCollection').onclick = run(async () => {
  const value = await dialog('Delete collection? Recordings will remain.', []);
  if (value) {
    await api('deleteCollection', { id: collection.id, revision: collectionRevision });
    collection = null; await registries(); await list();
  }
});
$('music').onclick = run(async () => {
  await flush();
  const mode = await dialog('Export collection to Music', [['mode', 'Destination', 'playlist', [['playlist', 'New playlist / update previous export'], ['album', 'Personal album / update previous export'], ['existing', 'Existing playlist']]]]);
  if (!mode) return;
  let playlistId = '';
  if (mode.mode === 'existing') {
    const result = await api('listMusicPlaylists');
    const selectedPlaylist = await dialog('Choose Music playlist', [['id', 'Playlist', '', result.playlists.map((p) => [p.id, p.name])]]);
    if (!selectedPlaylist) return;
    playlistId = selectedPlaylist.id;
  }
  notice('Preparing AAC copies and importing into Music…');
  const result = await api('exportCollectionToMusic', { id: collection.id, album: mode.mode === 'album', playlistId });
  notice(result.message + (result.errors.length ? '\n' + result.errors.map((e) => e.error).join('\n') : ' Playlist order verified.'), !!result.errors.length);
});
$('applyBulk').onclick = run(async () => {
  await flush();
  const ids = [...selected].filter((k) => k.startsWith('recording:')).map((k) => k.slice(10));
  if (!ids.length) throw Error('Select recordings first.');
  const action = $('bulkAction').value;
  let change = {};
  if (action === 'archive') {
    const confirmation = await dialog('Archive losslessly? The original CAF is removed only after bit-exact verification.', []);
    if (!confirmation) return;
  }
  if (action === 'collection') {
    const value = await dialog('Add to collection', [['id', 'Collection', '', collections.map((c) => [c.id, c.title])]]);
    if (!value) return;
    const c = collections.find((c) => c.id === value.id);
    if (!c) throw Error('Create a collection first.');
    await saveCollection({ ...c, items: [...new Set([...c.items, ...ids])] });
    return;
  }
  if (['archive', 'export', 'aac'].includes(action)) {
    const jobOperation = { archive: 'archiveLossless', export: 'exportWave', aac: 'exportAAC' }[action];
    const job = await api('createJob', { jobOperation, ids });
    if (job.cancelled) return;
    notice(`Export started${job.jobId ? '' : ''}`);
    await jobs();
    return;
  }
  if (action === 'favorite' || action === 'unfavorite') change.favorite = action === 'favorite';
  else if (action === 'tag') {
    const value = await dialog('Add tag', [['tag', 'Tag', '']]);
    if (!value || !value.tag.trim()) return;
    change.tag = value.tag.trim();
  } else if (action === 'project') {
    const value = await dialog('Assign project', [['id', 'Project', '', projects.map((p) => [p.id, p.name])]]);
    if (!value) return;
    const p = projects.find((p) => p.id === value.id);
    if (!p) throw Error('Create a project first.');
    change.projectId = p.id; change.projectName = p.name;
  } else throw Error('Choose a bulk action.');
  const errors = [];
  let done = 0;
  for (const id of ids) {
    notice(`Processing ${++done} of ${ids.length}…`);
    try {
      const r = (await api('getRecording', { id })).recording;
      const p = { ...change };
      if (p.tag) { p.tags = [...new Set([...r.tags, p.tag])]; delete p.tag; }
      await api('updateRecordingMetadata', { id, revision: r.revision, patch: p });
    } catch (e) { errors.push(`${id}: ${e}`); }
  }
  await registries(); await list();
  notice(`Completed ${ids.length - errors.length} of ${ids.length}.${errors.length ? '\n' + errors.join('\n') : ''}`, !!errors.length);
});
$('librarySearch')?.addEventListener('input', () => {
  clearTimeout($('librarySearch').timer);
  $('librarySearch').timer = setTimeout(run(async () => {
    explorerQuery = $('librarySearch').value.trim();
    offset = 0;
    await list();
  }), 200);
});
$('chooseAnotherLibrary')?.addEventListener('click', () => $('choose')?.click());
$('recordingList')?.addEventListener('keydown', (event) => {
  if (['INPUT', 'TEXTAREA', 'SELECT'].includes(event.target.tagName)) return;
  if (!rows.length || $('editorPage') && !$('editorPage').hidden) return;
  const index = Math.max(0, rows.findIndex((row) => row.id === previewId));
  if (event.key === 'ArrowDown' || event.key === 'ArrowUp') {
    event.preventDefault();
    const next = event.key === 'ArrowDown' ? Math.min(rows.length - 1, index + 1) : Math.max(0, index - 1);
    selectRecording(rows[next]);
    document.querySelector(`#recordingList tr[data-index="${next}"]`)?.focus();
  } else if (event.key === 'Enter') {
    event.preventDefault();
    if (rows[index]) openItem({ ...rows[index], kind: 'recording' });
  } else if (event.key === ' ') {
    event.preventDefault();
    if (rows[index] && rows[index].id !== previewId) selectRecording(rows[index]);
    else window.sketchPlayer?.toggle();
  }
});
$('recordingList')?.addEventListener('click', (event) => {
  const row = event.target.closest('tr[data-id]');
  if (!row) return;
  const item = rows[Number(row.dataset.index)];
  if (!item) return;
  if (event.metaKey || event.ctrlKey) toggleSelect({ ...item, kind: 'recording' });
  else selectRecording(item);
});
$('projectBack')?.addEventListener('click', () => { showPage('library'); list().catch(() => {}); });
let projectSaveTimer;
async function saveProjectEditor() {
  if (!editingProject) return;
  $('projectSaveState').textContent = 'Saving…';
  try {
    const result = await api('saveProject', {
      id: editingProject.id,
      name: $('projectName').value.trim() || editingProject.name,
      description: $('projectNotes').value,
      revision: editingProject.revision || 0,
    });
    editingProject = result.project || editingProject;
    $('projectSaveState').textContent = 'Saved';
    await registries();
  } catch (error) {
    $('projectSaveState').textContent = 'Not saved — ' + error;
  }
}
for (const id of ['projectName', 'projectNotes']) {
  $(id)?.addEventListener('input', () => {
    clearTimeout(projectSaveTimer);
    projectSaveTimer = setTimeout(() => saveProjectEditor(), 500);
  });
}

$('libraryGrid')?.addEventListener('keydown', (event) => {
  const items = visibleItems();
  if (!items.length) return;
  if (event.key === 'ArrowRight' || event.key === 'ArrowDown') {
    event.preventDefault();
    focusIndex = Math.min(items.length - 1, focusIndex + 1);
    selectOnly(items[focusIndex]);
  } else if (event.key === 'ArrowLeft' || event.key === 'ArrowUp') {
    event.preventDefault();
    focusIndex = Math.max(0, focusIndex - 1);
    selectOnly(items[focusIndex]);
  } else if (event.key === 'Enter') {
    event.preventDefault();
    openItem(items[focusIndex]);
  } else if (event.key === ' ') {
    event.preventDefault();
    previewItem(items[focusIndex]);
  }
});

document.addEventListener('visibilitychange', () => {
  if (!document.hidden && currentPage === 'library') list().catch(() => {});
});

window.addEventListener('focus', () => {
  if (currentPage === 'library') list().catch(() => {});
});

setInterval(() => { if (currentPage === 'settings') jobs().catch(() => {}); }, 2000);

mountLibraryPlayer();
reloadContext();
