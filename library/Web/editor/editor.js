'use strict';
(function () {
  const $ = (id) => document.getElementById(id);
  const api = (operation, args = {}) =>
    window.webkit.messageHandlers.library.postMessage({ version: 1, operation, arguments: args });
  const duration = (n) => `${Math.floor(n / 60)}:${String(Math.floor(n % 60)).padStart(2, '0')}`;
  let editorContext = null;
  let recording = null;
  let visuals = [];
  let markers = [];
  let ideas = [];
  let dirty = false;
  let saveTimer = null;
  let saveChain = Promise.resolve();
  let visualDirty = {};
  let visualTimers = {};
  let visualChains = {};
  let loadGeneration = 0;
  let playing = false;

  function notice(text, error = false) {
    const el = $('editorNotice');
    if (!el) return;
    el.textContent = text;
    el.classList.toggle('error', !!error);
  }

  function patch() {
    return {
      title: $('editorTitle').value,
      notes: $('editorNotes').value,
      tags: [...new Set($('editorTags').value.split(',').map((v) => v.trim()).filter(Boolean))],
    };
  }

  async function flushRecording() {
    clearTimeout(saveTimer);
    if (!dirty || !recording || !editorContext) return saveChain;
    const change = patch();
    const rec = recording;
    const generation = editorContext.generation;
    dirty = false;
    $('editorSaveState').textContent = 'Saving…';
    saveChain = saveChain.catch(() => {}).then(async () => {
      try {
        const result = await api('saveRecordingFields', {
          id: rec.id,
          revision: rec.revision,
          generation,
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

  async function flushVisual(id) {
    clearTimeout(visualTimers[id]);
    if (!visualDirty[id]) return visualChains[id] || Promise.resolve();
    const card = document.querySelector(`[data-visual-id="${id}"]`);
    if (!card) return Promise.resolve();
    const item = visuals.find((v) => v.id === id);
    if (!item) return Promise.resolve();
    const patchFields = {
      caption: card.querySelector('.visual-caption').value,
      title: card.querySelector('.visual-title')?.value ?? item.title,
      tags: [...new Set((card.querySelector('.visual-tags')?.value || '').split(',').map((t) => t.trim()).filter(Boolean))],
    };
    visualDirty[id] = false;
    const state = card.querySelector('.visual-save');
    if (state) state.textContent = 'Saving…';
    visualChains[id] = (visualChains[id] || Promise.resolve()).catch(() => {}).then(async () => {
      try {
        const result = await api('saveVisualFields', {
          id,
          revision: item.revision,
          generation: editorContext.generation,
          patch: patchFields,
        });
        Object.assign(item, result.image || result);
        if (state) state.textContent = 'Saved';
      } catch (e) {
        visualDirty[id] = true;
        if (state) state.textContent = 'Not saved — ' + e;
        throw e;
      }
    });
    return visualChains[id];
  }

  async function flushAll() {
    await flushRecording();
    await Promise.all(visuals.map((v) => flushVisual(v.id)));
  }

  function renderVisuals(focusId) {
    const list = $('editorVisuals');
    if (!list) return;
    list.replaceChildren(
      ...visuals.map((item) => {
        const article = document.createElement('article');
        article.className = 'visual-card';
        article.dataset.visualId = item.id;
        const img = document.createElement('img');
        img.alt = item.title || 'Visual';
        img.loading = 'lazy';
        if (!item.missing)
          img.src = `sketch-image://image/${encodeURIComponent(item.id)}/thumbnail?revision=${item.revision}`;
        article.append(img);
        const title = document.createElement('input');
        title.className = 'visual-title';
        title.value = item.title || '';
        title.placeholder = 'Visual title';
        article.append(title);
        const caption = document.createElement('textarea');
        caption.className = 'visual-caption';
        caption.rows = 3;
        caption.value = item.caption || '';
        caption.placeholder = 'Visual description';
        article.append(caption);
        const tags = document.createElement('input');
        tags.className = 'visual-tags';
        tags.value = (item.tags || []).join(', ');
        tags.placeholder = 'Tags';
        article.append(tags);
        const meta = document.createElement('small');
        const keyframe = item.keyframeSource || item.videoKeyframe;
        if (keyframe) {
          const seconds = Number(keyframe.actualTimeValue || 0) / Number(keyframe.timescale || 1);
          meta.textContent = `Keyframe · ${duration(seconds)}${keyframe.tapeFrame != null ? ` · tape frame ${keyframe.tapeFrame}` : ''}`;
        } else {
          meta.textContent = item.source || 'Image';
        }
        article.append(meta);
        const state = document.createElement('p');
        state.className = 'visual-save';
        state.textContent = 'Saved';
        article.append(state);
        for (const field of [title, caption, tags]) {
          field.oninput = () => {
            visualDirty[item.id] = true;
            state.textContent = 'Pending…';
            clearTimeout(visualTimers[item.id]);
            visualTimers[item.id] = setTimeout(() => flushVisual(item.id).catch((e) => notice(String(e), true)), 500);
          };
        }
        if (focusId && item.id === focusId) {
          setTimeout(() => caption.focus(), 0);
          article.classList.add('focused');
        }
        return article;
      }),
    );
  }

  async function loadEditor() {
    if (!editorContext?.recordingId) {
      $('editorPage').hidden = true;
      return;
    }
    const gen = ++loadGeneration;
    notice('Loading recording…');
    try {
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
      $('editorPage').hidden = false;
      $('editorTitle').value = recording.title || '';
      $('editorNotes').value = recording.notes || '';
      $('editorTags').value = (recording.tags || []).join(', ');
      $('editorSaveState').textContent = 'Saved';
      $('editorMeta').textContent = `${recording.projectName || 'Unassigned'} · ${duration(recording.duration || 0)} · ${recording.format || ''}`;
      dirty = false;
      renderVisuals(editorContext.visualId || result.focusedVisual?.id);
      const canvas = $('editorWaveform');
      if (canvas) {
        const waveform = await api('getWaveform', { id: recording.id });
        if (gen !== loadGeneration) return;
        const ctx = canvas.getContext('2d');
        ctx.clearRect(0, 0, canvas.width, canvas.height);
        ctx.strokeStyle = '#98dbc4';
        ctx.beginPath();
        (waveform.peaks || []).forEach(([low, high], i) => {
          ctx.moveTo(i, 45 - Math.min(1, high) * 42);
          ctx.lineTo(i, 45 - Math.max(-1, low) * 42);
        });
        ctx.stroke();
      }
      $('editorMarkers').replaceChildren(
        ...markers.map((m) => {
          const b = document.createElement('button');
          b.type = 'button';
          b.textContent = `${duration(m.frame / recording.sampleRate)} · ${m.name || 'Marker'}`;
          b.onclick = () =>
            api('editorHostAction', { action: 'seek', seconds: m.frame / recording.sampleRate, generation: editorContext.generation });
          return b;
        }),
      );
      notice('');
    } catch (e) {
      notice(String(e), true);
    }
  }

  window.applyEditorContext = async (ctx) => {
    await flushAll().catch(() => {});
    editorContext = ctx;
    if (!ctx?.recordingId) {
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
    const shell = $('workspaceShell');
    const page = $('editorPage');
    if (shell) shell.hidden = true;
    if (page) page.hidden = false;
    editorContext = Object.assign({}, editorContext || {}, {
      recordingId,
      visualId: visualId || '',
      generation: (editorContext?.generation || 1),
    });
    await loadEditor();
  };

  function markDirty() {
    dirty = true;
    $('editorSaveState').textContent = 'Pending…';
    clearTimeout(saveTimer);
    saveTimer = setTimeout(() => flushRecording().catch((e) => notice(String(e), true)), 500);
  }

  document.addEventListener('DOMContentLoaded', () => {
    for (const id of ['editorTitle', 'editorNotes', 'editorTags']) {
      const el = $(id);
      if (el) el.addEventListener('input', markDirty);
    }
    $('editorBack')?.addEventListener('click', async () => {
      try {
        await flushAll();
        await api('editorClose');
        const shell = $('workspaceShell');
        const page = $('editorPage');
        if (page) page.hidden = true;
        if (shell) shell.hidden = false;
      } catch (e) {
        notice(String(e), true);
      }
    });
    $('editorPlay')?.addEventListener('click', async () => {
      await api('editorHostAction', { action: playing ? 'pause' : 'play', generation: editorContext?.generation });
      playing = !playing;
    });
    $('editorOpenLibrary')?.addEventListener('click', async () => {
      await flushAll();
      await api('editorHostAction', {
        action: 'openInLibrary',
        recordingId: recording?.id,
        visualId: editorContext?.visualId || '',
        generation: editorContext?.generation,
      });
    });
    $('editorAddVisual')?.addEventListener('click', () => $('editorAddMenu')?.showModal());
    $('editorChooseVideo')?.addEventListener('click', async () => {
      $('editorAddMenu')?.close();
      try {
        const result = await api('editorHostAction', { action: 'chooseVideo', generation: editorContext?.generation });
        if (result?.cancelled) return;
        await loadEditor();
        notice('Video source ready. Scrub and save a keyframe.');
        $('keyframePanel').hidden = false;
        await refreshVideoSources();
      } catch (e) {
        notice(String(e), true);
      }
    });
    $('editorImportImage')?.addEventListener('click', async () => {
      $('editorAddMenu')?.close();
      try {
        await api('editorHostAction', { action: 'importImage', generation: editorContext?.generation });
        await loadEditor();
      } catch (e) {
        notice(String(e), true);
      }
    });
    $('editorReveal')?.addEventListener('click', async () => {
      await api('editorHostAction', { action: 'reveal', generation: editorContext?.generation });
    });
    $('keyframeSave')?.addEventListener('click', async () => {
      try {
        const token = $('keyframePanel').dataset.previewToken;
        if (!token) throw Error('Preview a frame before saving');
        const result = await api('saveVideoKeyframe', {
          previewToken: token,
          idempotencyId: crypto.randomUUID(),
          generation: editorContext.generation,
        });
        await loadEditor();
        notice('Keyframe saved');
        if (result?.image?.id) {
          const card = document.querySelector(`[data-visual-id="${result.image.id}"] .visual-caption`);
          card?.focus();
        }
      } catch (e) {
        notice(String(e), true);
      }
    });
    $('keyframeScrub')?.addEventListener('input', () => {
      clearTimeout($('keyframeScrub').timer);
      $('keyframeScrub').timer = setTimeout(previewFrame, 120);
    });
  });

  async function refreshVideoSources() {
    const result = await api('listVideoSources', { id: recording.id, generation: editorContext.generation });
    const sources = result.sources || [];
    const select = $('keyframeSource');
    select.replaceChildren(
      ...sources.map((s) => {
        const o = document.createElement('option');
        o.value = s.id;
        o.textContent = s.label || s.id;
        return o;
      }),
    );
    $('keyframePanel').hidden = sources.length === 0;
    if (sources[0]) {
      $('keyframeScrub').max = String(sources[0].duration || 1);
      await previewFrame();
    }
  }

  async function previewFrame() {
    const sourceId = $('keyframeSource').value;
    const seconds = Number($('keyframeScrub').value || 0);
    if (!sourceId) return;
    const requestId = String(++loadGeneration);
    try {
      const result = await api('previewVideoFrame', {
        sourceId,
        timeValue: Math.round(seconds * 1000),
        timescale: 1000,
        generation: editorContext.generation,
        requestId,
      });
      if (result.requestId && result.requestId !== requestId) return;
      $('keyframePanel').dataset.previewToken = result.previewToken;
      $('keyframeTime').textContent = duration(Number(result.actualTimeValue) / Number(result.timescale || 1000));
      if (result.previewDataUrl) $('keyframePreview').src = result.previewDataUrl;
      $('keyframeSave').disabled = !result.previewToken;
    } catch (e) {
      notice(String(e), true);
      $('keyframeSave').disabled = true;
    }
  }

  // Shell integration: selecting a recording opens the shared editor page.
  window.openSharedEditor = async (recordingId, visualId) => {
    await window.showEditorRoute(recordingId, visualId);
  };
})();
