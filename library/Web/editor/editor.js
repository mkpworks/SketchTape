'use strict';
(function () {
  const $ = (id) => document.getElementById(id);
  const api = (operation, args = {}) =>
    window.webkit.messageHandlers.library.postMessage({ version: 1, operation, arguments: args });
  const duration = window.libraryDuration || ((n) => `${Math.floor(n / 60)}:${String(Math.floor(n % 60)).padStart(2, '0')}`);
  const humanTitle = window.libraryHumanTitle || ((item) => item.title || 'Untitled');
  const associationLabel = window.libraryAssociationLabel || (() => '');

  let editorContext = null;
  let recording = null;
  let visuals = [];
  let markers = [];
  let ideas = [];
  let activeImage = null;
  let mode = 'recording'; // recording | image | board
  let dirty = false;
  let saveTimer = null;
  let saveChain = Promise.resolve();
  let loadGeneration = 0;
  let playing = false;
  let tool = 'select';
  let zoom = 1;
  let canvasDoc = null;
  let undoStack = [];
  let redoStack = [];
  let selectedObjectId = null;
  let placementMode = 'tidy'; // tidy | free
  let boardImages = [];
  let panState = null;
  let drawPath = null;
  let captureVideoSource = null;
  let captureVideoRequest = 0;

  function notice(text, error = false) {
    const el = $('editorNotice');
    if (!el) return;
    el.textContent = text || '';
    el.classList.toggle('error', !!error);
  }

  function setInfoOpen(open) {
    $('editorInfo').hidden = !open;
    $('editorBody').classList.toggle('info-closed', !open);
    $('editorInfoToggle').setAttribute('aria-expanded', open ? 'true' : 'false');
  }

  function setTool(next) {
    tool = next;
    for (const btn of document.querySelectorAll('#editorToolbar .tool')) {
      const on = btn.dataset.tool === tool;
      btn.classList.toggle('active', on);
      btn.setAttribute('aria-pressed', on ? 'true' : 'false');
    }
    const options = $('editorToolOptions');
    if (tool === 'text') {
      options.hidden = false;
      options.replaceChildren();
      const add = document.createElement('button');
      add.type = 'button';
      add.textContent = 'Add text';
      add.onclick = () => addObject({ type: 'text', text: 'Text', x: 40, y: 40, w: 160, h: 36 });
      options.append(add);
    } else if (tool === 'shape') {
      options.hidden = false;
      options.replaceChildren();
      const add = document.createElement('button');
      add.type = 'button';
      add.textContent = 'Add rectangle';
      add.onclick = () => addObject({ type: 'shape', shape: 'rect', x: 60, y: 60, w: 120, h: 80 });
      options.append(add);
    } else if (tool === 'rotate') {
      options.hidden = false;
      options.replaceChildren();
      const left = document.createElement('button');
      left.type = 'button'; left.textContent = 'Rotate −90°';
      left.onclick = () => rotateCanvas(-90);
      const right = document.createElement('button');
      right.type = 'button'; right.textContent = 'Rotate 90°';
      right.onclick = () => rotateCanvas(90);
      options.append(left, right);
    } else if (tool === 'crop') {
      options.hidden = false;
      options.replaceChildren();
      const apply = document.createElement('button');
      apply.type = 'button';
      apply.textContent = 'Inset crop 10%';
      apply.onclick = () => {
        if (!canvasDoc) return;
        pushUndo();
        const img = $('canvasImage');
        const w = img?.naturalWidth || 1000, h = img?.naturalHeight || 1000;
        canvasDoc.crop = { x: w * 0.1, y: h * 0.1, w: w * 0.8, h: h * 0.8 };
        applyImageTransform();
        scheduleCanvasSave();
      };
      const clear = document.createElement('button');
      clear.type = 'button';
      clear.textContent = 'Clear crop';
      clear.onclick = () => {
        if (!canvasDoc) return;
        pushUndo();
        canvasDoc.crop = null;
        applyImageTransform();
        scheduleCanvasSave();
      };
      options.append(apply, clear);
    } else {
      options.hidden = true;
      options.replaceChildren();
    }
  }

  function pushUndo() {
    if (!canvasDoc) return;
    undoStack.push(JSON.stringify(canvasDoc));
    if (undoStack.length > 50) undoStack.shift();
    redoStack = [];
  }

  function emptyCanvas(imageId) {
    return {
      version: 1,
      imageId: imageId || '',
      placement: 'tidy',
      rotation: 0,
      crop: null,
      objects: [],
      board: [],
    };
  }

  function addObject( partial) {
    if (!canvasDoc) return;
    pushUndo();
    placementMode = 'free';
    canvasDoc.placement = 'free';
    const obj = { id: crypto.randomUUID(), ...partial };
    canvasDoc.objects.push(obj);
    selectedObjectId = obj.id;
    renderCanvasObjects();
    scheduleCanvasSave();
  }

  function rotateCanvas(degrees) {
    if (!canvasDoc) return;
    pushUndo();
    canvasDoc.rotation = ((canvasDoc.rotation || 0) + degrees + 360) % 360;
    applyImageTransform();
    scheduleCanvasSave();
  }

  function applyImageTransform() {
    const img = $('canvasImage');
    if (!img) return;
    img.style.transform = `rotate(${canvasDoc?.rotation || 0}deg)`;
    if (canvasDoc?.crop) {
      const c = canvasDoc.crop;
      img.style.clipPath = `inset(${c.y}px ${Math.max(0, (img.naturalWidth || 0) - c.x - c.w)}px ${Math.max(0, (img.naturalHeight || 0) - c.y - c.h)}px ${c.x}px)`;
    } else {
      img.style.clipPath = '';
    }
  }

  function tidyBoard() {
    if (!canvasDoc) return;
    pushUndo();
    const gap = 24;
    let x = 16, y = 16, rowH = 0, maxW = $('canvasViewport').clientWidth || 800;
    canvasDoc.board = (canvasDoc.board || []).map((item) => {
      const w = item.w || 220;
      const h = item.h || 160;
      if (x + w > maxW && x > 16) { x = 16; y += rowH + gap; rowH = 0; }
      const placed = { ...item, x, y, w, h };
      x += w + gap;
      rowH = Math.max(rowH, h);
      return placed;
    });
    canvasDoc.placement = 'tidy';
    placementMode = 'tidy';
    renderBoard();
    scheduleCanvasSave();
  }

  function renderCanvasObjects() {
    const layer = $('canvasObjects');
    if (!layer || !canvasDoc) return;
    layer.replaceChildren(...(canvasDoc.objects || []).map((obj) => {
      const el = document.createElement('div');
      el.className = `canvas-object ${obj.type}${selectedObjectId === obj.id ? ' selected' : ''}`;
      el.style.left = `${obj.x}px`;
      el.style.top = `${obj.y}px`;
      el.style.width = `${obj.w}px`;
      el.style.height = `${obj.h}px`;
      el.dataset.id = obj.id;
      if (obj.type === 'text') {
        el.contentEditable = selectedObjectId === obj.id ? 'true' : 'false';
        el.textContent = obj.text || '';
        el.ondblclick = () => { selectedObjectId = obj.id; el.contentEditable = 'true'; el.focus(); };
        el.oninput = () => { obj.text = el.textContent; scheduleCanvasSave(); };
      }
      if (obj.type === 'shape') el.classList.add('shape');
      const handle = document.createElement('div');
      handle.className = 'handle';
      el.append(handle);
      el.onpointerdown = (e) => {
        if (tool !== 'select' && tool !== 'text') return;
        if (e.target === handle) return startResize(obj, e);
        startDrag(obj, e);
      };
      return el;
    }));
  }

  function startDrag(obj, e) {
    e.preventDefault();
    selectedObjectId = obj.id;
    placementMode = 'free';
    canvasDoc.placement = 'free';
    pushUndo();
    const startX = e.clientX, startY = e.clientY, ox = obj.x, oy = obj.y;
    const move = (ev) => {
      obj.x = ox + (ev.clientX - startX) / zoom;
      obj.y = oy + (ev.clientY - startY) / zoom;
      renderCanvasObjects();
    };
    const up = () => {
      window.removeEventListener('pointermove', move);
      window.removeEventListener('pointerup', up);
      scheduleCanvasSave();
    };
    window.addEventListener('pointermove', move);
    window.addEventListener('pointerup', up);
    renderCanvasObjects();
  }

  function startResize(obj, e) {
    e.preventDefault(); e.stopPropagation();
    pushUndo();
    const startX = e.clientX, startY = e.clientY, ow = obj.w, oh = obj.h;
    const move = (ev) => {
      obj.w = Math.max(24, ow + (ev.clientX - startX) / zoom);
      obj.h = Math.max(18, oh + (ev.clientY - startY) / zoom);
      renderCanvasObjects();
    };
    const up = () => {
      window.removeEventListener('pointermove', move);
      window.removeEventListener('pointerup', up);
      scheduleCanvasSave();
    };
    window.addEventListener('pointermove', move);
    window.addEventListener('pointerup', up);
  }

  function renderBoard() {
    const world = $('canvasWorld');
    if (!world || !canvasDoc?.board?.length) return;
    // Board mode reuses canvasObjects overlay for multiple images.
    const layer = $('canvasObjects');
    layer.replaceChildren(...canvasDoc.board.map((item) => {
      const el = document.createElement('div');
      el.className = `canvas-object${selectedObjectId === item.id ? ' selected' : ''}`;
      el.style.left = `${item.x}px`;
      el.style.top = `${item.y}px`;
      el.style.width = `${item.w}px`;
      el.style.height = `${item.h}px`;
      const img = document.createElement('img');
      img.alt = item.title || 'Image';
      img.src = `sketch-image://image/${encodeURIComponent(item.id)}/display`;
      img.style.width = '100%';
      img.style.height = '100%';
      img.style.objectFit = 'contain';
      el.append(img);
      el.onpointerdown = (e) => {
        selectedObjectId = item.id;
        if (canvasDoc.placement !== 'free') {
          canvasDoc.placement = 'free';
          placementMode = 'free';
        }
        pushUndo();
        const startX = e.clientX, startY = e.clientY, ox = item.x, oy = item.y;
        const move = (ev) => {
          item.x = ox + (ev.clientX - startX) / zoom;
          item.y = oy + (ev.clientY - startY) / zoom;
          renderBoard();
        };
        const up = () => {
          window.removeEventListener('pointermove', move);
          window.removeEventListener('pointerup', up);
          scheduleCanvasSave();
        };
        window.addEventListener('pointermove', move);
        window.addEventListener('pointerup', up);
      };
      el.ondblclick = () => openImageEditor(item.id);
      return el;
    }));
    $('canvasImage').hidden = true;
    $('editorTidy').hidden = false;
  }

  let canvasSaveTimer = null;
  function scheduleCanvasSave() {
    clearTimeout(canvasSaveTimer);
    canvasSaveTimer = setTimeout(() => saveCanvas().catch((e) => notice(String(e), true)), 400);
  }

  async function saveCanvas() {
    if (!activeImage || !canvasDoc) return;
    await api('saveImageCanvas', {
      id: activeImage.id,
      revision: activeImage.revision,
      canvas: canvasDoc,
    });
  }

  function recordingTags() {
    if ($('editorTagChips'))
      return [...document.querySelectorAll('#editorTagChips [data-tag]')].map((chip) => chip.dataset.tag);
    return ($('editorTags')?.value || '').split(',').map((value) => value.trim()).filter(Boolean);
  }

  function renderTagChips(tags) {
    const host = $('editorTagChips');
    const unique = [...new Set((tags || []).map((tag) => String(tag).trim()).filter(Boolean))];
    if ($('editorTags')) $('editorTags').value = unique.join(', ');
    if (!host) return;
    host.replaceChildren(...unique.map((tag) => {
      const chip = document.createElement('span');
      chip.className = 'tag-chip';
      chip.dataset.tag = tag;
      chip.setAttribute('role', 'listitem');
      chip.append(document.createTextNode(tag));
      const remove = document.createElement('button');
      remove.type = 'button';
      remove.setAttribute('aria-label', `Remove tag ${tag}`);
      remove.textContent = '×';
      remove.onclick = () => {
        renderTagChips(recordingTags().filter((item) => item !== tag));
        markDirty();
      };
      chip.append(remove);
      return chip;
    }));
  }

  function patchRecording() {
    const project = $('editorProject');
    const option = project?.selectedOptions?.[0];
    return {
      title: $('editorTitle').value,
      notes: $('editorNotes').value,
      tags: recordingTags(),
      favorite: $('editorFavorite')?.checked || false,
      status: $('editorStatus')?.value || 'Unreviewed',
      projectId: project ? project.value : (recording?.projectId || ''),
      projectName: option ? (option.dataset.name || option.textContent || '') : (recording?.projectName || ''),
    };
  }

  async function flushRecording() {
    clearTimeout(saveTimer);
    if (!dirty || !recording || !editorContext) return saveChain;
    const change = patchRecording();
    const rec = recording;
    dirty = false;
    $('editorSaveState').textContent = 'Saving…';
    saveChain = saveChain.catch(() => {}).then(async () => {
      try {
        const result = await api('saveRecordingFields', {
          id: rec.id,
          revision: rec.revision,
          generation: editorContext.generation,
          patch: change,
        });
        Object.assign(rec, result.recording || result);
        $('editorSaveState').textContent = result.indexingPending ? 'Saved · indexing…' : 'Saved';
      } catch (e) {
        dirty = true;
        $('editorSaveState').textContent = 'Not saved — ' + e;
        throw e;
      }
    });
    return saveChain;
  }

  async function flushAll() {
    if (mode === 'recording') await flushRecording();
    else await flushImageFields();
    await saveCanvas();
  }

  function paintWaveform(peaks, marks, sampleRate, durationSeconds) {
    const canvas = $('editorWaveform');
    if (!canvas) return;
    const ctx = canvas.getContext('2d');
    const w = canvas.width, h = canvas.height;
    ctx.clearRect(0, 0, w, h);
    ctx.fillStyle = '#111619';
    ctx.fillRect(0, 0, w, h);
    ctx.strokeStyle = '#98dbc4';
    ctx.beginPath();
    const mid = h * 0.55;
    (peaks || []).forEach(([low, high], i) => {
      const x = (i / Math.max(1, peaks.length - 1)) * w;
      ctx.moveTo(x, mid - Math.min(1, high) * mid * 0.85);
      ctx.lineTo(x, mid - Math.max(-1, low) * mid * 0.85);
    });
    ctx.stroke();
    const rate = sampleRate || 48000;
    for (const m of marks || []) {
      const x = durationSeconds > 0 ? (m.frame / rate / durationSeconds) * w : 0;
      const color = m.colour === 'Mint' ? '#98dbc4' : m.colour === 'Blue' ? '#7eb6ff' : m.colour === 'Red' ? '#ff8f84' : '#e5be60';
      ctx.fillStyle = color;
      ctx.fillRect(x - 1, 8, 2, h - 16);
      const label = m.name || 'Marker';
      ctx.font = 'bold 12px -apple-system, BlinkMacSystemFont, sans-serif';
      const tw = ctx.measureText(label).width + 10;
      ctx.fillRect(x, 10, tw, 18);
      ctx.fillStyle = '#151a1e';
      ctx.fillText(label, x + 5, 23);
    }
  }

  function renderMarkerThumbs() {
    const host = $('editorMarkerThumbs');
    if (!host) return;
    const rate = recording?.sampleRate || 48000;
    const byMarker = new Map();
    for (const visual of visuals) {
      for (const link of visual.links || []) {
        if (link.type === 'marker' || link.tapeFrame != null) {
          const key = link.id || String(link.tapeFrame);
          if (!byMarker.has(key)) byMarker.set(key, []);
          byMarker.get(key).push({ visual, link });
        }
      }
    }
    const buttons = [];
    for (const m of markers) {
      const attached = byMarker.get(m.id) || [];
      for (const { visual } of attached) {
        const b = document.createElement('button');
        b.type = 'button';
        b.title = `${humanTitle(visual, 'image')} · ${duration(m.frame / rate)}`;
        b.setAttribute('aria-label', `${humanTitle(visual, 'image')} at ${duration(m.frame / rate)}`);
        const img = document.createElement('img');
        img.alt = '';
        if (!visual.missing) img.src = `sketch-image://image/${encodeURIComponent(visual.id)}/small?revision=${visual.revision || 1}`;
        b.append(img);
        b.onclick = () => openImageEditor(visual.id, recording?.id);
        buttons.push(b);
      }
    }
    // Also show visuals without marker links as free attachments.
    for (const visual of visuals) {
      const linked = (visual.links || []).some((l) => l.type === 'marker' || l.tapeFrame != null);
      if (linked) continue;
      const b = document.createElement('button');
      b.type = 'button';
      b.title = humanTitle(visual, 'image');
      b.setAttribute('aria-label', humanTitle(visual, 'image'));
      const img = document.createElement('img');
      img.alt = '';
      if (!visual.missing) img.src = `sketch-image://image/${encodeURIComponent(visual.id)}/small?revision=${visual.revision || 1}`;
      b.append(img);
      b.onclick = () => openImageEditor(visual.id, recording?.id);
      buttons.push(b);
    }
    host.replaceChildren(...buttons);
  }

  function renderInfoVisuals(focusId) {
    const list = $('editorVisualList');
    if (!list) return;
    list.replaceChildren(...visuals.map((item) => {
      const b = document.createElement('button');
      b.type = 'button';
      const img = document.createElement('img');
      img.alt = '';
      if (!item.missing) img.src = `sketch-image://image/${encodeURIComponent(item.id)}/small?revision=${item.revision || 1}`;
      const label = document.createElement('span');
      label.textContent = humanTitle(item, 'image');
      b.append(img, label);
      if (focusId && item.id === focusId) b.classList.add('focused');
      b.onclick = () => openImageEditor(item.id, recording?.id);
      return b;
    }));
  }

  function usePlaybackAdapter() {
    const player = window.sketchPlayer;
    if (!player) return;
    if (editorContext?.capabilities?.host === 'au') {
      player.adapter = {
        play: ({ id, seconds }) => api('editorHostAction', {
          action: 'play', id, seconds, generation: editorContext?.generation,
        }),
        control: (action, extra) => api('editorHostAction', {
          action, ...(extra || {}), generation: editorContext?.generation,
        }),
        placeMarker: (args) => api('placeMarker', args),
        stepMarker: (args) => api('stepMarker', args),
      };
    } else {
      player.useLibraryAdapter?.();
    }
  }

  async function attachSharedPlayer() {
    const host = $('editorPlayerHost');
    const player = window.sketchPlayer;
    if (!host || !player || !recording?.id) return;
    usePlaybackAdapter();
    player.attach(host, {
      compact: false,
      showIdentity: false,
      onTick(current) {
        const known = Number(current.duration) || Number(recording?.duration) || 0;
        if ($('editorPosition'))
          $('editorPosition').textContent = known > 0 ? `${duration(current.position || 0)} / ${duration(known)}` : 'Duration unavailable';
      },
    });
    if (player.currentId() !== recording.id) await player.load(recording.id);
    else player.paint();
  }

  async function showRecordingEditor() {
    mode = 'recording';
    activeImage = null;
    $('editorWaveform').hidden = true;
    await attachSharedPlayer();
    $('editorMarkerThumbs').hidden = false;
    $('imageCanvas').hidden = true;
    $('editorToolbar').hidden = true;
    $('editorTransport').hidden = false;
    $('editorRecordingFields').hidden = false;
    $('editorExport').hidden = false;
    $('editorTidy').hidden = true;
    $('editorHeading').textContent = recording?.title || 'Recording';
    setInfoOpen(false);
  }

  async function showImageCanvas(image, board) {
    mode = board ? 'board' : 'image';
    activeImage = image;
    $('editorWaveform').hidden = true;
    $('editorMarkerThumbs').hidden = true;
    $('imageCanvas').hidden = false;
    $('editorToolbar').hidden = false;
    $('editorTransport').hidden = true;
    $('editorRecordingFields').hidden = false;
    $('editorExport').hidden = true;
    $('editorHeading').textContent = humanTitle(image, 'image');
    $('editorTitle').value = image.title || '';
    $('editorNotes').value = image.caption || image.notes || '';
    renderTagChips(image.tags || []);
    $('editorMeta').textContent = [
      `ID ${image.id}`,
      `${image.width || '?'} × ${image.height || '?'}`,
      image.mime || '',
      image.source || '',
      (image.links || []).map((l) => associationLabel({ ...l, sampleRate: recording?.sampleRate })).filter(Boolean).join('\n'),
    ].filter(Boolean).join('\n');
    canvasDoc = image.canvas && image.canvas.version === 1 ? image.canvas : emptyCanvas(image.id);
    placementMode = canvasDoc.placement || 'tidy';
    undoStack = []; redoStack = [];
    setTool('select');
    setInfoOpen(false);
    const img = $('canvasImage');
    img.hidden = !!board;
    img.onload = () => { fitCanvas(); applyImageTransform(); };
    img.src = `sketch-image://image/${encodeURIComponent(image.id)}/display?revision=${image.revision || 1}`;
    if (board) {
      canvasDoc.board = board;
      if (placementMode !== 'free') tidyBoard();
      else renderBoard();
    } else {
      $('editorTidy').hidden = true;
      renderCanvasObjects();
    }
  }

  function fitCanvas() {
    const viewport = $('canvasViewport');
    const img = $('canvasImage');
    if (!viewport || !img?.naturalWidth) { zoom = 1; return; }
    zoom = Math.min(viewport.clientWidth / img.naturalWidth, viewport.clientHeight / img.naturalHeight, 1);
    $('canvasWorld').style.transform = `scale(${zoom})`;
  }

  async function loadEditor(retried = false) {
    if (!editorContext?.recordingId && !editorContext?.visualId) {
      $('editorPage').hidden = true;
      return;
    }
    const gen = ++loadGeneration;
    notice('Loading…');
    try {
      if (editorContext.visualId && !editorContext.recordingId) {
        const result = await api('getImage', { id: editorContext.visualId });
        if (gen !== loadGeneration) return;
        recording = null;
        visuals = [result.image];
        markers = [];
        $('editorPage').hidden = false;
        $('workspaceShell').hidden = true;
        await showImageCanvas(result.image);
        notice('');
        return;
      }
      const result = await api('loadEditor', {
        id: editorContext.recordingId,
        visualId: editorContext.visualId || '',
        generation: editorContext.generation,
      });
      if (gen !== loadGeneration) return;
      recording = result.recording;
      visuals = result.visuals || [];
      markers = result.markers || [];
      ideas = result.ideas || [];
      if (result.focusedVisual && !visuals.some((v) => v.id === result.focusedVisual.id))
        visuals.unshift(result.focusedVisual);
      window.__editorRecordingId = recording?.id;
      $('editorPage').hidden = false;
      $('workspaceShell').hidden = true;
      $('editorTitle').value = recording.title || '';
      $('editorNotes').value = recording.notes || '';
      renderTagChips(recording.tags || []);
      const suggestions = $('editorTagSuggestions');
      if (suggestions) {
        suggestions.replaceChildren(...(window.__libraryTags || []).map((tag) => {
          const option = document.createElement('option');
          option.value = tag;
          return option;
        }));
      }
      await fillEditorProjects(recording.projectId || '');
      if ($('editorFavorite')) $('editorFavorite').checked = !!recording.favorite;
      if ($('editorStatus')) $('editorStatus').value = recording.status || 'Unreviewed';
      $('editorSaveState').textContent = 'Saved';
      $('editorMeta').textContent = [
        `ID ${recording.id}`,
        `${recording.format || ''}`,
        `${recording.sampleRate || '?'} Hz · ${recording.channels || '?'} ch`,
        `${recording.frames || 0} frames`,
        recording.finalized ? 'Finalized' : 'Not finalized',
      ].join('\n');
      dirty = false;
      const waveform = await api('getWaveform', { id: recording.id });
      if (gen !== loadGeneration) return;
      paintWaveform(waveform.peaks || [], markers, recording.sampleRate, recording.duration || 0);
      await loadCaptureVideo(recording.id);
      renderMarkerThumbs();
      renderInfoVisuals(editorContext.visualId || result.focusedVisual?.id);
      if (!recording.finalized) {
        $('editorPlaybackHint').hidden = false;
        $('editorPlaybackHint').textContent = 'This recording cannot play until it is finalized in the plug-in. Finish or stop the take there, then return here.';
      } else {
        $('editorPlaybackHint').hidden = true;
      }
      if (editorContext.visualId || result.focusedVisual?.id) {
        const focus = result.focusedVisual || visuals.find((v) => v.id === editorContext.visualId);
        if (focus) await showImageCanvas(focus);
        else await showRecordingEditor();
      } else {
        await showRecordingEditor();
      }
      notice('');
    } catch (e) {
      if (!retried && String(e).includes('Editor context changed')) {
        try {
          const fresh = await api('editorContext');
          editorContext = Object.assign({}, editorContext, fresh || {});
          return loadEditor(true);
        } catch (retryError) {
          notice(String(retryError), true);
          return;
        }
      }
      notice(String(e), true);
    }
  }

  async function openImageEditor(visualId, recordingId) {
    editorContext = Object.assign({}, editorContext || {}, {
      recordingId: recordingId || editorContext?.recordingId || '',
      visualId,
      generation: editorContext?.generation || 1,
    });
    if (recordingId) await loadEditor();
    else {
      const result = await api('getImage', { id: visualId });
      $('editorPage').hidden = false;
      $('workspaceShell').hidden = true;
      await showImageCanvas(result.image);
    }
  }

  async function openImageBoard(ids) {
    const images = [];
    for (const id of ids) images.push((await api('getImage', { id })).image);
    boardImages = images;
    const board = images.map((img, i) => ({
      id: img.id,
      title: humanTitle(img, 'image'),
      x: 16 + (i % 3) * 240,
      y: 16 + Math.floor(i / 3) * 180,
      w: 220,
      h: 160,
    }));
    $('editorPage').hidden = false;
    $('workspaceShell').hidden = true;
    activeImage = images[0];
    canvasDoc = emptyCanvas(images[0].id);
    canvasDoc.board = board;
    canvasDoc.placement = 'tidy';
    await showImageCanvas(images[0], board);
  }

  window.applyEditorContext = async (ctx) => {
    await flushAll().catch(() => {});
    editorContext = ctx;
    if (!ctx?.recordingId && !ctx?.visualId) {
      $('editorPage').hidden = true;
      return;
    }
    await loadEditor();
  };

  window.flushAnnotations = async () => {
    if (window.__shellFlush) await window.__shellFlush();
    await flushAll();
  };

  window.showEditorRoute = async (recordingId, visualId) => {
    let fresh = null;
    try { fresh = await api('editorContext'); } catch (_) {}
    editorContext = Object.assign({}, fresh || editorContext || {}, {
      recordingId: recordingId || fresh?.recordingId || '',
      visualId: visualId || '',
      generation: fresh?.generation ?? editorContext?.generation ?? 1,
    });
    await loadEditor();
  };

  window.openSharedEditor = async (recordingId, visualId) => {
    await window.showEditorRoute(recordingId, visualId);
  };
  window.openImageEditor = openImageEditor;
  window.openImageBoard = openImageBoard;

  async function flushImageFields() {
    if (!activeImage || (mode !== 'image' && mode !== 'board')) return;
    try {
      const patch = {
        title: $('editorTitle').value,
        caption: $('editorNotes').value,
        tags: recordingTags(),
      };
      $('editorSaveState').textContent = 'Saving…';
      const result = await api('saveVisualFields', {
        id: activeImage.id,
        revision: activeImage.revision,
        generation: editorContext?.generation || 1,
        patch,
      });
      Object.assign(activeImage, result.image || result);
      $('editorHeading').textContent = humanTitle(activeImage, 'image');
      $('editorSaveState').textContent = 'Saved';
    } catch (e) {
      $('editorSaveState').textContent = 'Not saved — ' + e;
      throw e;
    }
  }

  function markDirty() {
    dirty = true;
    $('editorSaveState').textContent = 'Pending…';
    clearTimeout(saveTimer);
    saveTimer = setTimeout(() => {
      const task = mode === 'recording' ? flushRecording() : flushImageFields();
      task.catch((e) => notice(String(e), true));
    }, 500);
  }

  async function fillEditorProjects(selectedId) {
    const select = $('editorProject');
    if (!select) return;
    let projects = [];
    try { projects = (await api('listProjects')).projects || []; } catch (_) {}
    select.replaceChildren();
    const none = document.createElement('option');
    none.value = '';
    none.textContent = 'No project';
    select.append(none);
    for (const project of projects) {
      const option = document.createElement('option');
      option.value = project.id;
      option.dataset.name = project.name || '';
      option.textContent = project.name || 'Untitled Project';
      select.append(option);
    }
    select.value = [...select.options].some((option) => option.value === selectedId) ? selectedId : '';
  }

  async function transport(action) {
    if (window.sketchPlayer && mode === 'recording' && $('editorPlayerHost')?.childElementCount) {
      try {
        if (action === 'play') await window.sketchPlayer.play();
        else if (action === 'pause') await window.sketchPlayer.pause();
        else if (action === 'stop') await window.sketchPlayer.stopAudio();
        playing = !!window.sketchPlayer.playing;
      } catch (e) {
        $('editorPlaybackHint').hidden = false;
        $('editorPlaybackHint').textContent = String(e);
        notice(String(e), true);
      }
      return;
    }
    try {
      if (action === 'play') {
        const result = await api('editorHostAction', {
          action: 'play',
          id: recording?.id,
          generation: editorContext?.generation,
        });
        playing = true;
        if (result?.duration != null) updatePosition(result.position || 0, result.duration);
        return;
      }
      const result = await api('editorHostAction', { action, generation: editorContext?.generation });
      if (action === 'pause') playing = false;
      if (action === 'stop') { playing = false; updatePosition(0, result?.duration || 0); }
      if (result) updatePosition(result.position || 0, result.duration || 0);
    } catch (e) {
      $('editorPlaybackHint').hidden = false;
      $('editorPlaybackHint').textContent = String(e);
      notice(String(e), true);
    }
  }

  function updatePosition(pos, dur) {
    const known = Number(dur) || Number(recording?.duration) || 0;
    $('editorPosition').textContent = known > 0 ? `${duration(pos || 0)} / ${duration(known)}` : (recording ? 'Duration unavailable' : '—');
    refreshCaptureVideoFrame(pos || 0);
  }

  async function loadCaptureVideo(recordingId) {
    captureVideoSource = null;
    const player = $('editorVideoPlayer');
    const frame = $('editorVideoFrame');
    const label = $('editorVideoLabel');
    if (player) player.hidden = true;
    if (!recordingId) return;
    try {
      const result = await api('listVideoSources', { id: recordingId });
      const sources = result.sources || [];
      const capture = sources.find((s) => s.kind === 'capture' && s.available !== false) ||
        sources.find((s) => s.kind === 'legacy') ||
        sources.find((s) => s.available !== false);
      if (!capture) return;
      captureVideoSource = capture;
      if (label) label.textContent = capture.label || 'Captured video';
      if (player) player.hidden = false;
      await refreshCaptureVideoFrame(0);
    } catch (_) {
      captureVideoSource = null;
      if (player) player.hidden = true;
    }
  }

  async function refreshCaptureVideoFrame(seconds) {
    if (!captureVideoSource || !recording?.id) return;
    const requestId = ++captureVideoRequest;
    try {
      const timescale = 1000;
      const result = await api('previewVideoFrame', {
        recordingId: recording.id,
        sourceId: captureVideoSource.id,
        timeValue: Math.max(0, Math.round((seconds || 0) * timescale)),
        timescale,
        requestId: String(requestId),
      });
      if (requestId !== captureVideoRequest) return;
      if (result.previewDataUrl && $('editorVideoFrame'))
        $('editorVideoFrame').src = result.previewDataUrl;
    } catch (_) {}
  }

  document.addEventListener('keydown', (event) => {
    if ($('editorPage')?.hidden) return;
    if (event.target && ['INPUT', 'TEXTAREA'].includes(event.target.tagName)) return;
    if ((event.metaKey || event.ctrlKey) && event.key === 'z') {
      event.preventDefault();
      $(event.shiftKey ? 'editorRedo' : 'editorUndo')?.click();
    } else if (event.key === 'v') setTool('select');
    else if (event.key === 'c') setTool('crop');
    else if (event.key === 'r') setTool('rotate');
    else if (event.key === 't') setTool('text');
    else if (event.key === 'd') setTool('draw');
    else if (event.key === 's') setTool('shape');
    else if (event.key === ' ') {
      if (mode === 'recording') {
        event.preventDefault();
        transport(playing ? 'pause' : 'play');
      }
    }
  });

  document.addEventListener('DOMContentLoaded', () => {
    for (const id of ['editorTitle', 'editorNotes', 'editorStatus']) {
      $(id)?.addEventListener('input', markDirty);
    }
    $('editorFavorite')?.addEventListener('change', markDirty);
    $('editorProject')?.addEventListener('change', markDirty);
    $('editorTagAdd')?.addEventListener('keydown', (event) => {
      if (event.key !== 'Enter' && event.key !== ',') return;
      event.preventDefault();
      const tag = $('editorTagAdd').value.trim().replace(/,$/, '');
      $('editorTagAdd').value = '';
      if (!tag || recordingTags().some((item) => item.toLowerCase() === tag.toLowerCase())) return;
      renderTagChips([...recordingTags(), tag]);
      markDirty();
    });
    $('editorCopyId')?.addEventListener('click', () => {
      if (window.sketchPlayer?.recording?.id) window.sketchPlayer.copyId();
      else if (recording?.id) window.sketchPlayer?.copyId?.();
    });
    $('editorBack')?.addEventListener('click', async () => {
      try {
        await flushAll();
        try { await api('editorClose'); } catch (_) {}
        $('editorPage').hidden = true;
        $('workspaceShell').hidden = false;
        if (window.restoreLibraryView) await window.restoreLibraryView();
      } catch (e) {
        notice(String(e), true);
      }
    });
    $('editorPlay')?.addEventListener('click', () => transport('play'));
    $('editorPause')?.addEventListener('click', () => transport('pause'));
    $('editorStop')?.addEventListener('click', () => transport('stop'));
    $('editorInfoToggle')?.addEventListener('click', () => setInfoOpen($('editorInfo').hidden));
    $('editorExport')?.addEventListener('click', async () => {
      if (!recording?.id) return;
      try {
        const result = await api('exportWave', { id: recording.id });
        if (result?.cancelled) return;
        notice('WAV exported and revealed in Finder.');
      } catch (e) { notice(String(e), true); }
    });
    $('editorMore')?.addEventListener('click', () => $('editorMoreMenu')?.showModal());
    $('editorMoreMenu')?.addEventListener('close', async () => {
      const value = $('editorMoreMenu').returnValue;
      try {
        if (value === 'reveal') {
          if (activeImage) await api('revealImageInFinder', { id: activeImage.id });
          else await api('editorHostAction', { action: 'reveal', generation: editorContext?.generation });
        } else if (value === 'repair' && activeImage) {
          await api('repairImage', { id: activeImage.id, revision: activeImage.revision });
          await openImageEditor(activeImage.id, recording?.id);
        } else if (value === 'trash' && activeImage) {
          const ok = window.libraryDialog
            ? await window.libraryDialog('Move this image to Trash?', [])
            : true;
          if (!ok) return;
          await api('deleteImage', { id: activeImage.id, revision: activeImage.revision, confirmed: true });
          $('editorBack').click();
        }
      } catch (e) {
        notice(String(e), true);
      }
    });
    for (const btn of document.querySelectorAll('#editorToolbar .tool')) {
      btn.addEventListener('click', () => setTool(btn.dataset.tool));
    }
    $('editorUndo')?.addEventListener('click', () => {
      if (!undoStack.length) return;
      redoStack.push(JSON.stringify(canvasDoc));
      canvasDoc = JSON.parse(undoStack.pop());
      if (canvasDoc.board?.length) renderBoard(); else { applyImageTransform(); renderCanvasObjects(); }
      scheduleCanvasSave();
    });
    $('editorRedo')?.addEventListener('click', () => {
      if (!redoStack.length) return;
      undoStack.push(JSON.stringify(canvasDoc));
      canvasDoc = JSON.parse(redoStack.pop());
      if (canvasDoc.board?.length) renderBoard(); else { applyImageTransform(); renderCanvasObjects(); }
      scheduleCanvasSave();
    });
    $('editorZoomIn')?.addEventListener('click', () => {
      zoom = Math.min(8, zoom * 1.25);
      $('canvasWorld').style.transform = `scale(${zoom})`;
    });
    $('editorZoomOut')?.addEventListener('click', () => {
      zoom = Math.max(0.05, zoom / 1.25);
      $('canvasWorld').style.transform = `scale(${zoom})`;
    });
    $('editorFit')?.addEventListener('click', fitCanvas);
    $('editorTidy')?.addEventListener('click', tidyBoard);
    $('editorWaveform')?.addEventListener('click', (event) => {
      if (!recording) return;
      const bounds = $('editorWaveform').getBoundingClientRect();
      const seconds = ((event.clientX - bounds.left) / bounds.width) * (recording.duration || 0);
      api('editorHostAction', { action: 'seek', seconds, generation: editorContext?.generation });
      const mark = markers.find((m) => Math.abs(m.frame / recording.sampleRate - seconds) < 0.25);
      if (mark) {
        const visual = visuals.find((v) => (v.links || []).some((l) => l.id === mark.id || l.tapeFrame === mark.frame));
        if (visual) openImageEditor(visual.id, recording.id);
      }
    });
    $('editorChooseVideo')?.addEventListener('click', async () => {
      $('editorAddMenu')?.close();
      try {
        const result = await api('editorHostAction', { action: 'chooseVideo', generation: editorContext?.generation });
        if (result?.cancelled) return;
        await loadEditor();
      } catch (e) { notice(String(e), true); }
    });
    $('editorImportImage')?.addEventListener('click', async () => {
      $('editorAddMenu')?.close();
      try {
        await api('addImages', {
          target: { type: 'recording', id: recording.id, recordingId: recording.id },
          stripMetadata: !!$('stripImageMetadata')?.checked,
        });
        await loadEditor();
      } catch (e) { notice(String(e), true); }
    });
    const viewport = $('canvasViewport');
    viewport?.addEventListener('pointerdown', (e) => {
      if (tool === 'draw') {
        pushUndo();
        drawPath = [{ x: e.offsetX / zoom, y: e.offsetY / zoom }];
        return;
      }
      if (tool !== 'select' || e.target !== viewport && e.target !== $('canvasWorld') && e.target !== $('canvasImage')) return;
      panState = { x: e.clientX, y: e.clientY, left: viewport.scrollLeft, top: viewport.scrollTop };
      viewport.setPointerCapture(e.pointerId);
    });
    viewport?.addEventListener('pointermove', (e) => {
      if (drawPath) {
        drawPath.push({ x: e.offsetX / zoom, y: e.offsetY / zoom });
        return;
      }
      if (!panState) return;
      viewport.scrollLeft = panState.left + panState.x - e.clientX;
      viewport.scrollTop = panState.top + panState.y - e.clientY;
    });
    viewport?.addEventListener('pointerup', () => {
      if (drawPath?.length > 1) {
        const xs = drawPath.map((p) => p.x), ys = drawPath.map((p) => p.y);
        addObject({
          type: 'path',
          points: drawPath,
          x: Math.min(...xs),
          y: Math.min(...ys),
          w: Math.max(...xs) - Math.min(...xs) || 10,
          h: Math.max(...ys) - Math.min(...ys) || 10,
        });
      }
      drawPath = null;
      panState = null;
    });
  });

  setInterval(async () => {
    if ($('editorPage').hidden || mode !== 'recording') return;
    try {
      const p = await api('playback');
      updatePosition(p.position || 0, p.duration || 0);
      playing = !!p.playing;
    } catch (_) {}
  }, 500);
})();
